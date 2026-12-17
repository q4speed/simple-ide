// SPDX-License-Identifier: GPL-3.0-only
#include "../support/Modal.h"
#include "git/changedfilesview.h"
#include "git/gitlogactions.h"
#include "common/shortcuts.h"
#include "git/gitlogpanel.h"
#include "git/gitui.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(const QString &root, QStringList args) {
    auto r = gitprocess::execute(root, args);
    check(!r.code, qPrintable(QString::fromUtf8(r.err)));
    return r.out.trimmed();
}
void put(const QString &path, QByteArray text) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(text) == text.size(), "fixture");
}
bool await(std::function<bool()> done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 8000)
        QTest::qWait(20);
    return done();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, remote, config;
    QCoreApplication::setOrganizationName("SimpleIDE.GraphUiTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    workbench::applyStyle(app);
    try {
        QMenu hints;
        auto pullHint = hints.addAction("pull");
        shortcuts::bind(pullHint, "pull", "Git");
        auto explicitHint = hints.addAction("Delete…");
        explicitHint->setToolTip("请先切换到其他分支");
        hints.popup(QPoint(100, 100));
        QTest::qWait(20);
        check(hints.toolTipsVisible() && pullHint->toolTip().contains("upstream"),
              "shared menu help enables popup tips and describes bound commands");
        auto dynamicHint = hints.addAction("Revert Commit…");
        check(dynamicHint->toolTip().contains("反向提交") && dynamicHint->toolTip().contains("原提交记录保留"),
              "dynamically inserted menu action gets explanatory help");
        check(explicitHint->toolTip() == "请先切换到其他分支", "disabled reason is preserved");
        hints.close();
        git(root.path(), {"init", "-b", "main"});
        git(root.path(), {"config", "user.name", "Fixture"});
        git(root.path(), {"config", "user.email", "fixture@example.invalid"});
        put(root.filePath("base.txt"), "base\n");
        git(root.path(), {"add", "."});
        git(root.path(), {"commit", "-qm", "base"});
        auto base = QString::fromLatin1(git(root.path(), {"rev-parse", "HEAD"}));
        git(remote.path(), {"init", "--bare"});
        git(root.path(), {"remote", "add", "origin", remote.path()});
        git(root.path(), {"push", "-u", "origin", "main"});
        git(root.path(), {"switch", "-c", "feature"});
        put(root.filePath("feature.txt"), "feature\n");
        git(root.path(), {"add", "."});
        git(root.path(), {"commit", "-qm", "feature"});
        git(root.path(), {"switch", "main"});
        put(root.filePath("main.txt"), "main\n");
        git(root.path(), {"add", "."});
        git(root.path(), {"commit", "-qm", "main"});
        auto parent = git(root.path(), {"rev-parse", "HEAD"});
        git(root.path(), {"merge", "--no-ff", "-m", "merge feature", "feature"});
        auto head = QString::fromLatin1(git(root.path(), {"rev-parse", "HEAD"}));
        auto log = gitlog::read({root.path()});
        auto tip = log.commits.first();
        GitLogPanel panel(root.path());
        panel.resize(1300, 600);
        panel.show();
        auto tree = panel.findChild<QTreeWidget *>("gitCommits");
        check(await([&] {
                  return tree->topLevelItemCount() == 4 && tree->property("graphLanes").toInt() >= 2;
              }),
              "panel draws real branch graph asynchronously");
        check(tree->topLevelItem(0)->text(0).startsWith("↑ "), "unpublished commit has visible indicator");
        check(
            await([&] {
                return panel.findChild<ChangedFilesView *>("gitLogFiles")->findPath("feature.txt").isValid();
            }),
            "selected merge shows changed files");
        if (argc > 1)
            panel.grab().save(QString::fromLocal8Bit(argv[1]));
        auto filter = panel.findChild<QLineEdit *>("gitLogFilter");
        filter->setText("merge");
        check(await([&] { return tree->property("graphLanes").toInt() == 1; }),
              "filter rebuilds projected graph");
        filter->clear();
        check(await([&] { return tree->property("graphLanes").toInt() >= 2; }),
              "clearing filter restores branches");
        bool changed = false;
        int beforeCount = 0;
        auto menu = std::unique_ptr<QMenu>(gitlogui::contextMenu(
            &panel, root.path(), tip, head, false,
            [&](QString) {
                ++beforeCount;
                return true;
            },
            [&] {
                changed = true;
                panel.refresh();
            }));
        for (auto action : menu->actions())
            if (!action->isSeparator())
                check(!action->toolTip().isEmpty() && action->toolTip() != action->text(),
                      "each Git history action has meaningful explanation");
        menu->findChild<QAction *>("gitLogCopyRevision")->trigger();
        check(QApplication::clipboard()->text() == head, "copy full revision");
        auto undo = menu->findChild<QAction *>("gitLogUndoCommit");
        check(undo->isEnabled(), "unpublished HEAD undo is enabled");
        auto index = git(root.path(), {"write-tree"});
        whenModal("gitLogActionConfirm",
                  [] { qobject_cast<QDialog *>(QApplication::activeModalWidget())->accept(); });
        undo->trigger();
        check(changed && beforeCount == 0 && git(root.path(), {"rev-parse", "HEAD"}) == parent &&
                  git(root.path(), {"write-tree"}) == index &&
                  QFileInfo::exists(root.filePath("feature.txt")),
              "Undo UI preserves files and index without forcing draft save");
        git(root.path(), {"reset", "--hard", head});
        changed = false;
        auto revertMenu = std::unique_ptr<QMenu>(gitlogui::contextMenu(
            &panel, root.path(), tip, head, false,
            [&](QString) {
                ++beforeCount;
                return true;
            },
            [&] {
                changed = true;
                panel.refresh();
            }));
        whenModal("gitLogActionConfirm", [] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto mainline = dialog->findChild<QComboBox *>("revertMainline");
            check(mainline && mainline->count() == 2, "merge revert requires mainline selection");
            mainline->setCurrentIndex(0);
            dialog->accept();
        });
        revertMenu->findChild<QAction *>("gitLogRevertCommit")->trigger();
        check(changed && beforeCount == 1 && !QFileInfo::exists(root.filePath("feature.txt")) &&
                  QFileInfo::exists(root.filePath("main.txt")),
              "Revert UI handles merge mainline and refreshes log");
        gitlog::Commit published;
        for (const auto &c : log.commits)
            if (c.oid == base)
                published = c;
        auto publishedMenu =
            std::unique_ptr<QMenu>(gitlogui::contextMenu(&panel, root.path(), published, base, false));
        check(!publishedMenu->findChild<QAction *>("gitLogUndoCommit")->isEnabled(),
              "known remote commit cannot be undone");
        changed = false;
        auto branchMenu = std::unique_ptr<QMenu>(gitlogui::contextMenu(
            &panel, root.path(), published, {}, false,
            [&](QString) {
                ++beforeCount;
                return true;
            },
            [&] {
                changed = true;
                panel.refresh();
            }));
        whenModal("gitLogActionConfirm", [] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            dialog->findChild<QLineEdit *>("gitLogBranchName")->setText("review-from-log");
            dialog->accept();
        });
        branchMenu->findChild<QAction *>("gitLogNewBranch")->trigger();
        check(changed && git(root.path(), {"branch", "--show-current"}) == "review-from-log" &&
                  git(root.path(), {"rev-parse", "HEAD"}) == base.toLatin1(),
              "New Branch starts at selected revision");
        panel.close();
        put(root.filePath("after.txt"), "new local commit\n");
        git(root.path(), {"add", "."});
        git(root.path(), {"commit", "-qm", "after branch"});
        const auto outgoing = QString::fromLatin1(git(root.path(), {"rev-parse", "HEAD"}));
        ProjectWindow window(root.path());
        window.show();
        Console *console = nullptr;
        for (auto widget : window.findChildren<QWidget *>())
            if (auto c = dynamic_cast<Console *>(widget))
                console = c;
        check(console, "project console");
        console->showGitLog(root.path());
        auto live = window.findChild<QTreeWidget *>("gitCommits");
        auto publication = [&] {
            for (int i = 0; i < live->topLevelItemCount(); ++i) {
                auto item = live->topLevelItem(i);
                if (item->data(0, Qt::UserRole).toString() == outgoing)
                    return item->data(0, Qt::UserRole + 2).toInt();
            }
            return -1;
        };
        check(await([&] {
                  return window.branchButton->text() == "review-from-log" &&
                         publication() == int(gitlog::Publication::LocalOnly);
              }),
              "project displays unpushed commit before external push");
        git(root.path(), {"push", "origin", "review-from-log"});
        check(git(root.path(), {"rev-parse", "HEAD"}) == outgoing.toLatin1(), "push leaves HEAD unchanged");
        check(await([&] { return publication() == int(gitlog::Publication::RemoteKnown); }),
              "remote reference changes refresh graph without HEAD change or manual refresh");
        window.close();
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
