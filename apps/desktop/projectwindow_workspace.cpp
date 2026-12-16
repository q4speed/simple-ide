// SPDX-License-Identifier: GPL-3.0-only
#include "projectwindow_p.h"
#include "layoutstate.h"
void ProjectWindow::showProjectContext(const QString &path, const QPoint &position) {
    if (auto item = treeNode(path))
        tree->setCurrentItem(item);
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
    add("projectSearch");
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
            git->addAction(command("unstage"));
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

QTreeWidgetItem *ProjectWindow::treeNode(const QString &path) const { return treeNodes.value(path); }

bool ProjectWindow::nodeDirectory(const QString &path) const {
    if (path.isEmpty())
        return true;
    if (auto item = treeNode(path))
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
                    if (path.isEmpty() || untracked == path || untracked.startsWith(path + "/")) {
                        enabled = true;
                        break;
                    }
        }
        else if (id == "unstage") {
            enabled = false;
            if (repo && !snapshot.isIgnored(path))
                for (const auto &staged : snapshot.staged)
                    if (path.isEmpty() || staged == path || staged.startsWith(path + "/")) {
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
        QMessageBox::warning(this, "打开项目", "项目目录不存在，可能已被移动或删除。\n" + path);
        return;
    }
    if (!canClose())
        return;
    if (!QFileInfo(path).isDir()) {
        message("项目目录已失效：" + path, systemmessages::State::Warning);
        return;
    }
    openRoot(path);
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
    pendingSavedColors.clear();
    baselineRequests.clear();
    branchButton->setText("读取branch…");
    branchButton->setEnabled(false);
    branchMenu->setWorkspace(root);
    projectTitle->setText(projectTitle->fontMetrics().elidedText(
        QFileInfo(root).fileName().isEmpty() ? root : QFileInfo(root).fileName(), Qt::ElideRight, 195));
    projectTitle->setIcon(recentprojects::icon(root));
    projectTitle->setToolTip(root + "\n打开或切换最近项目");
    projectMenu->setCurrentProject(root);
    delete treeState;
    treeState = nullptr;
    treeNodes.clear();
    tree->clear();
    treeState = layoutstate::tree(tree, "project.files", root);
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
    if (scanning) {
        if (urgent)
            rescanRequested = true;
        return;
    }
    scanning = true;
    auto owner = ws;
    const auto revision = pathRevision;
    auto watch = new QFutureWatcher<Snapshot>(this);
    connect(watch, &QFutureWatcherBase::finished, this, [this, watch, owner, revision] {
        scanning = false;
        auto next = watch->result();
        watch->deleteLater();
        if (owner != ws || revision != pathRevision) {
            rescanRequested = false;
            scan();
            return;
        }
        if (next.canceled)
            return;
        bool changed = next.paths != snapshot.paths || next.ignored != snapshot.ignored ||
                       next.directories != snapshot.directories;
        if (rescanRequested) {
            rescanRequested = false;
            QTimer::singleShot(0, this, [this] { scan(); });
        }
        bool localGitChanged=snapshot.head!=next.head || snapshot.changes!=next.changes || snapshot.staged!=next.staged || snapshot.untracked!=next.untracked || snapshot.gitAdded!=next.gitAdded;
        auto oldHead = snapshot.head;
        auto oldGitHead = snapshot.gitHead;
        const bool referencesChanged = snapshot.gitRefs != next.gitRefs || snapshot.branch != next.branch;
        auto previousRevisions = std::move(snapshot.revisions);
        snapshot = std::move(next);
        codeNavigation->filesChanged(previousRevisions,snapshot.revisions);
        if (console->isVisible()) {
            if(oldGitHead!=snapshot.gitHead || referencesChanged)console->refreshGitLog();
            else if(localGitChanged)console->refreshLocalChanges();
        }
        auto branch = snapshot.branch;
        if (!branch.isEmpty() && snapshot.gitHead.isEmpty())
            branch += "（尚无提交）";
        if (branch.isEmpty() && snapshot.gitRepository)
            branch = snapshot.gitHead.isEmpty() ? "尚无提交" : "游离 HEAD · " + snapshot.gitHead.left(8);
        branchButton->setText(snapshot.gitRepository ? branch : "未使用 Git");
        branchButton->setToolTip(snapshot.gitRepository ? "Git 分支 · " + branch : "当前项目没有 Git 仓库");
        branchButton->setEnabled(snapshot.gitRepository);
        updateGitActions();
        for (auto it = pendingSavedColors.begin(); it != pendingSavedColors.end();)
            if (snapshot.revisions.value(it.key()) == it.value())
                it = pendingSavedColors.erase(it);
            else
                ++it;
        if (changed || tree->topLevelItemCount() == 0)
            drawTree();
        if (!snapshot.error.isEmpty())
            message(snapshot.error, systemmessages::State::Error);
        for (auto e : docs.keys()) {
            auto &d = docs[e];
            if (previousRevisions.value(d.path) == snapshot.revisions.value(d.path) &&
                oldHead == snapshot.head && (!d.compareGit || oldGitHead == snapshot.gitHead))
                continue;
            reloadDocument(e, oldHead != snapshot.head || (d.compareGit && oldGitHead != snapshot.gitHead));
        }
        refreshTreeColors();
        updateMode();

    });
    auto token = scanCancellation;
    watch->setFuture(QtConcurrent::run([owner, token] { return owner->scan(token); }));
}

void ProjectWindow::baseline(Editor *e) {
    const auto request = ++baselineRequests[e];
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
    auto w = new QFutureWatcher<std::optional<QByteArray>>(e);
    connect(w, &QFutureWatcherBase::finished, e, [this, w, e, head, owner, request] {
        auto data = w->result();
        w->deleteLater();
        if (ws == owner && baselineRequests.value(e) == request) {
            if (data)
                e->setBaseline(readText(*data));
            else {
                e->clearBaseline();
                message("无法读取该基线版本");
            }
        }
    });
    w->setFuture(QtConcurrent::run([owner, head, d] {
        bool ok;
        auto bytes = owner->original(head, d.path, ok);
        return ok ? std::optional(bytes) : std::nullopt;
    }));
}

void ProjectWindow::populateIgnored(QTreeWidgetItem *item) {
    if (item->data(0, Qt::UserRole + 3).toBool())
        return;
    item->setData(0, Qt::UserRole + 3, true);
    auto path = item->data(0, Qt::UserRole + 1).toString();
    auto owner = ws;
    auto generation = treeGeneration;
    auto watcher = new QFutureWatcher<QFileInfoList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, owner, generation] {
        auto children = watcher->result();
        watcher->deleteLater();
        if (owner != ws || generation != treeGeneration)
            return;
        QTreeWidgetItem *target = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole + 1).toString() == path) {
                target = *it;
                break;
            }
        if (!target)
            return;
        for (const auto &child : children) {
            auto relative = path + "/" + child.fileName();
            bool directory = child.isDir() && !child.isSymLink();
            auto node = new ProjectTreeItem(target, {child.fileName()});
            node->setIcon(0, projectIcon(child.fileName(), directory));
            node->setData(0, Qt::UserRole + 1, relative);
            treeNodes.insert(relative, node);
            node->setData(0, ProjectTreeItem::GitIgnoredRole, true);
            node->setForeground(0, QColor(theme::gitIgnored));
            node->setToolTip(0, "Git 已忽略 · " + relative);
            if (directory)
                node->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            else
                node->setData(0, Qt::UserRole, relative);
        }
        target->sortChildren(0, Qt::AscendingOrder);
        if (children.isEmpty())
            target->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
    });
    watcher->setFuture(QtConcurrent::run([owner, path] {
        auto abs = QDir(owner->root).filePath(path);
        if (QFileInfo(abs).isSymLink())
            return QFileInfoList{};
        return QDir(abs).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                                       QDir::DirsFirst | QDir::Name);
    }));
}

void ProjectWindow::populateTracked(QTreeWidgetItem *item) {
    if (item->data(0, Qt::UserRole + 5).toBool())
        return;
    item->setData(0, Qt::UserRole + 5, true);
    auto parent = item->data(0, Qt::UserRole + 1).toString();
    for (const auto &path : snapshot.children.value(parent)) {
        if (treeNodes.contains(path))
            continue;
        auto child = new ProjectTreeItem(item, {QFileInfo(path).fileName()});
        bool directory = snapshot.directories.contains(path);
        child->setData(0, Qt::UserRole + 1, path);
        child->setData(0, ProjectTreeItem::GitIgnoredRole, snapshot.isIgnored(path));
        child->setIcon(0, projectIcon(path, directory));
        treeNodes.insert(path, child);
        if (directory)
            child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        else
            child->setData(0, Qt::UserRole, path);
        child->setForeground(0, snapshot.isIgnored(path)
                                    ? QColor(theme::gitIgnored)
                                    : statusColor(directory ? snapshot.directoryChanges.value(path, ' ')
                                                            : (snapshot.untracked.contains(path)
                                                                   ? '?'
                                                                   : snapshot.changes.value(path, ' '))));
    }
    item->sortChildren(0, Qt::AscendingOrder);
}

void ProjectWindow::drawTree() {
    if (tree->topLevelItemCount()) {
        // Keep existing item identities, selection and viewport when a handful of files changes.
        auto remove = [&](auto &&self, QTreeWidgetItem *item) -> void {
            for (int n = 0; n < item->childCount(); ++n)
                self(self, item->child(n));
            treeNodes.remove(item->data(0, Qt::UserRole + 1).toString());
        };
        auto reconcile = [&](auto &&self, QTreeWidgetItem *parent) -> void {
            auto folder = parent->data(0, Qt::UserRole + 1).toString();
            if (snapshot.isIgnored(folder) || !parent->data(0, Qt::UserRole + 5).toBool())
                return;
            auto paths = snapshot.children.value(folder);
            QSet<QString> desired(paths.begin(), paths.end());
            bool changed = false;
            for (int n = parent->childCount() - 1; n >= 0; --n) {
                auto child = parent->child(n);
                auto path = child->data(0, Qt::UserRole + 1).toString();
                bool wasDirectory = !child->data(0, Qt::UserRole).isValid();
                if (!desired.contains(path) || wasDirectory != snapshot.directories.contains(path) ||
                    child->data(0, ProjectTreeItem::GitIgnoredRole).toBool() != snapshot.isIgnored(path)) {
                    remove(remove, child);
                    delete child;
                    changed = true;
                }
            }
            for (const auto &path : paths)
                if (!treeNodes.contains(path)) {
                    changed = true;
                    break;
                }
            if (changed) {
                parent->setData(0, Qt::UserRole + 5, false);
                populateTracked(parent);
            }
            for (int n = 0; n < parent->childCount(); ++n) {
                auto child = parent->child(n);
                if (!child->data(0, Qt::UserRole).isValid())
                    self(self, child);
            }
        };
        tree->setUpdatesEnabled(false);
        reconcile(reconcile, tree->topLevelItem(0));
        refreshTreeColors();
        tree->setUpdatesEnabled(true);
        return;
    }
    ++treeGeneration;
    tree->setUpdatesEnabled(false);
    treeNodes.clear();
    tree->clear();
    auto name = QFileInfo(ws->root).fileName();
    if (name.isEmpty())
        name = QDir::toNativeSeparators(ws->root);
    auto project = new ProjectTreeItem(tree, {name});
    project->setData(0, Qt::UserRole + 1, QString{});
    treeNodes.insert(QString{}, project);
    project->setIcon(0, projectIcon(name, true));
    project->setToolTip(0, QDir::toNativeSeparators(ws->root));
    auto font = project->font(0);
    font.setWeight(QFont::DemiBold);
    project->setFont(0, font);
    populateTracked(project);
    refreshTreeColors();
    tree->setUpdatesEnabled(true);
}

void ProjectWindow::refreshTreeColors() {
    QSet<QString> dirty;
    for (auto e : docs.keys())
        if (e->code->isModified())
            dirty.insert(docs[e].path);
    for (auto it = pendingSavedColors.cbegin(); it != pendingSavedColors.cend(); ++it)
        dirty.insert(it.key());
    auto status = [&](const QString &path) {
        char c = (snapshot.untracked.contains(path) ? '?' : snapshot.changes.value(path, ' '));
        return dirty.contains(path) && c != 'A' && c != '?' && c != 'D' ? 'M' : c;
    };
    QSet<QString> dirtyDirectories;
    for (auto path : dirty) {
        while (!path.isEmpty()) {
            auto slash = path.lastIndexOf('/');
            path = slash < 0 ? QString{} : path.left(slash);
            dirtyDirectories.insert(path);
        }
    }
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
        auto item = *it;
        auto path = item->data(0, Qt::UserRole + 1).toString();
        if (snapshot.isIgnored(path)) {
            item->setForeground(0, QColor(theme::gitIgnored));
            item->setToolTip(0, "Git 已忽略 · " + path);
            continue;
        }
        char c = ' ';
        if (item->data(0, Qt::UserRole).isValid())
            c = status(path);
        else {
            c = snapshot.directoryChanges.value(path, ' ');
            if (dirtyDirectories.contains(path) && c != '?' && c != 'A')
                c = 'M';
            if (path.isEmpty() && c != ' ')
                c = 'M';
        }
        item->setForeground(0, statusColor(c));
    }
}
