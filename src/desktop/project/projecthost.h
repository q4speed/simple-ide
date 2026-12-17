// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>
#include <memory>
// The shell owns project lifetimes; each page owns its workspace, editors and processes.
class ProjectHost final : public QMainWindow {
  public:
    struct Page {
        QWidget *view = nullptr;
        QMenuBar *menus = nullptr;
        std::function<bool()> canClose;
        std::function<void()> stop;
        std::function<void(bool, const QStringList &)> activate;
        std::function<bool()> prepareExit;
        std::function<bool()> hasRunningTasks;
        std::function<bool()> closeStillValid;
    };
    using Factory = std::function<Page(const QString &, QWidget *)>;
    explicit ProjectHost(Factory, QWidget *parent = nullptr);
    QWidget *openProject(const QString &);
    QWidget *currentProject() const;
    QStringList projectPaths() const;
    bool closeProject(int index);
    static QString startupProject(const QString &requested = {});
    void restore(const QString &requested = {});
    int projectCount() const;
    QTabBar *projectTabs() const { return bar; }
    std::function<void()> allClosed;

  protected:
    void closeEvent(QCloseEvent *) override;

  private:
    struct Session {
        QString path;
        QWidget *placeholder = nullptr;
        QPointer<QWidget> focus;
        Page page;
    };
    QList<std::shared_ptr<Session>> sessions;
    std::shared_ptr<Session> active;
    Factory factory;
    QTabBar *bar;
    QStackedWidget *stack;
    bool restoring = false, closing = false;
    enum class CloseIntent { Application, Project };
    CloseIntent closeIntent = CloseIntent::Application;
    void select(int);
    int indexOf(const QString &) const;
    void persist();
    void updateLabels();
    void updateOpened();
};
