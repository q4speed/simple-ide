#include "gitgraphdelegate.h"
#include "gitlogactions.h"
// SPDX-License-Identifier: GPL-3.0-only
#include "common/activityicons.h"
#include "common/appearance.h"
#include "changedfilesview.h"
#include "gitlogpanel.h"
#include "latesttask.h"
#include "layout/layoutstate.h"
#include "logmodel.h"
#include "common/theme.h"
#include "common/treeappearance.h"
namespace {
QThreadPool &pool() {
    static QThreadPool p;
    static const bool setup = [] {
        p.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(setup);
    return p;
}
struct GraphQuery {
    QList<gitlog::Commit> commits;
    QSet<QString> visible;
};
struct HistoryQuery {
    gitlog::Query page;
    int count = 200;
};
struct DetailQuery {
    QString root, oid;
};
} // namespace
struct GitLogPanel::Impl {
    GitLogPanel *view;
    QString root, path, ref;
    bool busy = false, loadingMore = false, pageFailed = false;
    bool updating = false;
    gitlog::Detail selected;
    QTreeWidget *branches, *commits;
    ChangedFilesView *files;
    QLineEdit *filter;
    QLabel *status, *details, *scope;
    QToolButton *more, *clearScope;
    LatestTask<HistoryQuery, gitlog::Log> *logTask;
    LatestTask<DetailQuery, gitlog::Detail> *detailTask;
    LatestTask<GraphQuery, gitgraph::Graph> *graphTask;
    GitGraphDelegate *graphDelegate;
    gitlog::Log loaded;
    explicit Impl(GitLogPanel *widget, QString directory) : view(widget), root(std::move(directory)) {
        view->setObjectName("gitLogPanel");
        auto layout = new QVBoxLayout(view);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(10);
        auto toolbar = new QHBoxLayout;
        filter = new QLineEdit;
        filter->setObjectName("gitLogFilter");
        filter->setPlaceholderText("Text, hash or author");
        filter->setClearButtonEnabled(true);
        filter->setMaximumWidth(360);
        toolbar->addWidget(filter, 1);
        toolbar->addStretch();
        scope = new QLabel;
        scope->setProperty("role", "muted");
        scope->setMaximumWidth(300);
        scope->setTextFormat(Qt::PlainText);
        toolbar->addWidget(scope);
        clearScope = new QToolButton;
        clearScope->setObjectName("gitLogClearScope");
        clearScope->setAutoRaise(true);
        clearScope->setText("×");
        clearScope->setToolTip("清除路径筛选，查看整个项目的提交历史");
        clearScope->setAccessibleName(clearScope->toolTip());
        toolbar->addWidget(clearScope);
        QObject::connect(clearScope, &QToolButton::clicked, view, [this] { view->setPath({}); });
        auto refresh = new QToolButton;
        refresh->setObjectName("gitLogRefresh");
        refresh->setAutoRaise(true);
        refresh->setIcon(activityIcon(Activity::Refresh));
        refresh->setToolTip("Refresh Git log");
        toolbar->addWidget(refresh);
        more = new QToolButton;
        more->setText("Load more");
        more->setObjectName("gitLogLoadMore");
        more->setToolTip("加载下一批更早的提交；接近列表底部时也会自动加载");
        toolbar->addWidget(more);
        layout->addLayout(toolbar);
        auto columns = new QSplitter;
        columns->setProperty("role", "panelSplit");
        columns->setHandleWidth(6);
        layout->addWidget(columns, 1);
        branches = new QTreeWidget;
        branches->setObjectName("gitLogBranches");
        branches->setHeaderHidden(true);
        branches->setUniformRowHeights(true);
        branches->setMinimumWidth(110);
        commits = new QTreeWidget;
        commits->setObjectName("gitCommits");
        commits->setRootIsDecorated(false);
        graphDelegate = new GitGraphDelegate(commits);
        commits->setItemDelegateForColumn(0, graphDelegate);
        commits->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(commits, &QTreeWidget::customContextMenuRequested, view, [this](QPoint point) {
            auto item = commits->itemAt(point);
            if (!item || updating || !commits->isEnabled())
                return;
            commits->setCurrentItem(item);
            const auto oid = item->data(0, Qt::UserRole).toString();
            for (const auto &commit : loaded.commits)
                if (commit.oid == oid) {
                    std::unique_ptr<QMenu> menu(gitlogui::contextMenu(
                        view, root, commit, loaded.head, loaded.reverting,
                        [this](QString operation) {
                            return !view->beforeChange || view->beforeChange(operation);
                        },
                        [this] {
                            load();
                            if (view->repositoryChanged)
                                view->repositoryChanged();
                        }));
                    menu->exec(commits->viewport()->mapToGlobal(point));
                    break;
                }
        });
        commits->setUniformRowHeights(true);
        commits->setHeaderLabels({"Commit", "Author", "Date", "Hash"});
        commits->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        commits->header()->setStretchLastSection(false);
        commits->header()->setSectionResizeMode(QHeaderView::Interactive);
        commits->header()->setMinimumSectionSize(70);
        commits->setColumnWidth(1, 150);
        commits->setColumnWidth(2, 150);
        commits->hideColumn(3);
        files = new ChangedFilesView;
        files->setObjectName("gitLogFiles");
        files->setHeaderLabel("Changed files");
        files->setUniformRowHeights(true);
        for (QTreeView *view : QList<QTreeView *>{branches, commits, files}) {
            view->setProperty("role", "panelView");
            view->setFrameShape(QFrame::NoFrame);
        }
        commits->setProperty("role", "panelMain");
        columns->addWidget(branches);
        columns->addWidget(commits);
        columns->addWidget(files);
        layoutstate::splitter(
            columns, "git.log.columns",
            [](const QSplitter &s) {
                int left = qBound(170, s.width() / 7, 230), right = qBound(280, s.width() / 4, 560);
                return QList<int>{left, qMax(280, s.width() - left - right), right};
            },
            root, 1);
        layoutstate::header(commits->header(), "git.log.commits", root, 0);
        columns->setStretchFactor(1, 1);
        details = new QLabel;
        details->setProperty("role", "muted");
        details->setTextFormat(Qt::PlainText);
        details->setWordWrap(false);
        details->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        details->setTextInteractionFlags(Qt::TextSelectableByMouse);
        details->setObjectName("gitLogDetails");
        status = new QLabel;
        status->setProperty("role", "muted");
        auto footer = new QHBoxLayout;
        footer->setSpacing(18);
        footer->addWidget(status);
        footer->addWidget(details, 1);
        layout->addLayout(footer);
        logTask = new LatestTask<HistoryQuery, gitlog::Log>(view, &pool(), [](auto request, auto token) {
            auto query = request.page;
            auto result = gitlog::read(query, token);
            while (result.error.isEmpty() && result.more && result.commits.size() < request.count &&
                   !token->load()) {
                query.tips = result.tips;
                query.offset = request.page.offset + result.commits.size();
                query.limit = qMin(200, request.count - int(result.commits.size()));
                auto next = gitlog::read(query, token);
                if (!next.error.isEmpty()) {
                    result.error = next.error;
                    break;
                }
                result.more = next.more;
                result.commits.append(next.commits);
            }
            return result;
        });
        detailTask = new LatestTask<DetailQuery, gitlog::Detail>(
            view, &pool(), [](auto q, auto token) { return gitlog::detail(q.root, q.oid, token); });
        graphTask = new LatestTask<GraphQuery, gitgraph::Graph>(view, &pool(), [](auto query, auto token) {
            return gitgraph::build(query.commits, query.visible, token);
        });
        graphTask->completed = [this](auto graph) {
            graphDelegate->graph = std::move(graph);
            commits->setProperty("graphLanes", graphDelegate->graph.lanes);
            commits->viewport()->update();
        };
        logTask->completed = [this](auto result) { showLog(std::move(result)); };
        detailTask->completed = [this](auto result) { showDetail(std::move(result)); };
        QObject::connect(refresh, &QToolButton::clicked, view, [this] { load(); });
        QObject::connect(more, &QToolButton::clicked, view, [this] { loadMore(); });
        QObject::connect(commits->verticalScrollBar(), &QScrollBar::valueChanged, view,
                         [this] { maybeLoadMore(); });
        QObject::connect(commits->verticalScrollBar(), &QScrollBar::actionTriggered, view,
                         [this](int action) {
                             if (action == QAbstractSlider::SliderSingleStepAdd ||
                                 action == QAbstractSlider::SliderPageStepAdd ||
                                 action == QAbstractSlider::SliderToMaximum)
                                 QTimer::singleShot(0, view, [this] { maybeLoadMore(); });
                         });
        QObject::connect(filter, &QLineEdit::textChanged, view, [this] { applyFilter(); });
        QObject::connect(branches, &QTreeWidget::currentItemChanged, view, [this](auto item) {
            if (updating || !item || !item->data(0, Qt::UserRole).isValid())
                return;
            ref = item->data(0, Qt::UserRole).toString();
            loaded = {};
            load();
            QSignalBlocker guard(commits->verticalScrollBar());
            commits->verticalScrollBar()->setValue(0);
        });
        QObject::connect(commits, &QTreeWidget::currentItemChanged, view, [this](auto item) {
            if (updating || !item)
                return;
            selected = {};
            files->clear();
            details->clear();
            detailTask->submit({root, item->data(0, Qt::UserRole).toString()});
        });
        auto workspaceFile = [this](const QString &relative) {
            auto absolute = QDir(root).absoluteFilePath(relative);
            if (!QFileInfo(absolute).isFile()) {
                status->setText("当前工作区中不存在此文件：" + relative);
                return;
            }
            if (view->openFile)
                view->openFile(absolute);
        };
        auto filePath = [this](const QModelIndex &item) {
            auto relative = item.data(Qt::UserRole).toString();
            if (files->loading() || selected.oid.isEmpty() || QDir::isAbsolutePath(relative) ||
                relative.split('/').contains(".."))
                return QString{};
            return relative;
        };
        QObject::connect(files, &QTreeView::doubleClicked, view, [this, filePath, workspaceFile](const QModelIndex &item) {
            auto path = filePath(item);
            if (path.isEmpty())
                return;
            if (view->openRevisionDiff)
                view->openRevisionDiff(path, selected.parent, selected.oid);
            else
                workspaceFile(path);
        });
        files->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(files, &QWidget::customContextMenuRequested, view, [this, filePath, workspaceFile](QPoint point) {
            auto path = filePath(files->indexAt(point));
            if (path.isEmpty())
                return;
            QMenu menu(files);
            if (view->openRevisionDiff)
                menu.addAction("Show Diff", view, [this, path, parent = selected.parent, oid = selected.oid] {
                    view->openRevisionDiff(path, parent, oid);
                });
            if (view->openFile) {
                auto open = menu.addAction("打开工作区文件", view, [workspaceFile, path] { workspaceFile(path); });
                open->setEnabled(QFileInfo(QDir(root).filePath(path)).isFile());
            }
            menu.exec(files->viewport()->mapToGlobal(point));
        });
    }
    void load() {
        status->setText("Loading Git log…");
        busy = true;
        loadingMore = false;
        pageFailed = false;
        graphTask->invalidate();
        more->setEnabled(false);
        detailTask->invalidate();
        selected = {};
        files->clear();
        details->clear();
        commits->setEnabled(false);
        logTask->submit({{root, ref, path, 200}, qMax(200, int(loaded.commits.size()))});
    }
    void maybeLoadMore() {
        auto bar = commits->verticalScrollBar();
        if (!updating && !busy && !pageFailed && view->isVisible() && filter->text().trimmed().isEmpty() &&
            bar->value() >= bar->maximum() - qMax(1, bar->pageStep() / 2))
            loadMore();
    }
    void loadMore() {
        if (busy || !loaded.more)
            return;
        busy = true;
        loadingMore = true;
        pageFailed = false;
        more->setEnabled(false);
        more->setText("Loading…");
        status->setText(QString("%1 commits · 正在加载更早记录…").arg(loaded.commits.size()));
        logTask->submit({{root, ref, path, 200, int(loaded.commits.size()), loaded.tips}, 200});
    }
    void showLog(gitlog::Log result) {
        updating = true;
        const bool append = loadingMore;
        busy = false;
        loadingMore = false;
        more->setText("Load more");
        commits->setEnabled(true);
        if (!result.error.isEmpty()) {
            pageFailed = true;
            if (!append && loaded.commits.isEmpty()) {
                commits->clear();
                graphDelegate->graph = {};
                commits->viewport()->update();
            }
            status->setText(result.error + " · 点击 Load more 或 Refresh 重试");
            more->setEnabled(loaded.more);
            updating = false;
            return;
        }
        if (append) {
            loaded.commits.append(result.commits);
            loaded.more = result.more;
        } else
            loaded = result;
        graphDelegate->head = loaded.head;
        const int scroll = commits->verticalScrollBar()->value();
        updating = true;
        QString previous =
            commits->currentItem() ? commits->currentItem()->data(0, Qt::UserRole).toString() : QString{};
        if (!append) {
            branches->clear();
            commits->clear();
            auto all = new QTreeWidgetItem(branches, {"All branches"});
            all->setData(0, Qt::UserRole, QString{});
            auto head = new QTreeWidgetItem(branches, {"HEAD"});
            head->setData(0, Qt::UserRole, "HEAD");
            QHash<QString, QTreeWidgetItem *> groups;
            QTreeWidgetItem *branchItem = ref.isEmpty() ? all : ref == "HEAD" ? head : nullptr;
            for (const auto &entry : result.refs) {
                if (!groups.contains(entry.group)) {
                    auto group = new QTreeWidgetItem(branches, {entry.group});
                    group->setFlags(group->flags() & ~Qt::ItemIsSelectable);
                    groups[entry.group] = group;
                    group->setExpanded(true);
                }
                auto item = new QTreeWidgetItem(groups[entry.group], {entry.name});
                item->setData(0, Qt::UserRole, entry.value);
                item->setToolTip(0, entry.value);
                if (entry.value == ref)
                    branchItem = item;
            }
            branches->setCurrentItem(branchItem);
        }
        QTreeWidgetItem *chosen = append ? commits->currentItem() : nullptr;
        for (const auto &commit : result.commits) {
            auto date = QDateTime::fromString(commit.date, Qt::ISODate).toLocalTime().toString("MM-dd HH:mm");
            auto title = (commit.publication == gitlog::Publication::LocalOnly ? QString("↑ ")
                          : commit.publication == gitlog::Publication::Unknown ? QString("? ")
                                                                               : QString{}) +
                         commit.subject.left(300) +
                         (commit.refs.isEmpty() ? QString{} : "   [" + commit.refs.left(200) + "]");
            auto item = new QTreeWidgetItem(commits, {title, commit.author, date, commit.oid.left(8)});
            item->setData(0, Qt::UserRole, commit.oid);
            item->setData(0, Qt::UserRole + 2, int(commit.publication));
            item->setToolTip(0, commit.subject.left(4096) + "\n" + commit.refs.left(4096) + "\n" +
                                    commit.oid + "\n" +
                                    (commit.publication == gitlog::Publication::LocalOnly
                                         ? "未 Push（基于本地远程跟踪信息）"
                                     : commit.publication == gitlog::Publication::RemoteKnown
                                         ? "已在已知远程分支中（基于本地跟踪信息）"
                                         : "Push 状态暂不确定"));
            if (commit.oid == previous)
                chosen = item;
        }
        if (!layoutstate::customized(commits->header())) {
            QFontMetrics metrics(commits->font());
            int author = metrics.horizontalAdvance("Author") + 24;
            for (const auto &entry : loaded.commits)
                author = qMax(author, metrics.horizontalAdvance(entry.author) + 24);
            commits->setColumnWidth(1, qBound(110, author, 280));
            commits->setColumnWidth(2, metrics.horizontalAdvance("12-09 16:27") + 24);
        }
        more->setEnabled(loaded.more);
        more->setText(loaded.more ? "Load more" : "End of history");
        more->setToolTip(loaded.more ? "加载下一批更早的提交；接近列表底部时也会自动加载"
                                     : "已到最早提交，没有更多记录");
        status->setText(result.error.isEmpty() ? QString("%1 commits · %2 · ↑ 未 Push · ◎ HEAD")
                                                     .arg(loaded.commits.size())
                                                     .arg(ref.isEmpty() ? "All branches" : ref)
                                               : result.error);
        status->setToolTip("◎ HEAD · ↑ 未 Push；Push 状态基于本地远程跟踪信息，Fetch 后更新。" +
                           result.publicationError);
        applyFilter();
        if (!chosen || chosen->isHidden())
            for (int i = 0; i < commits->topLevelItemCount(); ++i)
                if (!commits->topLevelItem(i)->isHidden()) {
                    chosen = commits->topLevelItem(i);
                    break;
                }
        if (chosen)
            commits->setCurrentItem(chosen);
        {
            QScopedValueRollback<bool> updatingGuard(updating, true);
            QSignalBlocker guard(commits->verticalScrollBar());
            commits->doItemsLayout();
            commits->verticalScrollBar()->setValue(scroll);
        }
        updating = false;
        if (chosen && (!append || chosen->data(0, Qt::UserRole).toString() != previous))
            detailTask->submit({root, chosen->data(0, Qt::UserRole).toString()});
        QTimer::singleShot(0, view, [this] { maybeLoadMore(); });
    }
    void applyFilter() {
        auto needle = filter->text().trimmed();
        for (int i = 0; i < commits->topLevelItemCount(); ++i) {
            auto item = commits->topLevelItem(i);
            bool matches = needle.isEmpty();
            for (int c = 0; c < 4; ++c)
                matches |= item->text(c).contains(needle, Qt::CaseInsensitive);
            matches |= item->data(0, Qt::UserRole).toString().contains(needle, Qt::CaseInsensitive);
            item->setHidden(!matches);
        }
        auto current = commits->currentItem();
        if (!current || current->isHidden()) {
            QTreeWidgetItem *visible = nullptr;
            for (int i = 0; i < commits->topLevelItemCount(); ++i)
                if (!commits->topLevelItem(i)->isHidden()) {
                    visible = commits->topLevelItem(i);
                    break;
                }
            commits->setCurrentItem(visible);
            if (!visible) {
                detailTask->invalidate();
                selected = {};
                files->clear();
                details->clear();
            }
        }
        filter->setToolTip("筛选已加载提交的说明、作者和 hash");
        QSet<QString> visible;
        for (int i = 0; i < commits->topLevelItemCount(); ++i)
            if (!commits->topLevelItem(i)->isHidden())
                visible.insert(commits->topLevelItem(i)->data(0, Qt::UserRole).toString());
        graphDelegate->graph.rows.clear();
        graphTask->submit({loaded.commits, visible});
    }
    void showDetail(gitlog::Detail value) {
        selected = std::move(value);
        updating = true;
        files->clear();
        QList<filetree::Entry> entries;
        entries.reserve(selected.files.size());
        for (const auto &file : selected.files) {
            if (!path.isEmpty() && file.path != path && !file.path.startsWith(path + "/"))
                continue;
            entries << filetree::Entry{file.path, file.status, {}};
        }
        files->setEntries(QFileInfo(root).fileName(), std::move(entries));
        updating = false;
        QString summary = selected.oid.left(12);
        QString tooltip = selected.oid;
        if (!selected.body.isEmpty()) {
            summary += " · " + selected.body.left(600).simplified();
            if (selected.body.size() > 600)
                summary += "…";
            tooltip += "\n\n" + selected.body.left(16384);
        }
        details->setText(summary);
        details->setToolTip(tooltip);
        if (!selected.error.isEmpty())
            status->setText(selected.error);
    }
};
GitLogPanel::GitLogPanel(QString root, QString path, QWidget *parent)
    : QWidget(parent), impl(std::make_unique<Impl>(this, std::move(root))) {
    setPath(path);
}
GitLogPanel::~GitLogPanel() = default;
const QString &GitLogPanel::scopePath() const { return impl->path; }
void GitLogPanel::setPath(const QString &path) {
    const bool changed = impl->path != path;
    if (changed) {
        impl->loaded = {};
        QSignalBlocker guard(impl->filter);
        impl->filter->clear();
        impl->ref.clear();
    }
    impl->path = path;
    impl->clearScope->setVisible(!path.isEmpty());
    impl->scope->setText(path.isEmpty() ? "Project" : path);
    impl->scope->setToolTip(path.isEmpty() ? impl->root : path);
    impl->load();
    if (changed) {
        QSignalBlocker guard(impl->commits->verticalScrollBar());
        impl->commits->verticalScrollBar()->setValue(0);
    }
}

void GitLogPanel::refresh() { impl->load(); }
