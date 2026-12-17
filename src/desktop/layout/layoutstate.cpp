// SPDX-License-Identifier: GPL-3.0-only
#include "layoutstate.h"
#include <numeric>
namespace layoutstate {
namespace {
QString key(const QString &kind, const QString &id, const QString &scope = {}) {
    auto group = scope.isEmpty()
                     ? QString("global")
                     : QString::fromLatin1(QCryptographicHash::hash(QDir(scope).absolutePath().toUtf8(),
                                                                    QCryptographicHash::Sha256)
                                               .toHex());
    return "layout/v1/" + group + "/" + kind + "/" + id;
}
bool resumed(const QWidget *view, QEvent *event) {
    return event->type()==QEvent::DynamicPropertyChange &&
           static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName()=="layoutStateSuspended" &&
           !view->property("layoutStateSuspended").toBool();
}
class Pending : public QObject {
    QString storageKey;
    QVariant value;
    QTimer timer;
    bool dirty = false;

  protected:
    void flush() {
        if (dirty) {
            QSettings().setValue(storageKey, value);
            dirty = false;
        }
    }
    void save(QVariant next) {
        value = std::move(next);
        dirty = true;
        timer.start();
    }

  public:
    Pending(QObject *owner, QString id) : QObject(owner), storageKey(std::move(id)) {
        timer.setInterval(180);
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { flush(); });
    }
    QVariant stored() const { return dirty ? value : QSettings().value(storageKey); }
    ~Pending() override { flush(); }
};
class TreeState final : public Pending {
    QTreeWidget *view;
    int pathRole;
    QSet<QString> expanded;
    bool applying = false, queued = false, dirty = false;
    void savePaths() {
        if (!dirty)
            return;
        auto paths = expanded.values();
        paths.sort();
        save(paths);
        dirty = false;
    }
    void schedule() {
        if (queued)
            return;
        queued = true;
        QTimer::singleShot(0, this, [this] {
            queued = false;
            savePaths();
            QScopedValueRollback<bool> guard(applying, true);
            QList<QTreeWidgetItem *> pending;
            for (int i = 0; i < view->topLevelItemCount(); ++i)
                pending << view->topLevelItem(i);
            while (!pending.isEmpty()) {
                auto item = pending.takeLast();
                auto path = item->data(0, pathRole);
                if (!path.isValid() || item->data(0, Qt::UserRole).isValid())
                    continue;
                const bool open = expanded.contains(path.toString());
                item->setExpanded(open);
                // Do not load hidden descendants; their remembered flags survive a parent collapse.
                if (open)
                    for (int i = 0; i < item->childCount(); ++i)
                        pending << item->child(i);
            }
        });
    }
    void changed(QTreeWidgetItem *item, bool open) {
        if (applying || !item->data(0, pathRole).isValid())
            return;
        auto path = item->data(0, pathRole).toString();
        if (open)
            expanded.insert(path);
        else
            expanded.remove(path);
        dirty = true;
        schedule();
    }
  public:
    TreeState(QTreeWidget *tree, QString storage, int role)
        : Pending(tree, std::move(storage)), view(tree), pathRole(role) {
        auto value = stored();
        // A new project shows its root, with all subdirectories initially closed.
        if (!value.isValid())
            expanded.insert(QString{});
        else
            for (const auto &path : value.toStringList())
                expanded.insert(path);
        connect(view, &QTreeWidget::itemExpanded, this, [this](auto item) { changed(item, true); });
        connect(view, &QTreeWidget::itemCollapsed, this, [this](auto item) { changed(item, false); });
        connect(view->model(), &QAbstractItemModel::rowsInserted, this, [this] { schedule(); });
        connect(view->model(), &QAbstractItemModel::modelReset, this, [this] { schedule(); });
        connect(view->model(), &QAbstractItemModel::dataChanged, this,
                [this](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
                    if (roles.isEmpty() || roles.contains(pathRole))
                        schedule();
                });
        schedule();
    }
    void renamed(const QString &before, const QString &after) {
        QSet<QString> next;
        for (const auto &path : expanded)
            next.insert(path == before || path.startsWith(before + "/") ? after + path.mid(before.size()) : path);
        expanded = std::move(next);
        dirty = true;
        schedule();
    }
    ~TreeState() override { savePaths(); }
};
class SplitState final : public Pending {
    QSplitter *view;
    Defaults defaults;
    int elasticSection;
    bool ready = false, applying = false, queued = false;
    bool visible() const {
        if (!view->isVisible() || view->count() < 2)
            return false;
        for (int i = 0; i < view->count(); ++i)
            if (view->widget(i)->isHidden())
                return false;
        return true;
    }
    QList<int> saved() const {
        auto map = stored().toMap();
        if (map.value("orientation").toInt() != int(view->orientation()))
            return {};
        auto entries = map.value("sizes").toList();
        QList<int> result;
        if (entries.size() != view->count())
            return {};
        qint64 total = 0;
        for (auto entry : entries) {
            bool ok = false;
            int n = entry.toInt(&ok);
            if (!ok || n < 0 || n > 1000000)
                return {};
            result << n;
            total += n;
        }
        return total > 0 ? result : QList<int>{};
    }
    void apply() {
        if (view->property("layoutStateSuspended").toBool())
            return;
        if (!visible()) {
            ready = false;
            return;
        }
        if (ready && elasticSection < 0)
            return;
        const int total = (view->orientation() == Qt::Horizontal ? view->width() : view->height()) -
                          view->handleWidth() * (view->count() - 1);
        if (total < 20)
            return;
        applying = true;
        auto sizes = saved();
        view->setProperty("layoutCustomized", !sizes.isEmpty());
        if (sizes.isEmpty())
            sizes = defaults(*view);
        if (sizes.size() == view->count()) {
            if (elasticSection < 0) {
                double sum = std::accumulate(sizes.begin(), sizes.end(), 0.0);
                if (sum > 0)
                    for (auto &n : sizes)
                        n = qMax(0, qRound(n * total / sum));
            } else {
                qint64 fixed = 0;
                for (int i = 0; i < sizes.size(); ++i)
                    if (i != elasticSection) fixed += sizes[i];
                auto content = view->widget(elasticSection);
                auto minimum = content->minimumSize().expandedTo(content->minimumSizeHint());
                int floor = qBound(0, view->orientation()==Qt::Horizontal ? minimum.width() : minimum.height(), total);
                int budget = total-floor;
                int used = 0;
                for (int i = 0; i < sizes.size(); ++i) if (i != elasticSection) {
                    if (fixed > budget)
                        sizes[i] = qMax(0, int(qint64(sizes[i])*budget/qMax<qint64>(1,fixed)));
                    used += sizes[i];
                }
                sizes[elasticSection] = qMax(0,total-used);
            }
            if (view->sizes()!=sizes)
                view->setSizes(sizes);
        }
        ready = true;
        applying = false;
    }
    void schedule() {
        if (queued)
            return;
        queued = true;
        QTimer::singleShot(0, this, [this] {
            queued = false;
            apply();
        });
    }
    bool eventFilter(QObject *, QEvent *event) override {
        if (view->property("layoutStateSuspended").toBool())
            return false;
        if (event->type() == QEvent::Hide)
            ready = false;
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::Resize || resumed(view,event))
            schedule();
        return false;
    }

  public:
    SplitState(QSplitter *s, QString id, Defaults initial, int elastic)
        : Pending(s, std::move(id)), view(s), defaults(std::move(initial)), elasticSection(elastic) {
        view->installEventFilter(this);
        for (int i = 0; i < view->count(); ++i)
            view->widget(i)->installEventFilter(this);
        connect(view, &QSplitter::splitterMoved, this, [this] {
            if (applying || view->property("layoutStateSuspended").toBool() || !visible())
                return;
            QVariantList values;
            for (int n : view->sizes())
                values << n;
            save(QVariantMap{{"orientation", int(view->orientation())}, {"sizes", values}});
            view->setProperty("layoutCustomized", true);
            ready = true;
        });
        schedule();
    }
};
class WindowState final : public Pending {
    QMainWindow *view;
    bool eventFilter(QObject *, QEvent *event) override {
        if (view->isVisible() && (event->type()==QEvent::Resize || event->type()==QEvent::Move ||
            event->type()==QEvent::WindowStateChange || event->type()==QEvent::Close))
            save(view->saveGeometry());
        return false;
    }
  public:
    WindowState(QMainWindow *window, QString storage) : Pending(window,std::move(storage)),view(window) {
        auto geometry=stored().toByteArray();
        if(!geometry.isEmpty())view->restoreGeometry(geometry);
        view->installEventFilter(this);
    }
};
class HeaderState final : public Pending {
    QHeaderView *view;
    bool ready = false, dragging = false;
    QByteArray beforeDrag;
    int fillSection;
    void fillDefault() {
        if (!ready || dragging || customized(view) || fillSection < 0 || fillSection >= view->count())
            return;
        int available = view->viewport()->width();
        for (int i = 0; i < view->count(); ++i)
            if (i != fillSection && !view->isSectionHidden(i))
                available -= view->sectionSize(i);
        view->resizeSection(fillSection, qMax(view->minimumSectionSize(), available));
    }
    void restore() {
        if (ready || !view->isVisible() || view->count() == 0)
            return;
        ready = true;
        auto value = stored().toMap();
        QList<QHeaderView::ResizeMode> modes;
        for (int i = 0; i < view->count(); ++i)
            modes << view->sectionResizeMode(i);
        bool stretchLast = view->stretchLastSection();
        if (value.value("count").toInt() == view->count() &&
            view->restoreState(value.value("state").toByteArray()))
            view->setProperty("layoutCustomized", true);
        // Stored state contains Qt resize policies too. Keep current application policies;
        // an older Stretch setting must never reintroduce coupled resizing.
        view->setStretchLastSection(stretchLast);
        for (int i = 0; i < view->count(); ++i)
            view->setSectionResizeMode(i, modes[i]);
        fillDefault();
    }
    bool eventFilter(QObject *, QEvent *e) override {
        if (e->type() == QEvent::Show || e->type() == QEvent::Resize)
            QTimer::singleShot(0, this, [this] {
                restore();
                fillDefault();
            });
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) {
            dragging = true;
            beforeDrag = view->saveState();
        }
        if (e->type() == QEvent::MouseButtonRelease) {
            if (dragging && ready && view->saveState() != beforeDrag) {
                save(QVariantMap{{"count", view->count()}, {"state", view->saveState()}});
                view->setProperty("layoutCustomized", true);
            }
            dragging = false;
        }
        return false;
    }

  public:
    HeaderState(QHeaderView *h, QString id, int fill)
        : Pending(h, std::move(id)), view(h), fillSection(fill) {
        h->installEventFilter(this);
        h->viewport()->installEventFilter(this);
        connect(h, &QHeaderView::sectionResized, this, [this] {
            if (fillSection >= 0 && !dragging && !customized(view))
                QTimer::singleShot(0, this, [this] { fillDefault(); });
        });
        QTimer::singleShot(0, this, [this] { restore(); });
    }
};
class DockState final : public Pending {
    QDockWidget *view;
    bool ready = false;
    bool eventFilter(QObject *, QEvent *e) override {
        if (view->property("layoutStateSuspended").toBool())
            return false;
        if ((e->type() == QEvent::Show || resumed(view,e)) && !ready)
            QTimer::singleShot(0, this, [this] {
                if (!view->isVisible() || view->property("layoutStateSuspended").toBool())
                    return;
                auto value = stored().toInt();
                if (auto window = qobject_cast<QMainWindow *>(view->parentWidget());
                    window && value >= 100 && value <= 10000)
                    window->resizeDocks({view}, {value}, Qt::Vertical);
                ready = true;
            });
        if (e->type() == QEvent::Resize && ready && view->isVisible() && view->height() >= 100)
            save(view->height());
        return false;
    }

  public:
    DockState(QDockWidget *d, QString id) : Pending(d, std::move(id)), view(d) {
        d->installEventFilter(this);
    }
};
} // namespace
void splitter(QSplitter *view, const QString &id, Defaults defaults, const QString &scope, int elasticSection) {
    Q_ASSERT(!id.isEmpty());
    Q_ASSERT(!view->property("layoutStateBound").toBool());
    view->setProperty("layoutStateBound", true);
    view->setObjectName("layout/" + id);
    Q_ASSERT(elasticSection >= -1 && elasticSection < view->count());
    new SplitState(view, key("splitter", id, scope), std::move(defaults), elasticSection);
}
void header(QHeaderView *view, const QString &id, const QString &scope, int initialFillSection) {
    Q_ASSERT(!id.isEmpty());
    Q_ASSERT(!view->property("layoutStateBound").toBool());
    view->setProperty("layoutStateBound", true);
    new HeaderState(view, key("header", id, scope), initialFillSection);
}
QObject *tree(QTreeWidget *view, const QString &id, const QString &scope, int pathRole) {
    Q_ASSERT(!id.isEmpty() && !scope.isEmpty());
    return new TreeState(view, key("tree", id, scope), pathRole);
}
void window(QMainWindow *view, const QString &id) { new WindowState(view,key("window",id)); }
void setSuspended(QWidget *view, bool value) { view->setProperty("layoutStateSuspended", value); }
bool customized(const QObject *view) { return view->property("layoutCustomized").toBool(); }
void dock(QDockWidget *view, const QString &id) { new DockState(view, key("dock", id)); }
} // namespace layoutstate

void layoutstate::renamedTreePaths(QObject *binding, const QString &before, const QString &after) {
    if (auto state = dynamic_cast<TreeState *>(binding)) state->renamed(before, after);
}
