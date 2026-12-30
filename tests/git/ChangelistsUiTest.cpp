// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include "changelists.h"
#include "commitmodel.h"
#include "git/gitui.h"
#include "git/localchangespanel.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
QByteArray git(QString root, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(root);
    p.start("git", args);
    check(p.waitForFinished(10000) && p.exitCode() == 0, "git fixture command");
    return p.readAllStandardOutput().trimmed();
}
void put(QString path, QByteArray text) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly), "write fixture");
    f.write(text);
}
bool await(std::function<bool()> fn) {
    QElapsedTimer timer;
    timer.start();
    while (!fn() && timer.elapsed() < 15000)
        QTest::qWait(10);
    return fn();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    workbench::applyStyle(app);
    QCoreApplication::setOrganizationName("SimpleIDE.ChangelistsUiTest");
    QTemporaryDir config, repo;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QString root = QFileInfo(repo.path()).canonicalFilePath();
    try {
        git(root, {"init", "-q"});
        git(root, {"config", "user.name", "Fixture"});
        git(root, {"config", "user.email", "fixture@example.invalid"});
        for (const auto &name : {"a.txt", "b.txt", "c.txt"})
            put(root + "/" + name, "old\n");
        git(root, {"add", "."});
        git(root, {"commit", "-qm", "base"});
        for (const auto &name : {"a.txt", "b.txt", "c.txt"})
            put(root + "/" + name, "new\n");
        git(root, {"add", "c.txt"});
        auto originalIndex = git(root, {"write-tree"});
        auto store = changelists::Store::acquire(root);
        QString initial = store->defaultId(), later, testing;
        check(store->observe({"a.txt", "b.txt", "c.txt"}).isEmpty() &&
                  store->create("稍后提交", &later).isEmpty() &&
                  store->create("本地测试", &testing).isEmpty(),
              "prepare local categories");
        check(store->move({"b.txt"}, later).isEmpty() && store->move({"c.txt"}, testing).isEmpty(),
              "group working and staged paths independently");
        QDir().mkpath(root + "/nested");
        put(root + "/.gitkeep", "");
        put(root + "/nested/.gitkeep", "");
        LocalChangesPanel panel(root + "/nested");
        panel.resize(900, 350);
        panel.show();
        auto grouped = panel.findChild<ChangedFilesView *>("localChangesFiles");
        check(await([&] { return !grouped->loading() && grouped->findPath("b.txt").isValid(); }),
              "local changes populated");
        check(!grouped->findPath(".gitkeep").isValid() && !grouped->findPath("nested/.gitkeep").isValid(),
              "untracked placeholders are absent from local changes");
        check(grouped->model()->rowCount(grouped->rootIndex()) == 3, "three independent list headings");
        check(grouped->findPath("b.txt").data(Qt::UserRole + 2).toString() == later,
              "correct local grouping");
        if (argc > 1)
            panel.grab().save(QString::fromLocal8Bit(argv[1]));
        bool opened = false;
        panel.openFile = [&](QString path) { opened = path == root + "/b.txt"; };
        grouped->setCurrentIndex(grouped->findPath("b.txt"));
        grouped->scrollTo(grouped->currentIndex());
        QTest::qWait(10);
        QTest::mouseClick(grouped->viewport(), Qt::LeftButton, Qt::NoModifier,
                          grouped->visualRect(grouped->currentIndex()).center());
        QTest::mouseDClick(grouped->viewport(), Qt::LeftButton, Qt::NoModifier,
                           grouped->visualRect(grouped->currentIndex()).center());
        check(opened, "double click opens actual file");
        check(git(root, {"write-tree"}) == originalIndex, "classification never changes Git index");
        QWidget owner;
        QString failure;
        int phase = 0;
        QTimer poll;
        poll.setInterval(15);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "commitDialog")
                return;
            auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
            auto lists = dialog->findChild<QComboBox *>("commitChangelist");
            if (!files || files->loading())
                return;
            try {
                if (phase == 0) {
                    if (!files->findPath("a.txt").isValid())
                        return;
                    check(lists->currentData().toString() == initial, "commit prioritizes default list");
                    check(files->checkedPaths() == QSet<QString>{"a.txt"} &&
                              !files->findPath("b.txt").isValid() && !files->findPath("c.txt").isValid() &&
                              !files->findPath(".gitkeep").isValid() && !files->findPath("nested/.gitkeep").isValid(),
                          "other categories cannot leak into default commit selection");
                    phase = 1;
                    lists->setCurrentIndex(lists->findData(later));
                } else if (phase == 1) {
                    check(files->checkedPaths() == QSet<QString>{"b.txt"},
                          "manual category switch only selects its own paths");
                    files->checkPath("b.txt", false);
                    phase = 2;
                    lists->setCurrentIndex(lists->findData(initial));
                } else if (phase == 2) {
                    check(files->checkedPaths() == QSet<QString>{"a.txt"}, "checkboxes isolated by category");
                    phase = 3;
                    lists->setCurrentIndex(lists->findData(later));
                } else if (phase == 3) {
                    check(files->checkedPaths().isEmpty(), "manual exclusions retained when switching back");
                    phase = 4;
                    lists->setCurrentIndex(lists->findData(initial));
                    dialog->findChild<QPlainTextEdit *>("commitMessage")
                        ->setPlainText("feat: selected default category");
                } else if (phase == 4) {
                    auto submit = dialog->findChild<QToolButton *>("commitSubmit");
                    if (!submit->isEnabled())
                        return;
                    if (argc > 2)
                        dialog->grab().save(QString::fromLocal8Bit(argv[2]));
                    phase = 5;
                    poll.stop();
                    submit->click();
                }
            } catch (const std::exception &e) {
                failure = e.what();
                poll.stop();
                dialog->reject();
            }
        });
        QTimer timeout;
        timeout.setSingleShot(true);
        timeout.start(20000);
        QObject::connect(&timeout, &QTimer::timeout, &app, [&] {
            failure = "commit UI timed out";
            poll.stop();
            if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        poll.start();
        gitui::commit(&owner, root);
        timeout.stop();
        poll.stop();
        check(failure.isEmpty(), qPrintable(failure));
        check(phase == 5, "commit submitted");
        check(git(root, {"diff-tree", "--no-commit-id", "--name-only", "-r", "HEAD"}) == "a.txt",
              "only selected category committed");
        check(git(root, {"diff", "--name-only"}) == "b.txt" &&
                  git(root, {"diff", "--cached", "--name-only"}) == "c.txt",
              "pending work and unrelated staged content preserved");
        check(store->owner("b.txt") == later && store->owner("c.txt") == testing,
              "pending categories preserved after commit");
        panel.refresh();
        check(await([&] { return !grouped->loading() && !grouped->findPath("a.txt").isValid(); }),
              "committed file removed from Local Changes");
        check(store->setDefault(later).isEmpty(), "set new default");
        int visits = 0;
        QObject::disconnect(&poll, nullptr, &app, nullptr);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "commitDialog")
                return;
            auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
            if (files->loading() || !files->findPath("b.txt").isValid())
                return;
            auto lists = dialog->findChild<QComboBox *>("commitChangelist");
            if (lists->currentData().toString() != later)
                failure = "new dialog did not use current default";
            lists->setCurrentIndex(lists->findData(testing));
            ++visits;
            dialog->reject();
        });
        for (int i = 0; i < 2; ++i) {
            poll.start();
            timeout.start(20000);
            gitui::commit(&owner, root);
            poll.stop();
            timeout.stop();
        }
        check(failure.isEmpty() && visits == 2,
              "every opening prioritizes default instead of previously selected category");
        put(root + "/b.txt", "staged-b\n");
        git(root, {"add", "b.txt"});
        put(root + "/b.txt", "working-b\n");
        put(root + "/d.txt", "unselected working file\n");
        QObject::disconnect(&poll, nullptr, &app, nullptr);
        bool workingSubmitted = false, selectedWorking = false;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "commitDialog")
                return;
            auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
            if (files->loading() || !files->findPath("b.txt").isValid())
                return;
            if (!selectedWorking) {
                if (files->checkedPaths() != QSet<QString>{"b.txt", "d.txt"} ||
                    !files->findPath("d.txt").isValid() || dialog->findChild<QComboBox *>("commitSource")) {
                    failure = "commit must show all staged and unstaged working-tree files without Source";
                    dialog->reject();
                    return;
                }
                files->checkPath("d.txt", false);
                selectedWorking = true;
            }
            dialog->findChild<QPlainTextEdit *>("commitMessage")
                ->setPlainText("fix: selected working file only");
            auto submit = dialog->findChild<QToolButton *>("commitSubmit");
            if (!submit->isEnabled())
                return;
            workingSubmitted = true;
            poll.stop();
            submit->click();
        });
        poll.start();
        timeout.start(20000);
        gitui::commit(&owner, root);
        timeout.stop();
        poll.stop();
        check(workingSubmitted && failure.isEmpty(), "selected working-tree commit completes");
        check(git(root, {"show", "HEAD:b.txt"}) == "working-b" &&
                  git(root, {"diff", "--name-only"}).isEmpty() &&
                  git(root, {"diff", "--cached", "--name-only"}) == "c.txt" &&
                  git(root, {"ls-tree", "--name-only", "HEAD", "--", "d.txt"}).isEmpty() &&
                  QFileInfo::exists(root + "/d.txt") && store->owner("d.txt") == later,
              "commit uses latest selected disk contents and preserves unselected files and staged groups");
        const QString project = root + "/nested";
        QDir().mkpath(project + "/src/deep");
        QDir().mkpath(project + "/src-other");
        put(project + "/src/a.txt", "alpha");
        put(project + "/src/deep/b.txt", "beta");
        put(project + "/src-other/a.txt", "not a descendant");
        const QString a = "nested/src/a.txt", b = "nested/src/deep/b.txt", sibling = "nested/src-other/a.txt";
        check(store->observe({a, b, sibling, "c.txt", "d.txt"}).isEmpty() &&
                  store->move({b}, testing).isEmpty(), "split folder changes between categories");
        auto verifyScope = [&](const QString &path, QSet<QString> expected, QSet<QString> other) {
            bool switched = false;
            QTimer inspect;
            bool verified = false;
            QObject::connect(&inspect, &QTimer::timeout, &owner, [&] {
                auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog || dialog->objectName() != "commitDialog") return;
                auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
                if (files->loading() || !files->model()->rowCount()) return;
                auto lists = dialog->findChild<QComboBox *>("commitChangelist");
                if (!switched) {
                    verified = lists->count() == store->lists().size() && lists->currentData() == later &&
                               files->checkedPaths() == expected && !files->findPath(b).isValid();
                    files->checkPath("d.txt", true);
                    expected.insert("d.txt");
                    verified &= files->checkedPaths() == expected;
                    switched = true;
                    lists->setCurrentIndex(lists->findData(testing));
                    return;
                }
                verified &= files->checkedPaths() == other && !files->findPath(a).isValid();
                dialog->reject();
            });
            inspect.start(15);
            timeout.start();
            gitui::commit(&owner, project, path);
            timeout.stop();
            check(verified, qPrintable("incorrect initial scope or manual selection: " + path));
        };
        verifyScope("src/a.txt", {a}, {});
        verifyScope("src/deep/b.txt", {}, {b});
        verifyScope("src", {a}, {b});
        verifyScope("", {a, sibling}, {b});
        verifyScope("no-changes", {}, {});
        check(store->defaultId() == later && store->owner(b) == testing, "scoped commits preserve groups");
        git(root, {"add", "--", "nested/.gitkeep"});
        panel.refresh();
        check(await([&] { return !grouped->loading() && grouped->findPath("nested/.gitkeep").isValid(); }),
              "explicitly staged placeholders remain visible");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
