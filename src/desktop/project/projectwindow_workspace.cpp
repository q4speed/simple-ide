// SPDX-License-Identifier: GPL-3.0-only
#include "blamegutter.h"
#include "common/dialogui.h"
#include "projectwindow_p.h"
#include "git/changevisibility.h"

void ProjectWindow::showProjectContext(const QString &path, const QPoint &position) {
    if (auto item = fileTree->node(path))
        tree->setCurrentItem(item, 0, item->isSelected() ? QItemSelectionModel::NoUpdate
                                                       : QItemSelectionModel::ClearAndSelect);
    {
        QScopedValueRollback<std::optional<QString>> scope(contextPath, path);
        updateGitActions();
        std::unique_ptr<QMenu> menu(createProjectMenu(path));
        menu->exec(position);
    }
    updateGitActions();
}

QMenu *ProjectWindow::createProjectMenu(const QString &path) {
    auto menu = new QMenu(this);
    menu->setObjectName("projectContextMenu");
    bool directory = nodeDirectory(path);
    auto add = [&](QString id) {
        if (auto action = command(id))
            menu->addAction(action);
    };
    if (!directory)
        menu->addAction("打开", this, [this, path] { open(path); });
    add("renamePath");
    if (!path.isEmpty()) {
        auto remove = menu->addAction("删除…", this, [this, path] { deleteProjectFile(path); });
        remove->setObjectName("deleteProjectFile");
        remove->setToolTip("确认后将选中项及全部子目录移到系统回收站（Backspace / Delete）");
        remove->setEnabled(!QFileInfo(QDir(ws->root).filePath(path)).isSymLink());
    }
    add("projectSearch");
    menu->addSeparator();
    for (const bool redo : {false, true}) {
        const auto &stack = redo ? fileRedo : fileUndo;
        const QString verb = redo ? "重做" : "撤销";
        auto action = menu->addAction(verb, this, [this, redo] { replayFileAction(redo); });
        action->setEnabled(!stack.isEmpty());
        action->setShortcut(redo ? QKeySequence::Redo : QKeySequence::Undo);
        action->setToolTip(redo ? "重新执行刚撤销的文件树操作" : "撤销上一次文件树操作");
    }
    menu->addSeparator();
    auto copy = menu->addAction("复制", this, [this, path] { copyProjectItems(path); });
    copy->setEnabled(!path.isEmpty());
    copy->setShortcut(QKeySequence::Copy);
    copy->setToolTip("复制选中的文件和文件夹，包含所有子目录");
    auto paste = menu->addAction("粘贴", this, [this, path] { pasteProjectItems(path); });
    const auto mime = QApplication::clipboard()->mimeData();
    paste->setEnabled(mime && mime->hasUrls());
    paste->setShortcut(QKeySequence::Paste);
    paste->setToolTip(directory ? "粘贴到此目录，同名时保留两份" : "粘贴到文件所在目录，同名时保留两份");
    menu->addSeparator();
    add("copyRelativePath");
    add("copyAbsolutePath");
    add("revealDirectory");
    menu->addSeparator();
    menu->addAction(directory ? "最近修改…" : "此文件的最近修改…", this,
                    [this, path, directory] { history(!directory, directory ? QString{} : path); });
    if (snapshot.gitRepository) {
        auto git = menu->addMenu("Git");
        if (!snapshot.isIgnored(path)) {
            if (!directory)
                git->addAction(command("gitDiff"));
            git->addAction(command("stage"));
            git->addAction(command("gitHistory"));
            git->addSeparator();
        }
        for (const auto &id : {"commit", "pull", "push", "fetch"})
            git->addAction(command(id));
        git->addSeparator();
        git->addAction(command("branches"));
        git->addAction(command("newBranch"));
    }
    return menu;
}

bool ProjectWindow::nodeDirectory(const QString &path) const {
    if (path.isEmpty())
        return true;
    if (auto item = fileTree->node(path))
        return !item->data(0, Qt::UserRole).isValid();
    return QFileInfo(QDir(ws->root).filePath(path)).isDir();
}

QString ProjectWindow::nodeFolder(const QString &path) const {
    auto folder = nodeDirectory(path) ? path : QFileInfo(path).path();
    return folder == "." ? QString{} : folder;
}

QString ProjectWindow::gitTarget() const {
    if (contextPath)
        return *contextPath;
    if (treeTargetPreferred && tree->currentItem())
        return tree->currentItem()->data(0, Qt::UserRole + 1).toString();
    if (auto editor = active(); editor && docs.contains(editor))
        return docs.value(editor).path;
    return tree->currentItem() ? tree->currentItem()->data(0, Qt::UserRole + 1).toString() : QString{};
}

void ProjectWindow::updateGitActions() {
    if (auto action = command("renamePath")) {
        const auto path = ws ? gitTarget() : QString{};
        const QFileInfo info(ws ? QDir(ws->root).filePath(path) : QString{});
        action->setEnabled(!path.isEmpty() && info.exists() && !info.isSymLink());
    }
    if (!ws || repoActions.isEmpty())
        return;
    auto path = gitTarget();
    const bool repo = snapshot.gitRepository;
    for (auto action : repoActions) {
        auto id = action->property("commandId").toString();
        bool enabled = repo;
        if (id == "push" || id == "pull")
            enabled = repo && !snapshot.branch.isEmpty() && !snapshot.gitHead.isEmpty();
        else if (id == "gitDiff")
            enabled = repo && !path.isEmpty() && !nodeDirectory(path) && !snapshot.isIgnored(path);
        else if (id == "gitHistory")
            enabled = repo && !snapshot.gitHead.isEmpty() && !snapshot.isIgnored(path);
        else if (id == "stage") {
            enabled = false;
            if (repo && !snapshot.isIgnored(path))
                for (const auto &untracked : snapshot.untracked)
                    if (gitui::offerUntracked(untracked) &&
                        (path.isEmpty() || untracked == path || untracked.startsWith(path + "/"))) {
                        enabled = true;
                        break;
                    }
        }
        action->setEnabled(enabled);
    }
}

void ProjectWindow::switchProject(const QString &path) {
    if (openProjectRequested) {
        openProjectRequested(path);
        return;
    }
    if (ws && recentprojects::same(path, ws->root))
        return;
    if (!QFileInfo(path).isDir()) {
        message("项目目录不存在：" + path, systemmessages::State::Warning);
        dialogui::notice(this, "打开项目", "项目目录不存在，可能已被移动或删除。\n" + path);
        return;
    }
    if (!canClose())
        return;
    if (!QFileInfo(path).isDir()) {
        message("项目目录已失效：" + path, systemmessages::State::Warning);
        return;
    }
    if (closeStillValid()) {
        finishClose();
        openRoot(path);
    }
}

void ProjectWindow::openRoot(const QString &requested) {
    const auto root = recentprojects::normalized(requested);
    searchPanel->reset();
    console->stopAll();
    while (tabs->count()) {
        auto w = tabs->widget(0);
        tabs->removeTab(0);
        w->deleteLater();
    }
    docs.clear();
    snapshot = {};
    branchButton->setText("读取branch…");
    branchButton->setEnabled(false);
    branchMenu->setWorkspace(root);
    projectTitle->setText(projectTitle->fontMetrics().elidedText(
        QFileInfo(root).fileName().isEmpty() ? root : QFileInfo(root).fileName(), Qt::ElideRight, 195));
    projectTitle->setIcon(recentprojects::icon(root));
    projectTitle->setToolTip(root + "\n打开或切换最近项目");
    projectMenu->setCurrentProject(root);
    fileUndo.clear();
    fileRedo.clear();
    fileTree->reset(root);
    if (!watcher.directories().isEmpty())
        watcher.removePaths(watcher.directories());
    if (!watcher.files().isEmpty())
        watcher.removePaths(watcher.files());
    watcher.addPath(root);
    scanCancellation->store(true);
    scanCancellation = std::make_shared<std::atomic_bool>(false);
    ws = std::make_shared<Workspace>(root);
    runController->setProject(root);
    codeNavigation->setProject(root);
    QSettings().setValue("workspace", ws->root);
    recentprojects::remember(ws->root);
    setWindowTitle(QFileInfo(root).fileName() + " — Simple IDE");
    updateMode();
    scan();
}

void ProjectWindow::scan(bool urgent) {
    if (copyingFiles)
        return;
    if (scanning) {
        if (urgent)
            rescanRequested = true;
        return;
    }
    scanning = true;
    auto owner = ws;
    const auto revision = pathRevision;
    auto token = scanCancellation;
    tasks::read(
        this, [owner, token] { return owner->scan(token); },
        [this, owner, revision](Snapshot next) {
            scanning = false;
            if (owner != ws || revision != pathRevision) {
                rescanRequested = false;
                scan();
                return;
            }
            if (next.canceled)
                return;
            if (rescanRequested) {
                rescanRequested = false;
                QTimer::singleShot(0, this, [this] { scan(); });
            }
            bool localGitChanged = snapshot.head != next.head || snapshot.changes != next.changes ||
                                   snapshot.staged != next.staged || snapshot.untracked != next.untracked ||
                                   snapshot.gitAdded != next.gitAdded;
            auto oldHead = snapshot.head;
            auto oldGitHead = snapshot.gitHead;
            const bool referencesChanged = snapshot.gitRefs != next.gitRefs || snapshot.branch != next.branch;
            auto previousRevisions = std::move(snapshot.revisions);
            snapshot = std::move(next);
            codeNavigation->filesChanged(previousRevisions, snapshot.revisions);
            if (console->isVisible()) {
                if (oldGitHead != snapshot.gitHead || referencesChanged)
                    console->refreshGitLog();
                else if (localGitChanged)
                    console->refreshLocalChanges();
            }
            auto branch = snapshot.branch;
            if (!branch.isEmpty() && snapshot.gitHead.isEmpty())
                branch += "（尚无提交）";
            if (branch.isEmpty() && snapshot.gitRepository)
                branch = snapshot.gitHead.isEmpty() ? "尚无提交" : "游离 HEAD · " + snapshot.gitHead.left(8);
            branchButton->setText(snapshot.gitRepository ? branch : "未使用 Git");
            branchButton->setToolTip(snapshot.gitRepository ? "Git 分支 · " + branch
                                                            : "当前项目没有 Git 仓库");
            branchButton->setEnabled(snapshot.gitRepository);
            updateGitActions();
            fileTree->apply(snapshot);
            if (!snapshot.error.isEmpty())
                message(snapshot.error, systemmessages::State::Error);
            for (auto e : docs.keys()) {
                auto &d = docs[e];
                if (d.blame && oldGitHead != snapshot.gitHead)
                    d.blame->refresh(ws->root, d.path);
                if (previousRevisions.value(d.path) == snapshot.revisions.value(d.path) &&
                    oldHead == snapshot.head && (!d.compareGit || oldGitHead == snapshot.gitHead))
                    continue;
                reloadDocument(e,
                               oldHead != snapshot.head || (d.compareGit && oldGitHead != snapshot.gitHead));
            }
            refreshTreeColors();
            updateMode();
        });
}

void ProjectWindow::baseline(Editor *e) {
    const auto request = ++docs[e].baselineRequest;
    auto d = docs.value(e);
    auto head = d.compareGit ? snapshot.gitHead : snapshot.head;
    if (d.compareGit && snapshot.gitRepository && head.isEmpty()) {
        e->setBaseline({});
        return;
    }
    if ((d.deleted && !d.compareGit) || head.isEmpty()) {
        e->clearBaseline();
        return;
    }
    auto owner = ws;
    if (d.compareGit ? snapshot.gitAdded.contains(d.path) : snapshot.changes.value(d.path) == 'A') {
        e->setBaseline({});
        return;
    }
    tasks::read(
        e,
        [owner, head, d] {
            bool ok;
            auto bytes = owner->original(head, d.path, ok);
            return ok ? std::optional(bytes) : std::nullopt;
        },
        [this, e, owner, request](std::optional<QByteArray> data) {
            if (ws == owner && docs.contains(e) && docs[e].baselineRequest == request) {
                if (data)
                    e->setBaseline(readText(*data));
                else {
                    e->clearBaseline();
                    message("无法读取该基线版本");
                }
            }
        });
}

void ProjectWindow::refreshTreeColors() {
    QSet<QString> dirty;
    for (auto e : docs.keys())
        if (e->code->isModified())
            dirty.insert(docs[e].path);
    fileTree->refreshColors(std::move(dirty));
}
