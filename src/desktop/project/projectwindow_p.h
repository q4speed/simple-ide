// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/activityicons.h"
#include "common/appearance.h"
#include "asynctasks.h"
#include "common/backgroundwait.h"
#include "console/console.h"
#include "navigation/codenavigation.h"
#include "run/runcontroller.h"
#include "documentservice.h"
#include "draft.h"
#include "editor/editor.h"
#include "editor/editorcommands.h"
#include "editor/editortabs.h"
#include "git/gitactions.h"
#include "git/gitui.h"
#include "languageregistry.h"
#include "pluginregistry.h"
#include "projecthost.h"
#include "projectmenu.h"
#include "searchpanel.h"
#include "common/shortcuts.h"
#include "common/systemmessages.h"
#include "common/treeappearance.h"
#include "workspace.h"
#include "asyncresult.h"
#include "projectfiletree.h"

inline QString readText(const QByteArray &data) { return QString::fromUtf8(data).replace("\r\n", "\n"); }

class BlameGutter;
struct Document {
    QString path;
    QByteArray disk;
    bool existed = true, deleted = false, bom = false, crlf = false, compareGit = false,
         encodingSupported = true;
    quint64 revision = 0, baselineRequest = 0, reloadRequest = 0;
    BlameGutter *blame = nullptr;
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
    int jsonTabNumber = 0;
    void showJsonTab(std::optional<QString> snapshot = {});
    void updateTabFonts();
    void message(QString s, systemmessages::State state = systemmessages::State::Info);
    void attachEditorGit(Editor *);
    void openRevisionDiff(QString path, QString parent, QString oid,
                          std::optional<QString> current = {});
    void updateMode();
    bool save(Editor *e);
    bool confirm(Editor *e, bool defer = false);
    QHash<Editor *, quint64> discarded;
    void finishClose();
    bool canClose();
    bool canRun();

    struct FileAction {
        enum Kind { Remove, Restore, Move, Rename } kind;
        QMap<QString, QString> paths; // project path -> destination or temporary snapshot
        std::shared_ptr<QTemporaryDir> backup{};
        QMap<QString, QByteArray> fingerprints{}; // expected contents before removing an item
    };
    QList<FileAction> fileUndo, fileRedo;
    QStringList selectedProjectPaths(const QString &path) const;
    void rememberFileAction(FileAction action);
    void replayFileAction(bool redo);
    enum class Removal { Delete, UndoPaste, RedoDelete };
    FileAction removeProjectItems(const QStringList &paths, Removal mode,
                                  const QMap<QString, QByteArray> &expected = {});
    void deleteProjectFile(const QString &path);
    bool nodeDirectory(const QString &path) const;
    QString nodeFolder(const QString &path) const;
    QString gitTarget() const;
    void updateGitActions();
    void switchProject(const QString &path);
    void openRoot(const QString &requested);
    void scan(bool urgent = false);
    void baseline(Editor *e);
    void refreshTreeColors();
    void copyProjectItems(const QString &path);
    void pasteProjectItems(const QString &path);
    void moveProjectFiles(const QStringList &paths, const QString &folder);
    QString preparePathChange(const QString &path, const QString &planned);
    void applyPathChange(const QString &path, const QString &destination);
    void renameOpenDocuments(const QString &, const QString &);
    void history(bool file, const QString &explicitPath = QString());
    void rebuildExtensions(bool force = false);
    void applyExtensions(bool force = false);
    AsyncTasks *extensionTasks;
    quint64 languageVersion = 0, pluginVersion = 0;
    QString lastExtensionError;
    QFileSystemWatcher watcher;
    QTimer wake, poll;
    bool scanning = false, rescanRequested = false, copyingFiles = false;
    ProjectFileTree *fileTree;
    quint64 pathRevision = 0;
    std::shared_ptr<std::atomic_bool> scanCancellation = std::make_shared<std::atomic_bool>(false);
    Snapshot snapshot;
    std::shared_ptr<Workspace> ws;
    QHash<Editor *, Document> docs;
    QLabel *mode;
    QAction *searchAction = nullptr;
    SearchPanel *searchPanel;
    Console *console;
    RunController* runController=nullptr;
    CodeNavigation *codeNavigation=nullptr;
    void openNavigationTarget(navigation::Location, const QString &pointer = {});
    void attachNavigation(Editor *, const QString &path);
    QMenu *extensions;
    QToolButton *viewJson;
    QWidget *previewActions;
    QButtonGroup *previewModeGroup;
    QList<QAction *> reviewActions, repoActions;
    std::optional<QString> contextPath;
    bool treeTargetPreferred = false;
    QString lastFind;
};
