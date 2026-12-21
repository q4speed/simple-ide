#pragma once
#include "run/debugsession.h"
#include "launchtypes.h"
#include <QProcess>
#include <QtWidgets>

class LogView;

class Console : public QWidget {
  public:
    explicit Console(QWidget *parent = nullptr);
    QAction *const togglePanel;
    QProcess *launch(const QString &root, const QString &title, const QString &program, QStringList args,
                     QProcessEnvironment environment = {});
    void start(const launches::Config &, const launches::Plan &);
    void restartCurrent();
    bool canRestart() const;
    bool canStopConfiguration(const QString &) const;
    bool canRestartConfiguration(const QString &) const;
    void stopConfiguration(const QString &);
    void restartConfiguration(const QString &);
    void refreshGitLog();
    void clearFileHistory(const QString &path);
    void refreshLocalChanges();
    void showGit(const QString &root);
    bool gitViewActive() const;
    void showLocalChanges(const QString &root);
    std::function<void()> commitRequested;
    std::function<bool(QString)> beforeGitChange;
    std::function<void()> repositoryChanged;
    void showGitLog(const QString &root, const QString &path = {});
    void terminal(const QString &root);
    bool canStop() const;
    bool hasRunningSessions() const;
    void stop();
    void toggleBreakpoint(const QString &path, int line);
    QList<int> breakpointLines(const QString &path) const { return breakpoints.value(path); }
    void stopAll();
    std::function<void(QString)> openJson;
    std::function<void(QString, int)> openLocation;
    std::function<void(QString path, QString parent, QString oid)> openRevisionDiff;

  private:
    QTabWidget *tabs;
    QWidget *terminalTools;
    QWidget *gitTitle;
    QString gitRoot, gitSelectionKey;
    bool restoringGit = false;
    void ensureGit(const QString &root);
    void installTerminalTools();
    void updateTerminalTools();
    void newTerminal(const QString &root, const QString &program = {});
    QHash<QWidget *, DebugSession *> debuggers;
    QHash<QString, QList<int>> breakpoints;
    QHash<QWidget *, QProcess *> sessions;
    QHash<QString, QList<QPointer<QProcess>>> runningConfigs;
    QHash<QProcess *, QPointer<QWidget>> runPages;
    QHash<QWidget *, QPair<launches::Config, launches::Plan>> plans;
    QProcess *startDebug(const launches::Config &, const launches::Plan &, QWidget *page = nullptr);
    QProcess *launchOnPage(const QString &, const QString &, const QString &, QStringList,
                           QProcessEnvironment, QWidget *page);
    void startSession(const launches::Config &, const launches::Plan &, QWidget *page = nullptr);
    bool clearSession(QWidget *page);
    void cancelRestart(QWidget *page);
    void stopProcess(QProcess *);
    void addSessionControls(QWidget *, QVBoxLayout *, LogView *, QProcess *);
    void refreshSessionControls(QWidget *);
};
