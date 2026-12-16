// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "activityicons.h"
#include "appearance.h"
#include "asynctasks.h"
#include "backgroundwait.h"
#include "console.h"
#include "codenavigation.h"
#include "runcontroller.h"
#include "documentservice.h"
#include "draft.h"
#include "editor.h"
#include "editorcommands.h"
#include "editortabs.h"
#include "gitactions.h"
#include "gitui.h"
#include "languageregistry.h"
#include "pluginregistry.h"
#include "projecthost.h"
#include "projectmenu.h"
#include "searchpanel.h"
#include "shortcuts.h"
#include "systemmessages.h"
#include "treeappearance.h"
#include "workspace.h"
#include <QtConcurrent>

inline QString readText(const QByteArray &data) { return QString::fromUtf8(data).replace("\r\n", "\n"); }
inline QColor statusColor(char c) { return theme::gitFileColor(c); }

struct Document {
    QString path;
    QByteArray disk;
    bool existed = true, deleted = false, bom = false, crlf = false, compareGit = false,
         encodingSupported = true;
    quint64 revision = 0;
};

class ProjectWindow : public QMainWindow {
  public:
    explicit ProjectWindow(const QString &root, QWidget *parent = nullptr);
    bool confirmProjectClose();
    bool prepareApplicationExit();
    bool closeStillValid() const;
    bool hasRunningTasks() const;
    void stopProject();
    ~ProjectWindow() override;
    void setSessionActive(bool active, const QStringList &opened);
    void open(const QString &path);
    void renameProjectPath(const QString &path);
    void reloadDocument(Editor *, bool baselineChanged);
    QMenu *createProjectMenu(const QString &path);
    void showProjectContext(const QString &path, const QPoint &position);
    std::function<void(QString)> openProjectRequested;
    std::function<void()> closeProjectRequested;
    QTreeWidget *tree;
    QTabWidget *tabs;
    QToolButton *branchButton;
    GitBranchMenu *branchMenu;
    QToolButton *projectTitle;
    ProjectMenu *projectMenu;
    qint64 preferencesRevision = 0;

  protected:
    void closeEvent(QCloseEvent *) override;

  private:
    QAction *command(const QString &id) const;
    bool saveGitDrafts(const QString &operation, const QString &path = QString());
    Editor *active() const;
    void message(QString s, systemmessages::State state = systemmessages::State::Info);
    void updateMode();
    bool save(Editor *e);
    bool confirm(Editor *e, bool defer = false);
    QHash<Editor *, quint64> discarded;
    void finishClose();
    bool canClose();
    bool canRun();

    QTreeWidgetItem *treeNode(const QString &path) const;
    bool nodeDirectory(const QString &path) const;
    QString nodeFolder(const QString &path) const;
    QString gitTarget() const;
    void updateGitActions();
    void switchProject(const QString &path);
    void openRoot(const QString &requested);
    void scan(bool urgent = false);
    void baseline(Editor *e);
    void populateIgnored(QTreeWidgetItem *item);
    void populateTracked(QTreeWidgetItem *item);
    void drawTree();
    void refreshTreeColors();
    void renameOpenDocuments(const QString &, const QString &);
    void renameTreeItems(const QString &, const QString &);
    void history(bool file, const QString &explicitPath = QString());
    void rebuildExtensions(bool force = false);
    void applyExtensions(bool force = false);
    AsyncTasks *extensionTasks;
    quint64 languageVersion = 0, pluginVersion = 0;
    QString lastExtensionError;
    QFileSystemWatcher watcher;
    QTimer wake, poll;
    bool scanning = false, rescanRequested = false;
    quint64 treeGeneration = 0, pathRevision = 0;
    std::shared_ptr<std::atomic_bool> scanCancellation = std::make_shared<std::atomic_bool>(false);
    Snapshot snapshot;
    QHash<QString, QByteArray> pendingSavedColors;
    std::shared_ptr<Workspace> ws;
    QHash<Editor *, Document> docs;
    QLabel *mode;
    QAction *searchAction = nullptr;
    SearchPanel *searchPanel;
    Console *console;
    RunController* runController=nullptr;
    CodeNavigation *codeNavigation=nullptr;
    void openNavigationTarget(navigation::Location);
    QMenu *extensions;
    QWidget *markdownActions;
    QButtonGroup *markdownModeGroup;
    QList<QAction *> reviewActions, repoActions;
    std::optional<QString> contextPath;
    bool treeTargetPreferred = false;
    QHash<QString, QTreeWidgetItem *> treeNodes;
    QObject *treeState = nullptr;
    QHash<Editor *, quint64> baselineRequests, reloadRequests;
    QString lastFind;
};
