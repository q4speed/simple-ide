// SPDX-License-Identifier: GPL-3.0-only
#include "projectfiletree.h"
#include "treevisibility.h"
#include "asyncresult.h"
#include "documentservice.h"
#include "layout/layoutstate.h"
#include "common/theme.h"
#include "common/treeappearance.h"

namespace {
constexpr int PathRole = Qt::UserRole + 1;
constexpr int IgnoredLoadingRole = Qt::UserRole + 6;
constexpr int IgnoredLoadedRole = Qt::UserRole + 3;
constexpr int TrackedLoadedRole = Qt::UserRole + 5;
struct IgnoredEntries {
    QFileInfoList children;
    QSet<QString> expandable;
};

void setLazyIndicator(QTreeWidgetItem *item, bool expandable) {
    item->setChildIndicatorPolicy(expandable ? QTreeWidgetItem::ShowIndicator
                                             : QTreeWidgetItem::DontShowIndicatorWhenChildless);
}

class FileDrag final : public QMimeData {
  public:
    const ProjectTree *source;
    QStringList paths;
    bool singleFile = false;
    explicit FileDrag(const ProjectTree *tree) : source(tree) {
        setData("application/x-simple-ide-project-files", "move");
    }
};
} // namespace

QStringList ProjectTree::selectionPaths(const QList<QTreeWidgetItem *> &items) {
    const QSet<QTreeWidgetItem *> selected(items.begin(), items.end());
    QStringList paths;
    for (auto item : items) {
        const auto file = item->data(0, Qt::UserRole);
        const auto path = file.isValid() ? file.toString() : item->data(0, PathRole).toString();
        if (path.isEmpty()) continue; // Project root.
        bool covered = false;
        for (auto parent = item->parent(); parent && parent->parent(); parent = parent->parent()) {
            if (selected.contains(parent)) {
                covered = true;
                break;
            }
        }
        if (!covered)
            paths << path;
    }
    return paths;
}

QMimeData *ProjectTree::mimeData(const QList<QTreeWidgetItem *> &items) const {
    auto data = std::make_unique<FileDrag>(this);
    data->paths = selectionPaths(items);
    data->singleFile = items.size() == 1 && items.first()->data(0, Qt::UserRole).isValid();
    return data->paths.isEmpty() ? nullptr : data.release();
}

void ProjectTree::mouseDoubleClickEvent(QMouseEvent *event) {
    // Qt delivers the second press as a double click. Keep arrow clicks independent.
    const auto pos = event->position().toPoint();
    const auto index = indexAt(pos);
    if (event->button() == Qt::LeftButton && index.isValid() && model()->hasChildren(index)) {
        const auto rect = visualRect(index);
        const int distance = isRightToLeft() ? pos.x() - rect.right() : rect.left() - pos.x();
        if (distance > 0 && distance <= indentation()) {
            QTreeWidget::mousePressEvent(event);
            return;
        }
    }
    QTreeWidget::mouseDoubleClickEvent(event);
}

void ProjectTree::startDrag(Qt::DropActions) {
    // The filesystem owns the move. Qt's default startDrag would remove the source rows again.
    auto data = static_cast<FileDrag *>(mimeData(selectedItems()));
    if (!data)
        return;
    auto drag = new QDrag(this);
    drag->setMimeData(data);
    QLabel label(data->paths.size() == 1 ? QFileInfo(data->paths.first()).fileName()
                                         : QString("%1 项").arg(data->paths.size()));
    label.setTextFormat(Qt::PlainText);
    label.setMargin(5);
    label.adjustSize();
    drag->setPixmap(label.grab());
    drag->setHotSpot(QPoint(-8, -8));
    activeDrag = data;
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
    activeDrag.clear();
}

const QMimeData *ProjectTree::dragData(const QDropEvent *event) const {
    // Some native drag backends wrap the original MIME object.
    return event->source() == this && activeDrag ? activeDrag.data() : event->mimeData();
}

QString ProjectTree::draggedFile(const QDropEvent *event) const {
    auto data = dynamic_cast<const FileDrag *>(dragData(event));
    if (!data || data->source != this || !data->singleFile) return {};
    return data->paths.first();
}

void ProjectTree::dragEnterEvent(QDragEnterEvent *event) {
    QTreeWidget::dragEnterEvent(event);
    auto data = dynamic_cast<const FileDrag *>(dragData(event));
    if (data && data->source == this && event->possibleActions().testFlag(Qt::MoveAction)) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        event->ignore();
    }
}

QTreeWidgetItem *ProjectTree::destination(const QDropEvent *event) const {
    auto data = dynamic_cast<const FileDrag *>(dragData(event));
    auto item = itemAt(event->position().toPoint());
    if (!data || data->source != this || !item || item->data(0, Qt::UserRole).isValid())
        return nullptr;
    const auto folder = item->data(0, PathRole).toString();
    bool changesParent = false;
    for (const auto &path : data->paths) {
        if (folder == path || folder.startsWith(path + "/"))
            return nullptr;
        if (path.left(qMax(0, path.lastIndexOf('/'))) != folder)
            changesParent = true;
    }
    return changesParent ? item : nullptr;
}

void ProjectTree::dragMoveEvent(QDragMoveEvent *event) {
    QTreeWidget::dragMoveEvent(event); // Preserve edge scrolling.
    auto folder = destination(event);
    const auto index = indexFromItem(folder);
    if (dropFolder != index) {
        dropFolder = index;
        expandTimer.stop();
        if (folder && !folder->isExpanded())
            expandTimer.start(600);
        viewport()->update();
    }
    if (folder) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ProjectTree::dragLeaveEvent(QDragLeaveEvent *event) {
    expandTimer.stop();
    dropFolder = QModelIndex();
    viewport()->update();
    QTreeWidget::dragLeaveEvent(event);
}

void ProjectTree::dropEvent(QDropEvent *event) {
    auto folder = destination(event);
    expandTimer.stop();
    dropFolder = QModelIndex();
    viewport()->update();
    setState(NoState);
    if (!folder || !moveRequested) {
        event->ignore();
        return;
    }
    const auto paths = static_cast<const FileDrag *>(dragData(event))->paths;
    const auto target = folder->data(0, PathRole).toString();
    event->setDropAction(Qt::MoveAction);
    event->accept();
    moveRequested(paths, target);
}

ProjectFileTree::ProjectFileTree(QTreeWidget *view) : QObject(view), tree(view) {
    connect(tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
        auto path = item->data(0, PathRole).toString();
        if (!item->data(0, Qt::UserRole).isValid()) {
            if (snapshot.isIgnored(path))
                populateIgnored(item);
            else
                populateTracked(item);
        }
    });
}

void ProjectFileTree::reset(const QString &directory) {
    cancelSelection();
    root = directory;
    snapshot = {};
    pendingSavedColors.clear();
    delete treeState;
    treeState = nullptr;
    treeNodes.clear();
    tree->clear();
    treeState = layoutstate::tree(tree, "project.files", root);
}

void ProjectFileTree::apply(const Snapshot &next) {
    const bool firstScan = !node("");
    const bool changed = next.ignored != snapshot.ignored || next.directories != snapshot.directories ||
                         next.children != snapshot.children || next.expandableIgnored != snapshot.expandableIgnored;
    snapshot = next;
    for (auto it = pendingSavedColors.begin(); it != pendingSavedColors.end();)
        if (snapshot.revisions.value(it.key()) == it.value())
            it = pendingSavedColors.erase(it);
        else
            ++it;
    if (changed || reconcilePending || tree->topLevelItemCount() == 0)
        drawTree();
    reconcilePending = false;
    if (firstScan) continueSelection();
}

void ProjectFileTree::selectFile(const QString &path) {
    pendingSelection = path;
    continueSelection();
}

void ProjectFileTree::continueSelection() {
    if (pendingSelection.isEmpty() || !node("")) return;
    QString parent;
    for (const auto &part : pendingSelection.split('/')) {
        auto folder = node(parent);
        if (!folder || folder->data(0, Qt::UserRole).isValid()) break;
        const auto child = parent.isEmpty() ? part : parent + "/" + part;
        folder->setExpanded(true);
        auto item = node(child);
        if (!item && folder->data(0, IgnoredLoadingRole).toBool())
            return; // Continue when the asynchronous directory listing arrives.
        if (!item) break;
        if (child == pendingSelection && item->data(0, Qt::UserRole).isValid()) {
            cancelSelection();
            tree->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect);
            tree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
            tree->setFocus(Qt::OtherFocusReason);
            return;
        }
        parent = child;
    }
    cancelSelection();
    if (selectionFailed) selectionFailed();
}

void ProjectFileTree::revealFolder(const QString &path) {
    if (auto item = node(path)) {
        if (snapshot.isIgnored(path)) {
            item->setData(0, IgnoredLoadedRole, false);
            populateIgnored(item);
        }
        item->setExpanded(true);
    }
}

void ProjectFileTree::removeFile(const QString &path) {
    if (path.isEmpty()) return;
    pendingSavedColors.remove(path);
    // Removing a folder invalidates all its loaded descendants, including ignored entries.
    if (auto item = treeNodes.take(path)) {
        // A fast undo can restore the same snapshot before the next scan.
        reconcilePending = true;
        if (item->childCount()) {
            const auto prefix = path + "/";
            treeNodes.removeIf([&](auto it) { return it.key().startsWith(prefix); });
            pendingSavedColors.removeIf([&](auto it) { return it.key().startsWith(prefix); });
        }
        delete item;
    }
}

void ProjectFileTree::saved(const QString &path, const QByteArray &bytes) {
    if (snapshot.isIgnored(path))
        pendingSavedColors.remove(path);
    else if (bytes.size() <= 1024 * 1024)
        pendingSavedColors[path] = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    else {
        QFileInfo info(QDir(root).filePath(path));
        pendingSavedColors[path] = QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ":" +
                                   QByteArray::number(info.size());
    }
}

void ProjectFileTree::populateIgnored(QTreeWidgetItem *item) {
    if (item->data(0, IgnoredLoadedRole).toBool())
        return;
    item->setData(0, IgnoredLoadedRole, true);
    item->setData(0, IgnoredLoadingRole, true);
    auto path = item->data(0, PathRole).toString();
    const QPersistentModelIndex index(tree->indexFromItem(item));
    tasks::read(
        this,
        [abs = QDir(root).filePath(path)] {
            IgnoredEntries entries;
            if (QFileInfo(abs).isSymLink())
                return entries;
            entries.children = QDir(abs).entryInfoList(
                QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::DirsFirst | QDir::Name);
            entries.children.removeIf(projecttree::hidden);
            for (const auto &child : std::as_const(entries.children))
                if (child.isDir() && projecttree::hasVisibleChildren(child))
                    entries.expandable.insert(child.fileName());
            return entries;
        },
        [this, index, path](const IgnoredEntries &entries) {
            if (!index.isValid())
                return;
            auto target = tree->itemFromIndex(index);
            target->setData(0, IgnoredLoadingRole, false);
            if (target->data(0, PathRole).toString() != path) {
                target->setData(0, IgnoredLoadedRole, false);
                if (target->isExpanded())
                    populateIgnored(target);
                return;
            }
            for (const auto &child : entries.children) {
                auto relative = path + "/" + child.fileName();
                if (treeNodes.contains(relative))
                    continue;
                bool directory = child.isDir() && !child.isSymLink();
                auto node = new ProjectTreeItem(target, {child.fileName()});
                node->setIcon(0, projectIcon(child.fileName(), directory));
                node->setData(0, PathRole, relative);
                treeNodes.insert(relative, node);
                node->setData(0, ProjectTreeItem::GitIgnoredRole, true);
                node->setForeground(0, QColor(theme::gitIgnored));
                node->setToolTip(0, "Git 已忽略 · " + relative);
                if (directory)
                    setLazyIndicator(node, entries.expandable.contains(child.fileName()));
                else
                    node->setData(0, Qt::UserRole, relative);
            }
            target->sortChildren(0, Qt::AscendingOrder);
            target->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
            if (pendingSelection.startsWith(path + "/"))
                continueSelection();
        });
}

void ProjectFileTree::populateTracked(QTreeWidgetItem *item) {
    if (item->data(0, TrackedLoadedRole).toBool())
        return;
    item->setData(0, TrackedLoadedRole, true);
    auto parent = item->data(0, PathRole).toString();
    for (const auto &path : snapshot.children.value(parent)) {
        if (treeNodes.contains(path))
            continue;
        auto child = new ProjectTreeItem(item, {QFileInfo(path).fileName()});
        bool directory = snapshot.directories.contains(path);
        child->setData(0, PathRole, path);
        child->setData(0, ProjectTreeItem::GitIgnoredRole, snapshot.isIgnored(path));
        child->setIcon(0, projectIcon(path, directory));
        treeNodes.insert(path, child);
        if (directory)
            setLazyIndicator(child, !snapshot.children.value(path).isEmpty() || snapshot.expandableIgnored.contains(path));
        else
            child->setData(0, Qt::UserRole, path);
        child->setForeground(0, snapshot.isIgnored(path)
                                    ? QColor(theme::gitIgnored)
                                    : theme::gitFileColor(directory
                                                              ? snapshot.directoryChanges.value(path, ' ')
                                                              : (snapshot.untracked.contains(path)
                                                                     ? '?'
                                                                     : snapshot.changes.value(path, ' '))));
    }
    item->sortChildren(0, Qt::AscendingOrder);
    item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
}

void ProjectFileTree::drawTree() {
    if (tree->topLevelItemCount()) {
        // Keep existing item identities, selection and viewport when a handful of files changes.
        auto remove = [&](auto &&self, QTreeWidgetItem *item) -> void {
            for (int n = 0; n < item->childCount(); ++n)
                self(self, item->child(n));
            treeNodes.remove(item->data(0, PathRole).toString());
        };
        auto reconcile = [&](auto &&self, QTreeWidgetItem *parent) -> void {
            auto folder = parent->data(0, PathRole).toString();
            if (snapshot.isIgnored(folder)) {
                if (!parent->childCount() && !parent->data(0, IgnoredLoadingRole).toBool()) {
                    const bool expandable = snapshot.expandableIgnored.contains(folder);
                    setLazyIndicator(parent, expandable);
                    if (expandable) {
                        parent->setData(0, IgnoredLoadedRole, false);
                        if (parent->isExpanded())
                            populateIgnored(parent);
                    }
                }
                return;
            }
            auto paths = snapshot.children.value(folder);
            if (!parent->data(0, TrackedLoadedRole).toBool()) {
                setLazyIndicator(parent, !paths.isEmpty());
                return;
            }
            QSet<QString> desired(paths.begin(), paths.end());
            bool changed = false;
            for (int n = parent->childCount() - 1; n >= 0; --n) {
                auto child = parent->child(n);
                auto path = child->data(0, PathRole).toString();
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
                parent->setData(0, TrackedLoadedRole, false);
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
        tree->setUpdatesEnabled(true);
        return;
    }
    tree->setUpdatesEnabled(false);
    treeNodes.clear();
    tree->clear();
    auto name = QFileInfo(root).fileName();
    if (name.isEmpty())
        name = QDir::toNativeSeparators(root);
    auto project = new ProjectTreeItem(tree, {name});
    project->setData(0, PathRole, QString{});
    treeNodes.insert(QString{}, project);
    project->setIcon(0, projectIcon(name, true));
    project->setToolTip(0, QDir::toNativeSeparators(root));
    auto font = project->font(0);
    font.setWeight(QFont::DemiBold);
    project->setFont(0, font);
    populateTracked(project);
    tree->setUpdatesEnabled(true);
}

void ProjectFileTree::refreshColors(QSet<QString> dirty) {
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
        auto path = item->data(0, PathRole).toString();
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
        item->setForeground(0, theme::gitFileColor(c));
    }
}

void ProjectFileTree::renameTreeItems(const QString &path, const QString &destination) {
    auto item = node(path);
    const bool file = item && item->data(0, Qt::UserRole).isValid();
    if (!file)
        layoutstate::renamedTreePaths(treeState, path, destination);
    const bool moving = QFileInfo(path).path() != QFileInfo(destination).path();
    const auto parent = destination.left(qMax(0, destination.lastIndexOf('/')));
    auto folder = node(parent);
    if (projecttree::hidden(QFileInfo(QDir(root).filePath(destination)))) {
        removeFile(path);
        return;
    }
    if (!item && folder && snapshot.isIgnored(parent)) {
        revealFolder(parent);
        return;
    }
    if (moving && item && !folder) {
        // Undo can return to an unloaded branch. The next scan reconciles its rows.
        removeFile(path);
        return;
    }
    if (moving && item) {
        folder->setExpanded(true);
        const bool current = tree->currentItem() == item;
        item->parent()->removeChild(item);
        folder->addChild(item);
        if (current)
            tree->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
        item->setSelected(true);
    }

    // Remap every loaded descendant without changing a directory into a file.
    QList<QTreeWidgetItem *> pending;
    if (item) pending << item;
    while (!pending.isEmpty()) {
        auto child = pending.takeLast();
        const auto old = child->data(0, PathRole).toString();
        const auto next = documents::renamedPath(old, path, destination);
        treeNodes.remove(old);
        treeNodes.insert(next, child);
        child->setData(0, PathRole, next);
        if (child->data(0, Qt::UserRole).isValid())
            child->setData(0, Qt::UserRole, next);
        if (moving)
            child->setData(0, ProjectTreeItem::GitIgnoredRole, snapshot.isIgnored(parent));
        child->setText(0, QFileInfo(next).fileName());
        child->setToolTip(0, QDir(root).filePath(next));
        for (int i = 0; i < child->childCount(); ++i)
            pending << child->child(i);
    }
    if (item) item->parent()->sortChildren(0, Qt::AscendingOrder);
    if (file) {
        if (pendingSavedColors.contains(path))
            pendingSavedColors.insert(destination, pendingSavedColors.take(path));
        return;
    }
    QHash<QString, QByteArray> colors;
    for (auto it = pendingSavedColors.cbegin(); it != pendingSavedColors.cend(); ++it)
        colors.insert(documents::renamedPath(it.key(), path, destination), it.value());
    pendingSavedColors = std::move(colors);
}
