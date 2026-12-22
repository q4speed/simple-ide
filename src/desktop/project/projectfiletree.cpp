// SPDX-License-Identifier: GPL-3.0-only
#include "projectfiletree.h"
#include "asyncresult.h"
#include "documentservice.h"
#include "layout/layoutstate.h"
#include "common/theme.h"
#include "common/treeappearance.h"

namespace {
constexpr int PathRole = Qt::UserRole + 1;
constexpr int IgnoredLoadedRole = Qt::UserRole + 3;
constexpr int TrackedLoadedRole = Qt::UserRole + 5;
class FileDrag final : public QMimeData {
  public:
    const ProjectTree *source;
    QStringList paths;
    explicit FileDrag(const ProjectTree *tree) : source(tree) {
        setData("application/x-simple-ide-project-files", "move");
    }
};
} // namespace

QMimeData *ProjectTree::mimeData(const QList<QTreeWidgetItem *> &items) const {
    auto data = std::make_unique<FileDrag>(this);
    for (auto item : items) {
        const auto path = item->data(0, Qt::UserRole).toString();
        if (path.isEmpty())
            return nullptr;
        data->paths << path;
    }
    return data->paths.isEmpty() ? nullptr : data.release();
}

void ProjectTree::startDrag(Qt::DropActions) {
    // The filesystem owns the move. Qt's default startDrag would remove the source rows again.
    auto data = static_cast<FileDrag *>(mimeData(selectedItems()));
    if (!data)
        return;
    auto drag = new QDrag(this);
    drag->setMimeData(data);
    QLabel label(data->paths.size() == 1 ? QFileInfo(data->paths.first()).fileName()
                                         : QString("%1 个文件").arg(data->paths.size()));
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
    if (!data || data->source != this || data->paths.size() != 1) return {};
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
    for (const auto &path : data->paths)
        if (path.left(qMax(0, path.lastIndexOf('/'))) != folder)
            return item;
    return nullptr;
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
    bool changed = next.paths != snapshot.paths || next.ignored != snapshot.ignored ||
                   next.directories != snapshot.directories;
    snapshot = next;
    for (auto it = pendingSavedColors.begin(); it != pendingSavedColors.end();)
        if (snapshot.revisions.value(it.key()) == it.value())
            it = pendingSavedColors.erase(it);
        else
            ++it;
    if (changed || reconcilePending || tree->topLevelItemCount() == 0)
        drawTree();
    reconcilePending = false;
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
    auto path = item->data(0, PathRole).toString();
    const QPersistentModelIndex index(tree->indexFromItem(item));
    tasks::read(
        this,
        [abs = QDir(root).filePath(path)] {
            if (QFileInfo(abs).isSymLink())
                return QFileInfoList{};
            return QDir(abs).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                                           QDir::DirsFirst | QDir::Name);
        },
        [this, index, path](const QFileInfoList &children) {
            if (!index.isValid())
                return;
            auto target = tree->itemFromIndex(index);
            if (target->data(0, PathRole).toString() != path) {
                target->setData(0, IgnoredLoadedRole, false);
                if (target->isExpanded())
                    populateIgnored(target);
                return;
            }
            for (const auto &child : children) {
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
                    node->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                else
                    node->setData(0, Qt::UserRole, relative);
            }
            target->sortChildren(0, Qt::AscendingOrder);
            if (children.isEmpty())
                target->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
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
            child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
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
            if (snapshot.isIgnored(folder) || !parent->data(0, TrackedLoadedRole).toBool())
                return;
            auto paths = snapshot.children.value(folder);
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
    if (auto item = node(path); item && QFileInfo(path).path() != QFileInfo(destination).path()) {
        const auto parent = destination.left(qMax(0, destination.lastIndexOf('/')));
        auto folder = node(parent);
        if (!folder) {
            removeFile(path);
            return;
        }
        folder->setExpanded(true);
        const bool current = tree->currentItem() == item;
        item->parent()->removeChild(item);
        folder->addChild(item);
        treeNodes.remove(path);
        treeNodes.insert(destination, item);
        item->setData(0, PathRole, destination);
        item->setData(0, Qt::UserRole, destination);
        item->setData(0, ProjectTreeItem::GitIgnoredRole, snapshot.isIgnored(parent));
        item->setToolTip(0, destination);
        if (current)
            tree->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
        item->setSelected(true);
        folder->sortChildren(0, Qt::AscendingOrder);
        if (pendingSavedColors.contains(path))
            pendingSavedColors.insert(destination, pendingSavedColors.take(path));
        return;
    }
    layoutstate::renamedTreePaths(treeState, path, destination);
    QHash<QString, QByteArray> colors;
    for (auto it = pendingSavedColors.cbegin(); it != pendingSavedColors.cend(); ++it)
        colors.insert(documents::renamedPath(it.key(), path, destination), it.value());
    pendingSavedColors = std::move(colors);
    QHash<QString, QTreeWidgetItem *> nodes;
    for (auto it = treeNodes.cbegin(); it != treeNodes.cend(); ++it) {
        const auto next = documents::renamedPath(it.key(), path, destination);
        auto item = it.value();
        if (next != it.key()) {
            item->setData(0, PathRole, next);
            if (item->data(0, Qt::UserRole).isValid())
                item->setData(0, Qt::UserRole, next);
            item->setText(0, QFileInfo(next).fileName());
            item->setToolTip(0, QDir(root).filePath(next));
        }
        nodes.insert(next, item);
    }
    treeNodes = std::move(nodes);
}
