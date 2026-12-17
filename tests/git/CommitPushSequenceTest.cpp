// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include "git/gitactions.h"
#include "git/gitui.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(root);
    process.start("git", args);
    check(process.waitForFinished(10000) && process.exitCode() == 0, "git fixture command failed");
    return process.readAllStandardOutput().trimmed();
}
void put(const QString &path, const QByteArray &data, bool executable = false) {
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "write fixture");
    file.close();
    if (executable)
        check(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner),
              "hook permissions");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, remote, settings;
    QCoreApplication::setOrganizationName("SimpleIDE.CommitPushSequence");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(settings.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    workbench::applyStyle(app);
    try {
        git(root.path(), {"init", "-b", "main"});
        git(root.path(), {"config", "user.name", "Fixture"});
        git(root.path(), {"config", "user.email", "fixture@example.invalid"});
        put(root.filePath("file.txt"), "base\n");
        git(root.path(), {"add", "."});
        git(root.path(), {"commit", "-qm", "base"});
        git(remote.path(), {"init", "--bare"});
        git(root.path(), {"remote", "add", "origin", remote.path()});
        git(root.path(), {"push", "-u", "origin", "main"});
        git(root.path(), {"branch", "a-already-pushed"});
        const auto base = git(root.path(), {"rev-parse", "HEAD"});
        put(root.filePath(".git/hooks/post-commit"),
            "#!/bin/sh\nprintf started > .git/hook-started\nsleep 1\nprintf finished > .git/hook-finished\n",
            true);
        put(root.filePath("file.txt"), "committed then pushed\n");
        QWidget owner;
        QString failure;
        QByteArray expected;
        auto drive = [&](int kind) {
            bool submitted = false, pushSeen = false, hookSeen = false, errorSeen = false;
            QTimer poll, timeout;
            poll.setInterval(10);
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &app,
                             [] { qFatal("commit/push sequence timed out"); });
            QObject::connect(&poll, &QTimer::timeout, &app, [&] {
                if (QFileInfo::exists(root.filePath(".git/hook-started")) &&
                    !QFileInfo::exists(root.filePath(".git/hook-finished")))
                    hookSeen = true;
                auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog)
                    return;
                if (dialog->objectName() == "gitOperationError" && kind == 2) {
                    errorSeen = true;
                    dialog->accept();
                    return;
                }
                if (dialog->objectName() == "commitDialog") {
                    auto button = dialog->findChild<QToolButton *>("commitSubmit");
                    if (kind == 2 && errorSeen && button->isEnabled()) {
                        dialog->reject();
                        return;
                    }
                    if (submitted)
                        return;
                    auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
                    if (!files || files->loading() || !files->findPath("file.txt").isValid())
                        return;
                    dialog->findChild<QPlainTextEdit *>("commitMessage")
                        ->setPlainText(kind == 0   ? "test: commit and push"
                                       : kind == 1 ? "test: commit only"
                                                   : "test: rejected commit");
                    if (!button->isEnabled())
                        return;
                    submitted = true;
                    if (kind == 1)
                        button->click();
                    else
                        button->menu()->actions().first()->trigger();
                } else if (dialog->objectName() == "gitPush") {
                    pushSeen = true;
                    if (kind != 0 || !QFileInfo::exists(root.filePath(".git/hook-finished"))) {
                        failure = "push opened before commit finished, or for commit-only/failed commit";
                        dialog->reject();
                        return;
                    }
                    auto button = dialog->findChild<QPushButton *>("gitPushConfirm");
                    auto status = dialog->findChild<QLabel *>("gitPushStatus");
                    if (status->text() == "Everything up-to-date") {
                        failure = "fresh commit missing from Push preview";
                        dialog->reject();
                        return;
                    }
                    if (!button->isEnabled())
                        return;
                    const auto head = git(root.path(), {"rev-parse", "HEAD"});
                    auto source = dialog->findChild<QComboBox *>("gitPushSource");
                    auto commits = dialog->findChild<QTreeWidget *>("gitPushCommits");
                    if (source->currentText() != "main" || head == base ||
                        git(remote.path(), {"rev-parse", "refs/heads/main"}) != base ||
                        commits->topLevelItemCount() != 1 || commits->topLevelItem(0)->childCount() != 1 ||
                        commits->topLevelItem(0)->child(0)->data(0, Qt::UserRole).toByteArray() != head) {
                        failure = "Push preview must contain the newly committed HEAD on the correct branch";
                        dialog->reject();
                        return;
                    }
                    expected = head;
                    button->click();
                }
            });
            poll.start();
            timeout.start(20000);
            gitui::commit(&owner, root.path());
            poll.stop();
            timeout.stop();
            check(submitted && failure.isEmpty(),
                  qPrintable(failure.isEmpty() ? QString("commit not submitted") : failure));
            check(kind != 0 || (hookSeen && pushSeen && !expected.isEmpty()),
                  "slow commit must finish before push");
            check(kind == 0 || !pushSeen, "commit-only and failed commit must not open Push");
            check(kind != 2 || errorSeen, "failed commit must report an error");
        };
        drive(0);
        check(git(remote.path(), {"rev-parse", "refs/heads/main"}) == expected,
              "remote receives exactly the newly committed revision");
        QFile::remove(root.filePath(".git/hooks/post-commit"));
        put(root.filePath("file.txt"), "commit without push\n");
        drive(1);
        const auto commitOnly = git(root.path(), {"rev-parse", "HEAD"});
        check(commitOnly != expected && git(remote.path(), {"rev-parse", "refs/heads/main"}) == expected,
              "commit-only creates local commit and leaves remote unchanged");
        bool manualPreview = false;
        QTimer previewPoll, previewTimeout;
        previewPoll.setInterval(10);
        previewTimeout.setSingleShot(true);
        QObject::connect(&previewTimeout, &QTimer::timeout, &app,
                         [] { qFatal("manual Push preview timed out"); });
        QObject::connect(&previewPoll, &QTimer::timeout, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "gitPush")
                return;
            auto button = dialog->findChild<QPushButton *>("gitPushConfirm");
            auto status = dialog->findChild<QLabel *>("gitPushStatus");
            if (status->text() == "Everything up-to-date") {
                failure = "manual Push must show preceding commit-only result";
                dialog->reject();
                return;
            }
            if (!button->isEnabled())
                return;
            auto commits = dialog->findChild<QTreeWidget *>("gitPushCommits");
            manualPreview =
                commits->topLevelItemCount() == 1 && commits->topLevelItem(0)->childCount() == 1 &&
                commits->topLevelItem(0)->child(0)->data(0, Qt::UserRole).toByteArray() == commitOnly;
            dialog->reject();
        });
        previewPoll.start();
        previewTimeout.start(15000);
        check(!gitui::push(&owner, root.path()), "canceling manual preview must not push");
        previewPoll.stop();
        previewTimeout.stop();
        check(manualPreview && failure.isEmpty(), "manual Push displays fresh commit after commit-only");
        put(root.filePath(".git/hooks/pre-commit"), "#!/bin/sh\nexit 1\n", true);
        put(root.filePath("file.txt"), "failed commit\n");
        drive(2);
        check(git(root.path(), {"rev-parse", "HEAD"}) == commitOnly &&
                  git(remote.path(), {"rev-parse", "refs/heads/main"}) == expected,
              "failed commit must leave both local and remote references unchanged");
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
