// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "git/changedfilesview.h"
#include "../support/Modal.h"
#include "git/gitactions.h"
#include <QTest>
#include <stdexcept>

static void check(bool result, const char *message) {
    if (!result)
        throw std::runtime_error(message);
}
static QByteArray git(QString root, QStringList args) {
    auto result = gitprocess::execute(root, args);
    if (result.code)
        throw std::runtime_error(result.err.constData());
    return result.out.trimmed();
}
static void write(QString path, QByteArray value) {
    QSaveFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(value) == value.size() && file.commit(),
          "write fixture");
}
int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QTemporaryDir work, remote, config;
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    QTimer dismiss;
    QObject::connect(&dismiss, &QTimer::timeout, &app, [] {
        if (auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget()))
            box->accept();
    });
    dismiss.start(10);
    auto input = [&](QString value) {
        whenModal("inputDialog", [value] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            check(dialog, "expected branch input");
            dialog->findChild<QLineEdit *>()->setText(value);
            dialog->accept();
        });
    };
    auto confirmAdd = [] {
        whenModal("gitAddPreview", [] {
            auto dialog = QApplication::activeModalWidget();
            auto list = dialog->findChild<QTreeView *>("gitAddFiles");
            check(list && list->model()->rowCount() > 0, "add preview lists files");
            dialog->findChild<QPushButton *>("gitAddConfirm")->click();
        });
    };
    try {
        git(work.path(), {"init", "-b", "main"});
        git(work.path(), {"config", "user.name", "Fixture"});
        git(work.path(), {"config", "user.email", "fixture@example.invalid"});
        auto unborn = gitui::readBranches(work.path());
        check(unborn.items.size() == 1 && unborn.items[0].name == "main" && unborn.items[0].current &&
                  unborn.items[0].unborn,
              "unborn branch remains visible");
        write(work.filePath("literal[1].txt"), "original\n");
        write(work.filePath("literal1.txt"), "other\n");
        confirmAdd();
        check(gitui::stagePath(nullptr, work.path(), "literal[1].txt"),
              "stage literal filename on unborn branch");
        check(git(work.path(), {"ls-files", "--cached"}) == "literal[1].txt", "pathspec must be literal");
        QDir(work.path()).mkdir("directory");
        write(work.filePath("directory/a.txt"), "a\n");
        write(work.filePath("directory/b.txt"), "b\n");
        confirmAdd();
        check(gitui::stagePath(nullptr, work.path(), "directory"), "stage directory");
        check(git(work.path(), {"ls-files", "--cached"}).split('\n').size() == 3,
              "directory staging stays scoped");
        confirmAdd();
        check(gitui::stagePath(nullptr, work.path(), ""), "stage project root");
        git(work.path(), {"commit", "-m", "base"});
        auto base = git(work.path(), {"rev-parse", "HEAD"});
        write(work.filePath("literal[1].txt"), "changed\n");
        write(work.filePath("literal1.txt"), "separate\n");
        check(!gitui::stagePath(nullptr, work.path(), "literal[1].txt"),
              "add UI excludes tracked modifications");
        check(git(work.path(), {"diff", "--cached", "--name-only"}).isEmpty(),
              "tracked modification remains unstaged");
        check(!gitui::stagePath(nullptr, work.path(), "../outside"), "reject paths outside project");
        int before = 0;
        input("feature/work");
        check(gitui::createBranch(nullptr, work.path(),
                                  [&] {
                                      ++before;
                                      return true;
                                  }),
              "create and switch branch");
        auto branches = gitui::readBranches(work.path());
        check(branches.error.isEmpty(), "read branches");
        gitui::Branch mainBranch, featureBranch;
        for (const auto &branch : branches.items) {
            if (branch.name == "main")
                mainBranch = branch;
            if (branch.name == "feature/work") {
                featureBranch = branch;
                check(branch.current, "current branch marked");
            }
        }
        check(before == 1 && !mainBranch.ref.isEmpty(), "branch guard and local list");
        check(!gitui::checkout(nullptr, work.path(), mainBranch, [] { return false; }),
              "cancel before changing worktree");
        check(git(work.path(), {"branch", "--show-current"}) == "feature/work", "cancel preserves branch");
        git(work.path(), {"add", "-A"});
        git(work.path(), {"commit", "-m", "feature commit"});
        check(gitui::checkout(nullptr, work.path(), mainBranch, [] { return true; }),
              "checkout local branch");
        write(work.filePath("literal[1].txt"), "unsaved disk change\n");
        check(!gitui::checkout(nullptr, work.path(), featureBranch, [] { return true; }),
              "never force away conflicting worktree edits");
        QFile local(work.filePath("literal[1].txt"));
        check(local.open(QIODevice::ReadOnly) && local.readAll() == "unsaved disk change\n",
              "checkout keeps local change");
        local.close();
        git(work.path(), {"restore", "--", "literal[1].txt"});
        git(remote.path(), {"init", "--bare"});
        git(work.path(), {"remote", "add", "origin", remote.path()});
        whenModal("gitPush", [] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            check(dialog && dialog->objectName() == "gitPush", "push review dialog");
            auto submit = dialog->findChild<QPushButton *>("gitPushConfirm");
            QElapsedTimer waiting;
            waiting.start();
            while (submit && !submit->isEnabled() && waiting.elapsed() < 10000)
                QTest::qWait(20);
            if (submit && submit->isEnabled()) {
                submit->click();
                return;
            }
            throw std::runtime_error("push button missing");
        });
        check(gitui::push(nullptr, work.path()), "push to local bare remote");
        check(git(remote.path(), {"rev-parse", "refs/heads/main"}) == base,
              "remote receives reviewed branch");
        check(git(work.path(), {"rev-parse", "--abbrev-ref", "@{upstream}"}) == "origin/main",
              "upstream configured");
        git(remote.path(), {"branch", "remote-only", QString::fromLatin1(base)});
        check(gitui::fetch(nullptr, work.path()), "fetch remote refs");
        git(work.path(), {"remote", "set-head", "origin", "main"});
        gitui::Branch remoteBranch;
        for (const auto &branch : gitui::readBranches(work.path()).items) {
            check(branch.name != "origin/HEAD", "symbolic remote HEAD is not a checkout target");
            if (branch.name == "origin/remote-only")
                remoteBranch = branch;
        }
        check(remoteBranch.remote, "remote branch discovered");
        input("tracking-test");
        check(gitui::checkout(nullptr, work.path(), remoteBranch, [] { return true; }),
              "checkout remote tracking branch");
        check(git(work.path(), {"rev-parse", "--abbrev-ref", "@{upstream}"}) == "origin/remote-only",
              "tracking branch points to remote");
        bool historySeen = false;
        QTimer inspect;
        QObject::connect(&inspect, &QTimer::timeout, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "gitHistory")
                return;
            auto commits = dialog->findChild<QTreeWidget *>("gitCommits");
            auto files = dialog->findChild<ChangedFilesView *>("gitLogFiles");
            if (!commits->topLevelItemCount() || files->loading() ||
                !files->findPath("literal[1].txt").isValid())
                return;
            check(files->model()->rowCount(files->findPath("")) == 1,
                  "path scoped history lists selected file");
            historySeen = true;
            dialog->reject();
        });
        inspect.start(10);
        QTimer::singleShot(5000, &inspect, [&] {
            if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        gitui::history(nullptr, work.path(), "literal[1].txt");
        inspect.stop();
        check(historySeen, "asynchronous history file list loaded");
        QTimer::singleShot(0, &app, [] {
            if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        gitui::history(nullptr, work.path(), "");
        QTest::qWait(50);
        GitBranchMenu menu(nullptr, {}, [] { return true; }, [] {});
        menu.setWorkspace(work.path());
        menu.popup(QPoint(100, 100));
        QElapsedTimer wait;
        wait.start();
        bool loaded = false;
        while (!loaded && wait.elapsed() < 3000) {
            QTest::qWait(10);
            for (auto submenu : menu.findChildren<QMenu *>())
                for (auto action : submenu->actions())
                    if (action->text().contains("tracking-test"))
                        loaded = true;
        }
        menu.close();
        check(loaded, "branch menu loads asynchronously");
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
