// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "localchangespanel.h"
#include "common/activityicons.h"
#include "changedfilesview.h"
#include "changelists.h"
#include "changevisibility.h"
#include <QtConcurrent>
struct LocalChangesPanel::Impl {
    LocalChangesPanel *view;
    QString root;
    std::shared_ptr<changelists::Store> store;
    ChangedFilesView *files;
    QLabel *status;
    QToolButton *refreshButton;
    commitmodel::State state;
    bool reading = false, again = false;
    void report(QString error) {
        if (!error.isEmpty())
            dialogui::notice(view, "Changelist", error);
    }
    void populate() {
        if (!state.error.isEmpty()) {
            status->setText(state.error);
            return;
        }
        QList<filetree::Group> groups;
        for (const auto &list : store->lists())
            groups << filetree::Group{list.id,
                                      list.name + (list.id == store->defaultId() ? " · default" : "")};
        QList<filetree::Entry> entries;
        for (const auto &file : state.files) {
            char kind = file.work == ' ' ? file.index : file.work;
            auto folder = QFileInfo(file.path).path();
            entries << filetree::Entry{file.path, kind, folder == "." ? QString{} : folder,
                                       store->owner(file.path)};
        }
        files->setEntries(QFileInfo(root).fileName(), std::move(entries), false, {}, files->currentPath(),
                          groups);
        status->setText(store->error().isEmpty()
                            ? QString("%1 files · %2 changelists").arg(state.files.size()).arg(groups.size())
                            : store->error());
    }
    void refresh() {
        if (reading) {
            again = true;
            return;
        }
        reading = true;
        again = false;
        refreshButton->setEnabled(false);
        auto watcher = new QFutureWatcher<commitmodel::State>(view);
        QObject::connect(watcher, &QFutureWatcherBase::finished, view, [this, watcher] {
            if (again) {
                watcher->deleteLater();
                reading = false;
                refresh();
                return;
            }
            state = watcher->result();
            watcher->deleteLater();
            if (state.error.isEmpty() && state.repositoryRoot != root) {
                QObject::disconnect(store.get(), nullptr, view, nullptr);
                root = state.repositoryRoot;
                store = changelists::Store::acquire(root);
                QObject::connect(store.get(), &changelists::Store::changed, view, [this] {
                    if (!reading)
                        populate();
                });
            }
            refreshButton->setEnabled(true);
            if (state.error.isEmpty()) {
                QSet<QString> paths;
                for (const auto &file : state.files)
                    paths << file.path;
                auto error = store->observe(paths);
                if (!error.isEmpty()) {
                    reading = false;
                    status->setText(error);
                    return;
                }
            }
            reading = false;
            populate();
            if (again)
                refresh();
        });
        watcher->setFuture(QtConcurrent::run(gitui::readVisibleChanges, root));
    }
    void create() {
        bool ok = false;
        auto name = dialogui::getText(view, "New Changelist", "Name", QLineEdit::Normal, {}, &ok);
        if (ok)
            report(store->create(name));
    }
    void context(QPoint point) {
        auto index = files->indexAt(point);
        if (!index.isValid())
            return;
        if (!files->selectionModel()->isSelected(index))
            files->setCurrentIndex(index);
        QSet<QString> paths;
        for (const auto &selected : files->selectionModel()->selectedRows()) {
            auto path = selected.data(Qt::UserRole).toString();
            if (!path.isEmpty())
                paths << path;
        }
        QString id = index.data(Qt::UserRole + 2).toString();
        if (!store->contains(id))
            return;
        QMenu menu;
        menu.setObjectName("changelistContextMenu");
        if (!paths.isEmpty()) {
            auto move = menu.addMenu("Move to Changelist");
            for (const auto &list : store->lists()) {
                auto action = move->addAction(list.name);
                action->setToolTip("将选中文件移到分类“" + list.name + "”；不修改文件或暂存区");
                bool movable = false;
                for (const auto &path : paths)
                    movable |= store->owner(path) != list.id;
                action->setEnabled(movable);
                QObject::connect(action, &QAction::triggered, view,
                                 [this, paths, list] { report(store->move(paths, list.id)); });
            }
            move->addSeparator();
            move->addAction("New Changelist…", view, [this, paths] {
                bool ok = false;
                auto name = dialogui::getText(view, "New Changelist", "Name", QLineEdit::Normal, {}, &ok);
                if (!ok)
                    return;
                QString created;
                auto error = store->create(name, &created);
                if (error.isEmpty())
                    error = store->move(paths, created);
                report(error);
            });
            menu.addSeparator();
        }
        menu.addAction("New Changelist…", view, [this] { create(); });
        auto makeDefault =
            menu.addAction("Set as Default", view, [this, id] { report(store->setDefault(id)); });
        makeDefault->setEnabled(id != store->defaultId());
        menu.addAction("Rename…", view, [this, id] {
            QString previous;
            for (auto list : store->lists())
                if (list.id == id)
                    previous = list.name;
            bool ok = false;
            auto name =
                dialogui::getText(view, "Rename Changelist", "Name", QLineEdit::Normal, previous, &ok);
            if (ok)
                report(store->rename(id, name));
        });
        auto remove = menu.addAction("Delete Changelist…", view, [this, id] {
            QString name;
            for (const auto &list : store->lists())
                if (list.id == id)
                    name = list.name;
            dialogui::Prompt prompt(view, "Delete Changelist", "确认删除分类“" + name + "”吗？",
                                        "文件将移入默认分类，磁盘上的内容不会改变。");
            if (prompt.confirmed())
                report(store->remove(id));
        });
        remove->setEnabled(store->lists().size() > 1);
        menu.exec(files->viewport()->mapToGlobal(point));
    }
    Impl(LocalChangesPanel *v, QString directory)
        : view(v), root(std::move(directory)), store(changelists::Store::acquire(root)) {
        view->setObjectName("localChangesPanel");
        auto layout = new QVBoxLayout(view);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(6);
        auto tools = new QHBoxLayout;
        tools->setSpacing(6);
        refreshButton = new QToolButton;
        refreshButton->setIcon(activityIcon(Activity::Refresh));
        refreshButton->setToolTip("Refresh Local Changes");
        refreshButton->setAutoRaise(true);
        tools->addWidget(refreshButton);
        auto add = new QToolButton;
        add->setText("+");
        add->setToolTip("New Changelist");
        add->setAccessibleName("New Changelist");
        add->setAutoRaise(true);
        tools->addWidget(add);
        tools->addStretch();
        auto commit = new QPushButton("commit…");
        commit->setObjectName("localChangesCommit");
        tools->addWidget(commit);
        layout->addLayout(tools);
        files = new ChangedFilesView(2);
        files->setObjectName("localChangesFiles");
        files->setGroupMoveHandler([this](QSet<QString> paths, QString group) {
            auto error = store->move(paths, group);
            report(error);
            return error.isEmpty();
        });
        files->setHeaderLabel("Local Changes");
        files->setSelectionMode(QAbstractItemView::ExtendedSelection);
        files->setContextMenuPolicy(Qt::CustomContextMenu);
        files->header()->hide();
        files->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        files->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        layout->addWidget(files, 1);
        status = new QLabel;
        status->setProperty("role", "muted");
        status->setWordWrap(true);
        layout->addWidget(status);
        QObject::connect(refreshButton, &QToolButton::clicked, view, [this] { refresh(); });
        QObject::connect(add, &QToolButton::clicked, view, [this] { create(); });
        QObject::connect(commit, &QPushButton::clicked, view, [this] {
            if (view->commitRequested)
                view->commitRequested();
        });
        QObject::connect(files, &QWidget::customContextMenuRequested, view,
                         [this](auto point) { context(point); });
        QObject::connect(files, &QTreeView::doubleClicked, view, [this](auto index) {
            auto path = index.data(Qt::UserRole).toString();
            if (!path.isEmpty() && view->openFile)
                view->openFile(QDir(root).filePath(path));
        });
        QObject::connect(store.get(), &changelists::Store::changed, view, [this] {
            if (!reading)
                populate();
        });
        refresh();
    }
};
LocalChangesPanel::LocalChangesPanel(QString root, QWidget *parent)
    : QWidget(parent), impl(std::make_unique<Impl>(this, std::move(root))) {}
LocalChangesPanel::~LocalChangesPanel() = default;
void LocalChangesPanel::refresh() { impl->refresh(); }
