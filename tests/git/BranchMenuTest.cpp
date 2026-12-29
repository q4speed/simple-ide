// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "../support/Modal.h"
#include "common/appearance.h"
#include "git/gitactions.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(QString root, QStringList args) {
    auto r = gitprocess::execute(root, args);
    check(!r.code, r.err.constData());
    return r.out.trimmed();
}
void put(QString path, QByteArray bytes) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "fixture file");
}
bool await(std::function<bool()> f) {
    QElapsedTimer time;
    time.start();
    while (!f() && time.elapsed() < 6000)
        QTest::qWait(20);
    return f();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, settings;
    QCoreApplication::setOrganizationName("SimpleIDE.BranchMenuTest");
    QStandardPaths::setTestModeEnabled(true);
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(settings.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QTimer dismiss;
    int messages = 0;
    QObject::connect(&dismiss, &QTimer::timeout, &app, [&] {
        if (auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget()))
            if (box->objectName() != "gitDeleteBranch") {
                ++messages;
                box->accept();
            }
    });
    dismiss.start(10);
    auto branch = [&](QString name) {
        auto all = gitui::readBranches(root.path());
        check(all.error.isEmpty(), "read branch list");
        for (auto b : all.items)
            if (b.name == name)
                return b;
        throw std::runtime_error("branch missing");
    };
    auto answer = [&](QMessageBox::StandardButton choice, std::function<void()> change = {}) {
        whenModal("gitDeleteBranch", [&, choice, change] {
            auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            check(box && box->button(QMessageBox::Ok)->text() == "确认", "explicit delete action");
            check(box->button(QMessageBox::Cancel)->isDefault(), "delete defaults to cancel");
            if (change)
                change();
            box->button(choice)->click();
        });
    };
    try {
        git(root.path(), {"init", "-b", "main"});
        git(root.path(), {"config", "user.name", "Fixture"});
        git(root.path(), {"config", "user.email", "fixture@example.invalid"});
        put(root.filePath("base.txt"), "base\n");
        git(root.path(), {"add", "-A"});
        git(root.path(), {"commit", "-m", "base"});
        auto base = git(root.path(), {"rev-parse", "HEAD"});
        git(root.path(), {"branch", "merged"});
        git(root.path(), {"branch", "cancel-delete"});
        check(!gitui::deleteBranch(nullptr, root.path(), branch("main")), "cannot delete checked out branch");
        answer(QMessageBox::Cancel);
        check(!gitui::deleteBranch(nullptr, root.path(), branch("cancel-delete")), "cancel deletion");
        check(git(root.path(), {"rev-parse", "refs/heads/cancel-delete"}) == base, "cancel preserves branch");
        answer(QMessageBox::Ok);
        check(gitui::deleteBranch(nullptr, root.path(), branch("merged")), "delete merged branch");
        check(gitprocess::execute(root.path(), {"show-ref", "--verify", "refs/heads/merged"}).code != 0,
              "branch ref removed");
        git(root.path(), {"switch", "-c", "unmerged"});
        put(root.filePath("feature.txt"), "feature\n");
        git(root.path(), {"add", "-A"});
        git(root.path(), {"commit", "-m", "feature"});
        auto tip = git(root.path(), {"rev-parse", "HEAD"});
        git(root.path(), {"switch", "main"});
        answer(QMessageBox::Ok);
        check(!gitui::deleteBranch(nullptr, root.path(), branch("unmerged")),
              "unmerged branch is never force deleted");
        check(git(root.path(), {"rev-parse", "refs/heads/unmerged"}) == tip,
              "unmerged work remains recoverable");
        git(root.path(), {"branch", "race"});
        answer(QMessageBox::Ok,
               [&] { git(root.path(), {"update-ref", "refs/heads/race", QString::fromLatin1(tip)}); });
        check(!gitui::deleteBranch(nullptr, root.path(), branch("race")),
              "branch moved during confirmation is retained");
        check(git(root.path(), {"rev-parse", "refs/heads/race"}) == tip, "moved branch preserved");
        const QString longName = "feature/a-long-branch-name-that-must-display-in-the-branch-menu";
        git(root.path(), {"branch", longName});
        git(root.path(), {"update-ref", "refs/remotes/origin/main", QString::fromLatin1(base)});
        QWidget window;
        QHBoxLayout layout(&window);
        QToolButton button;
        button.setFixedWidth(100);
        button.setText("main");
        layout.addWidget(&button);
        window.show();
        QAction commit("commit…", &window), pull("pull", &window), push("push…", &window),
            fetch("fetch", &window);
        QAction create("New Branch…", &window);
        create.setShortcut(QKeySequence("Ctrl+Alt+N"));
        create.setProperty("branchCreate", true);
        pull.setProperty("commandId", "pull");
        push.setProperty("commandId", "push");
        int pullRequests = 0, pushRequests = 0;
        QObject::connect(&pull, &QAction::triggered, &window, [&] { ++pullRequests; });
        QObject::connect(&push, &QAction::triggered, &window, [&] { ++pushRequests; });
        QObject::connect(&create, &QAction::triggered, &window, [&] {
            check(gitui::createBranch(&window, root.path(), [] { return true; }), "create branch action");
        });
        GitBranchMenu menu(&window, {&commit, &pull, &push, &fetch, &create}, [] { return true; }, [] {});
        menu.setWorkspace(root.path());
        button.setMenu(&menu);
        button.setPopupMode(QToolButton::InstantPopup);
        auto loaded = [&] {
            for (auto child : menu.findChildren<QMenu *>("gitBranchActions"))
                if (child->property("branchRef") == "refs/heads/main")
                    return true;
            return false;
        };
        menu.popup(button.mapToGlobal(QPoint(0, button.height())));
        check(await(loaded), "branch menu loads");
        check(menu.width() >= 320, "dropdown width is independent from small branch button");
        check(menu.actionGeometry(&create).width() > menu.fontMetrics().horizontalAdvance(create.text()) + 80,
              "create text and shortcut have space");
        int count = 0;
        for (auto child : menu.findChildren<QMenu *>("gitBranchActions")) {
            ++count;
            const auto ref = child->property("branchRef").toString();
            auto remove = child->findChild<QAction *>("gitDeleteBranchAction");
            if (ref == "refs/heads/main")
                check(remove && !remove->isEnabled(), "current branch delete disabled");
            if (ref == "refs/heads/cancel-delete")
                check(remove && remove->isEnabled(), "other local branch delete available");
            if (ref.startsWith("refs/remotes/"))
                check(!remove, "remote branches never expose local delete action");
        }
        auto group = [&](QString id) {
            for (auto button : menu.findChildren<QToolButton *>("gitBranchGroup"))
                if (button->property("groupId") == id)
                    return button;
            throw std::runtime_error("branch group missing");
        };
        auto actionsFor = [&](QString ref) {
            for (auto child : menu.findChildren<QMenu *>("gitBranchActions"))
                if (child->property("branchRef") == ref)
                    return child;
            throw std::runtime_error("branch action menu missing");
        };
        auto currentActions = actionsFor("refs/heads/main");
        bool hasPull = false, hasPush = false;
        for (auto action : currentActions->actions()) {
            if (action->property("commandId") == "pull") {
                hasPull = true;
                action->trigger();
            }
            if (action->property("commandId") == "push") {
                hasPush = true;
                action->trigger();
            }
        }
        check(hasPull && hasPush && pullRequests == 1 && pushRequests == 1,
              "current branch reuses pull and push actions");
        auto remoteActions = actionsFor("refs/remotes/origin/main");
        check(remoteActions->findChild<QAction *>("gitNewBranchFrom"),
              "remote branch supports creating from selected ref");
        group("Remote")->click();
        check(menu.isVisible() && !remoteActions->menuAction()->isVisible(),
              "collapse Remote inside same popup");
        group("Remote")->click();
        group("remote:origin")->click();
        check(!remoteActions->menuAction()->isVisible(), "remote origin group collapses independently");
        group("remote:origin")->click();
        check(remoteActions->menuAction()->isVisible(), "remote origin expands in same popup");
        auto search = menu.findChild<QLineEdit *>("gitBranchFilter");
        check(search, "branch filter exists");
        search->setText("unmerged");
        check(actionsFor("refs/heads/unmerged")->menuAction()->isVisible() &&
                  !remoteActions->menuAction()->isVisible(),
              "filter only matching branches");
        search->clear();
        if (argc > 1)
            menu.grab().save(QString::fromLocal8Bit(argv[1]));
        menu.close();
        menu.popup(button.mapToGlobal(QPoint(0, button.height())));
        check(await(loaded), "refresh branch menu");
        check(menu.findChildren<QMenu *>("gitBranchActions").size() == count,
              "refresh releases old branch submenus");
        menu.close();
        whenModal("inputDialog", [] {
            auto input = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            input->findChild<QLineEdit *>()->setText("created-from-menu");
            input->accept();
        });
        create.trigger();
        check(git(root.path(), {"branch", "--show-current"}) == "created-from-menu",
              "create action switches to new branch");
        auto fromInput = [&](QString name) {
            whenModal("inputDialog", [name] {
                auto input = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                input->findChild<QLineEdit *>()->setText(name);
                input->accept();
            });
        };
        fromInput("from-selected-local");
        check(gitui::createBranch(
                  &window, root.path(), [] { return true; }, "refs/heads/unmerged"),
              "create from selected local branch");
        check(git(root.path(), {"rev-parse", "HEAD"}) == tip,
              "selected local tip is used, not previously current HEAD");
        fromInput("from-selected-remote");
        check(gitui::createBranch(
                  &window, root.path(), [] { return true; }, "refs/remotes/origin/main"),
              "create from selected remote branch");
        check(git(root.path(), {"rev-parse", "HEAD"}) == base, "selected remote tip is used");
        QTemporaryDir remote;
        check(remote.isValid(), "temporary remote");
        git(remote.path(), {"init", "--bare", "-b", "main"});
        git(root.path(), {"remote", "add", "origin", remote.path()});
        git(root.path(), {"push", "origin", "main", "unmerged"});
        git(root.path(), {"config", "fetch.prune", "false"});
        check(branch("origin/unmerged").remote, "remote branch initially visible");
        git(remote.path(), {"branch", "-D", "unmerged"});
        put(root.filePath("base.txt"), "pending changes\n");
        check(gitui::fetch(&window, root.path()), "fetch after remote branch deletion");
        const auto refreshed = gitui::readBranches(root.path());
        check(refreshed.error.isEmpty(), "reload branch list after fetch");
        for (const auto &item : refreshed.items)
            check(item.ref != "refs/remotes/origin/unmerged", "fetch removes deleted remote branch");
        check(branch("origin/main").remote && git(root.path(), {"rev-parse", "refs/heads/unmerged"}) == tip,
              "fetch preserves remaining remote and local branches");
        check(git(root.path(), {"diff", "--name-only"}) == "base.txt", "fetch preserves local changes");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
