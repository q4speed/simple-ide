// SPDX-License-Identifier: GPL-3.0-only
#include "changedfilesview.h"
#include "latesttask.h"
#include "treeappearance.h"
namespace {
constexpr auto groupMime = "application/x-simple-ide-changelist-files";
QThreadPool &pool() {
    static QThreadPool pool;
    static bool configured = [] {
        pool.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(configured);
    return pool;
}
class Model final : public QAbstractItemModel {
  public:
    filetree::TreePtr tree;
    int columns;
    bool checkable = false, groupDragging = false;
    const QString dragToken = QUuid::createUuid().toString(QUuid::WithoutBraces);
    std::function<bool(QSet<QString>, QString)> dropped;
    QSet<QString> dragPaths(const QMimeData *mime) const {
        if (!tree || !mime || !mime->hasFormat(groupMime))
            return {};
        auto bytes = mime->data(groupMime);
        if (bytes.size() > 1024 * 1024)
            return {};
        auto payload = QJsonDocument::fromJson(bytes).object();
        if (payload["token"].toString() != dragToken || !payload["paths"].isArray())
            return {};
        auto values = payload["paths"].toArray();
        if (values.isEmpty() || values.size() > 10000)
            return {};
        QSet<QString> paths;
        for (auto value : values) {
            auto path = value.toString();
            auto found = tree->paths.constFind(path);
            if (found == tree->paths.constEnd() || !tree->nodes[found.value()].file)
                return {};
            paths << path;
        }
        return paths;
    }
    QStringList mimeTypes() const override { return {groupMime}; }
    Qt::DropActions supportedDragActions() const override {
        return groupDragging ? Qt::MoveAction : Qt::IgnoreAction;
    }
    Qt::DropActions supportedDropActions() const override { return supportedDragActions(); }
    QMimeData *mimeData(const QModelIndexList &indexes) const override {
        if (!groupDragging || !tree)
            return nullptr;
        QSet<QString> paths;
        for (const auto &index : indexes)
            if (index.isValid() && index.model() == this && index.column() == 0 &&
                tree->nodes[id(index)].file)
                paths << tree->nodes[id(index)].path;
        if (paths.isEmpty() || paths.size() > 10000)
            return nullptr;
        QStringList ordered = paths.values();
        ordered.sort();
        QJsonArray values;
        for (const auto &path : ordered)
            values << path;
        auto bytes = QJsonDocument(QJsonObject{{"token", dragToken}, {"paths", values}})
                         .toJson(QJsonDocument::Compact);
        if (bytes.size() > 1024 * 1024)
            return nullptr;
        auto mime = new QMimeData;
        mime->setData(groupMime, bytes);
        return mime;
    }
    bool canDropMimeData(const QMimeData *mime, Qt::DropAction action, int row, int,
                         const QModelIndex &parent) const override {
        if (!groupDragging || !tree || action != Qt::MoveAction || row != -1 || !parent.isValid() ||
            parent.model() != this || !tree->nodes[id(parent)].category)
            return false;
        auto paths = dragPaths(mime);
        if (paths.isEmpty())
            return false;
        const auto group = tree->nodes[id(parent)].group;
        for (const auto &path : paths)
            if (tree->nodes[tree->paths[path]].group != group)
                return true;
        return false;
    }
    bool dropMimeData(const QMimeData *mime, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override {
        if (!canDropMimeData(mime, action, row, column, parent) || !dropped)
            return false;
        return dropped(dragPaths(mime), tree->nodes[id(parent)].group);
    }
    QString label = "Changed files";
    std::function<void()> changed;
    explicit Model(int count, QObject *parent) : QAbstractItemModel(parent), columns(count) {}
    int id(const QModelIndex &i) const { return i.isValid() ? int(i.internalId()) - 1 : -1; }
    QModelIndex node(int id, int column = 0) const {
        if (!tree || id < 0 || id >= tree->nodes.size())
            return {};
        return createIndex(tree->nodes[id].row, column, quintptr(id + 1));
    }
    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override {
        if (!tree || row < 0 || column < 0 || column >= columns || parent.column() > 0)
            return {};
        if (!parent.isValid())
            return row == 0 ? node(0, column) : QModelIndex{};
        auto &children = tree->nodes[id(parent)].children;
        return row < children.size() ? node(children[row], column) : QModelIndex{};
    }
    QModelIndex parent(const QModelIndex &index) const override {
        if (!index.isValid() || !tree)
            return {};
        return node(tree->nodes[id(index)].parent);
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        if (!tree || parent.column() > 0)
            return 0;
        return parent.isValid() ? tree->nodes[id(parent)].children.size() : 1;
    }
    int columnCount(const QModelIndex & = {}) const override { return columns; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        return orientation == Qt::Horizontal && role == Qt::DisplayRole
                   ? (section == 0 ? label : QString("Status"))
                   : QVariant{};
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!tree || !index.isValid())
            return {};
        const auto &n = tree->nodes[id(index)];
        if (role == Qt::DisplayRole)
            return index.column() == 0
                       ? n.name
                       : (n.category ? QString("%1 file%2").arg(n.leaves).arg(n.leaves == 1 ? "" : "s")
                                     : n.detail);
        if (role == Qt::UserRole)
            return n.file ? QVariant(n.path) : QVariant{};
        if (role == Qt::UserRole + 1)
            return n.path;
        if (role == Qt::UserRole + 2)
            return n.group;
        if (role == Qt::ToolTipRole)
            return n.category ? n.name : n.path;
        if (index.column() == 0 && role == Qt::DecorationRole)
            return projectIcon(n.path.isEmpty() ? n.name : n.path, !n.file);
        if (index.column() == 0 && role == Qt::ForegroundRole && n.file)
            return theme::gitFileColor(n.status);
        if (index.column() == 0 && role == Qt::CheckStateRole && checkable)
            return n.checked == 0          ? Qt::Unchecked
                   : n.checked == n.leaves ? Qt::Checked
                                           : Qt::PartiallyChecked;
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &index) const override {
        auto flags = QAbstractItemModel::flags(index);
        if (index.column() == 0 && checkable)
            flags |= Qt::ItemIsUserCheckable;
        if (groupDragging && tree && index.isValid()) {
            const auto &node = tree->nodes[id(index)];
            if (node.file)
                flags |= Qt::ItemIsDragEnabled;
            if (node.category)
                flags |= Qt::ItemIsDropEnabled;
        }
        return flags;
    }
    bool setData(const QModelIndex &index, const QVariant &value, int role) override {
        if (!tree || !index.isValid() || !checkable || index.column() != 0 || role != Qt::CheckStateRole)
            return false;
        bool checked = value.toInt() == Qt::Checked;
        int root = id(index), delta = (checked ? tree->nodes[root].leaves : 0) - tree->nodes[root].checked;
        QVector<int> pending{root};
        QSet<int> parents;
        while (!pending.isEmpty()) {
            int current = pending.takeLast();
            auto &n = tree->nodes[current];
            n.checked = checked ? n.leaves : 0;
            if (n.file) {
                if (checked)
                    tree->selected.insert(n.path);
                else
                    tree->selected.remove(n.path);
            } else
                pending += n.children;
            parents.insert(n.parent);
        }
        for (int ancestor = tree->nodes[root].parent; ancestor >= 0;
             ancestor = tree->nodes[ancestor].parent) {
            tree->nodes[ancestor].checked += delta;
            emit dataChanged(node(ancestor), node(ancestor), {Qt::CheckStateRole});
        }
        for (int p : parents) {
            if (p < 0)
                emit dataChanged(node(0), node(0), {Qt::CheckStateRole});
            else if (!tree->nodes[p].children.isEmpty()) {
                const auto &c = tree->nodes[p].children;
                emit dataChanged(node(c.first()), node(c.last()), {Qt::CheckStateRole});
            }
        }
        if (changed)
            changed();
        return true;
    }
    void reset(filetree::TreePtr value) {
        beginResetModel();
        tree = std::move(value);
        endResetModel();
    }
};
} // namespace
struct ChangedFilesView::Impl {
    ChangedFilesView *view;
    Model *model;
    LatestTask<filetree::Input, filetree::TreePtr> *task;
    bool loading = false, updating = false, grouped = false;
    QString preferred;
    QSet<QString> expanded, seenGroups, dropSelection;
    ChangedFilesView::GroupMove groupMove;
    QPersistentModelIndex dropTarget;
    QModelIndex groupAt(QPoint point) const {
        if (!groupMove || loading || !model->tree || !view->viewport()->rect().contains(point))
            return {};
        QModelIndex result;
        int closest = std::numeric_limits<int>::min();
        for (int id : model->tree->nodes[0].children) {
            auto index = model->node(id);
            auto rect = view->visualRect(index);
            if (model->tree->nodes[id].category && rect.height() > 0 && rect.top() <= point.y() &&
                rect.top() > closest) {
                closest = rect.top();
                result = index;
            }
        }
        return result;
    }
    void highlight(QModelIndex index = {}) {
        if (dropTarget == index)
            return;
        dropTarget = index;
        view->viewport()->update();
    }
    int scroll = 0;
    explicit Impl(ChangedFilesView *v, int columns)
        : view(v), model(new Model(columns, v)),
          task(new LatestTask<filetree::Input, filetree::TreePtr>(v, &pool(), filetree::build)) {
        view->setModel(model);
        view->setUniformRowHeights(true);
        view->setIndentation(18);
        view->setFrameShape(QFrame::NoFrame);
        view->setProperty("role", "panelView");
        view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        if (columns > 1)
            view->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        model->changed = [this] { emit view->checksChanged(model->tree->selected); };
        model->dropped = [this](QSet<QString> paths, QString group) {
            if (!groupMove || loading)
                return false;
            QString expandedPath;
            for (int id : model->tree->nodes[0].children)
                if (model->tree->nodes[id].group == group)
                    expandedPath = model->tree->nodes[id].path;
            bool wasExpanded = expanded.contains(expandedPath);
            expanded.insert(expandedPath);
            dropSelection = paths;
            auto previous = preferred;
            if (paths.contains(view->currentPath()))
                preferred = view->currentPath();
            else {
                auto ordered = paths.values();
                ordered.sort();
                preferred = ordered.first();
            }
            bool moved = groupMove(paths, group);
            if (!moved) {
                dropSelection.clear();
                preferred = previous;
                if (!wasExpanded)
                    expanded.remove(expandedPath);
            }
            return moved;
        };
        QObject::connect(view, &QTreeView::expanded, view, [this](auto index) {
            if (!updating)
                expanded.insert(index.data(Qt::UserRole + 1).toString());
        });
        QObject::connect(view, &QTreeView::collapsed, view, [this](auto index) {
            if (!updating)
                expanded.remove(index.data(Qt::UserRole + 1).toString());
        });
        task->completed = [this](auto tree) {
            if (!tree)
                return;
            updating = true;
            highlight();
            model->reset(std::move(tree));
            loading = false;
            view->setRootIndex(grouped ? model->node(0) : QModelIndex{});
            view->setEnabled(true);
            view->setExpanded(model->node(0), true);
            if (grouped)
                for (int id : model->tree->nodes[0].children)
                    if (!seenGroups.contains(model->tree->nodes[id].group)) {
                        seenGroups.insert(model->tree->nodes[id].group);
                        expanded.insert(model->tree->nodes[id].path);
                    }
            for (const auto &path : expanded)
                if (model->tree->paths.contains(path))
                    view->setExpanded(model->node(model->tree->paths.value(path)), true);
            int selected = model->tree->paths.value(preferred, -1);
            if (selected < 0) {
                selected = 0;
                while (!model->tree->nodes[selected].file && !model->tree->nodes[selected].children.isEmpty())
                    selected = model->tree->nodes[selected].children.first();
            }
            if (selected >= 0) {
                for (int p = model->tree->nodes[selected].parent; !grouped && p >= 0;
                     p = model->tree->nodes[p].parent)
                    view->setExpanded(model->node(p), true);
                view->setCurrentIndex(model->node(selected));
            }
            if (!dropSelection.isEmpty()) {
                view->selectionModel()->clearSelection();
                for (const auto &path : dropSelection) {
                    auto index = model->node(model->tree->paths.value(path, -1));
                    if (index.isValid())
                        view->selectionModel()->select(index, QItemSelectionModel::Select |
                                                                  QItemSelectionModel::Rows);
                }
                view->scrollTo(view->currentIndex());
                dropSelection.clear();
            } else if (scroll > 0)
                view->verticalScrollBar()->setValue(scroll);
            updating = false;
            emit view->ready();
        };
    }
};
ChangedFilesView::ChangedFilesView(int columns, QWidget *parent)
    : QTreeView(parent), impl(std::make_unique<Impl>(this, columns)) {}
ChangedFilesView::~ChangedFilesView() = default;
void ChangedFilesView::setEntries(QString title, QList<filetree::Entry> entries, bool checkable,
                                  QSet<QString> checked, QString preferred, QList<filetree::Group> groups) {
    if (impl->model->tree) {
        impl->scroll = verticalScrollBar()->value();
        if (preferred.isEmpty())
            preferred = currentPath();
    }
    if (!preferred.isEmpty() && impl->dropSelection.isEmpty())
        impl->preferred = std::move(preferred);
    impl->highlight();
    impl->loading = true;
    impl->grouped = !groups.isEmpty();
    setEnabled(false);
    impl->model->checkable = checkable;
    impl->task->submit({std::move(title), std::move(entries), std::move(checked), std::move(groups)});
}
void ChangedFilesView::clear() {
    if (impl->model->tree) {
        impl->scroll = verticalScrollBar()->value();
        impl->preferred = currentPath();
    }
    impl->task->invalidate();
    impl->highlight();
    impl->loading = false;
    setEnabled(true);
    impl->updating = true;
    impl->model->reset({});
    impl->updating = false;
}
void ChangedFilesView::setHeaderLabel(QString value) {
    impl->model->label = std::move(value);
    emit impl->model->headerDataChanged(Qt::Horizontal, 0, 0);
}
bool ChangedFilesView::loading() const { return impl->loading; }
QModelIndex ChangedFilesView::findPath(const QString &path) const {
    return impl->model->tree ? impl->model->node(impl->model->tree->paths.value(path, -1)) : QModelIndex{};
}
QString ChangedFilesView::currentPath() const { return currentIndex().data(Qt::UserRole).toString(); }
QSet<QString> ChangedFilesView::checkedPaths() const {
    return impl->model->tree ? impl->model->tree->selected : QSet<QString>{};
}
void ChangedFilesView::checkPath(const QString &path, bool checked) {
    if (loading())
        return;
    auto index = findPath(path);
    if (index.isValid())
        model()->setData(index, checked ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
}

void ChangedFilesView::setGroupMoveHandler(GroupMove move) {
    impl->groupMove = std::move(move);
    impl->model->groupDragging = bool(impl->groupMove);
    setDragEnabled(bool(impl->groupMove));
    setAcceptDrops(bool(impl->groupMove));
    viewport()->setAcceptDrops(bool(impl->groupMove));
    setDragDropMode(impl->groupMove ? QAbstractItemView::DragDrop : QAbstractItemView::NoDragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setDropIndicatorShown(false);
    setDragDropOverwriteMode(false);
    setAutoScroll(true);
    setAutoExpandDelay(600);
}

void ChangedFilesView::dragEnterEvent(QDragEnterEvent *event) {
    QTreeView::dragEnterEvent(event);
    if (impl->groupMove && !impl->loading && !impl->model->dragPaths(event->mimeData()).isEmpty()) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        impl->highlight();
        setState(QAbstractItemView::NoState);
        event->ignore();
    }
}
void ChangedFilesView::dragMoveEvent(QDragMoveEvent *event) {
    // Keep Qt's normal edge scrolling; placement is resolved against the whole category section.
    QTreeView::dragMoveEvent(event);
    auto target = impl->groupAt(event->position().toPoint());
    if (impl->model->canDropMimeData(event->mimeData(), Qt::MoveAction, -1, 0, target)) {
        impl->highlight(target);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        impl->highlight();
        event->ignore();
    }
}
void ChangedFilesView::dragLeaveEvent(QDragLeaveEvent *event) {
    impl->highlight();
    QTreeView::dragLeaveEvent(event);
}
void ChangedFilesView::dropEvent(QDropEvent *event) {
    auto target = impl->dropTarget.isValid() ? QModelIndex(impl->dropTarget)
                                             : impl->groupAt(event->position().toPoint());
    if (!viewport()->rect().contains(event->position().toPoint()))
        target = {};
    bool moved = impl->model->dropMimeData(event->mimeData(), Qt::MoveAction, -1, 0, target);
    impl->highlight();
    setState(QAbstractItemView::NoState);
    if (moved) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else
        event->ignore();
}
void ChangedFilesView::paintEvent(QPaintEvent *event) {
    QTreeView::paintEvent(event);
    if (!impl->dropTarget.isValid())
        return;
    auto row = visualRect(impl->dropTarget);
    if (!row.isValid())
        return;
    QRect area(0, row.top(), viewport()->width() - 1, row.height() - 1);
    QPainter painter(viewport());
    QColor fill(theme::accent);
    fill.setAlpha(26);
    painter.fillRect(area, fill);
    painter.setPen(QPen(QColor(theme::accent), 1));
    painter.drawRect(area);
}
