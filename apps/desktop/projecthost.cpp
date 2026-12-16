// SPDX-License-Identifier: GPL-3.0-only
#include "projecthost.h"
#include "projectmenu.h"
ProjectHost::ProjectHost(Factory create, QWidget *parent) : QMainWindow(parent), factory(std::move(create)) {
    setObjectName("projectHost");
    resize(1190, 820);
    auto body = new QWidget;
    auto layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    bar = new QTabBar;
    bar->setObjectName("projectTabs");
    bar->setProperty("role", "projects");
    bar->setDocumentMode(true);
    bar->setDrawBase(false);
    bar->setExpanding(false);
    bar->setTabsClosable(true);
    bar->setMovable(true);
    bar->setUsesScrollButtons(true);
    bar->setElideMode(Qt::ElideMiddle);
    bar->setIconSize(QSize(18, 18));
    layout->addWidget(bar);
    stack = new QStackedWidget;
    stack->setObjectName("projectStack");
    layout->addWidget(stack, 1);
    setCentralWidget(body);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (!now)
            return;
        for (const auto &session : sessions)
            if (session->page.view && (session->page.view == now || session->page.view->isAncestorOf(now))) {
                session->focus = now;
                break;
            }
    });
    connect(bar, &QTabBar::currentChanged, this, [this](int index) { select(index); });
    connect(bar, &QTabBar::tabCloseRequested, this, [this](int index) { closeProject(index); });
    connect(bar, &QTabBar::tabMoved, this, [this](int from, int to) {
        sessions.move(from, to);
        select(bar->currentIndex());
        persist();
    });
}
int ProjectHost::indexOf(const QString &path) const {
    for (int i = 0; i < sessions.size(); ++i)
        if (recentprojects::same(sessions[i]->path, path))
            return i;
    return -1;
}
QStringList ProjectHost::projectPaths() const {
    QStringList paths;
    for (const auto &session : sessions)
        paths << session->path;
    return paths;
}
int ProjectHost::projectCount() const { return sessions.size(); }
QWidget *ProjectHost::currentProject() const { return active ? active->page.view : nullptr; }
void ProjectHost::persist() {
    if (restoring)
        return;
    QSettings settings;
    settings.setValue("projects/open", projectPaths());
    if (active) {
        settings.setValue("projects/active", active->path);
        settings.setValue("workspace", active->path);
    }
}
void ProjectHost::updateLabels() {
    for (int i = 0; i < sessions.size(); ++i) {
        auto path = sessions[i]->path;
        auto name = QFileInfo(path).fileName();
        if (name.isEmpty())
            name = path;
        int duplicates = 0;
        for (const auto &other : sessions)
            duplicates += QFileInfo(other->path).fileName() == QFileInfo(path).fileName();
        if (duplicates > 1)
            name += " — " + QFileInfo(path).dir().dirName();
        bar->setTabText(i, name);
        bar->setTabToolTip(i, path);
        bar->setTabIcon(i, recentprojects::icon(path));
    }
}
void ProjectHost::updateOpened() {
    auto paths = projectPaths();
    for (const auto &session : sessions)
        if (session->page.activate)
            session->page.activate(session == active, paths);
}
void ProjectHost::select(int index) {
    if (index < 0 || index >= sessions.size())
        return;
    auto next = sessions[index];
    if (active == next)
        return;
    if (active) {
        active->page.view->setEnabled(false);
        if (active->page.activate)
            active->page.activate(false, projectPaths());
    }
    if (!next->page.view) {
        next->page = factory(next->path, stack);
        Q_ASSERT(next->page.view);
        next->page.view->setWindowFlags(Qt::Widget);
        stack->addWidget(next->page.view);
        stack->removeWidget(next->placeholder);
        next->placeholder->deleteLater();
        next->placeholder = nullptr;
        if (next->page.menus) {
            next->page.menus->setNativeMenuBar(false);
            next->page.menus->hide();
        }
    }
    active = next;
    stack->setCurrentWidget(next->page.view);
    next->page.view->setEnabled(true);
    menuBar()->clear();
    if (next->page.menus)
        for (auto action : next->page.menus->actions())
            menuBar()->addAction(action);
    updateOpened();
    setWindowTitle(next->page.view->windowTitle());
    recentprojects::remember(next->path);
    persist();
    if (next->focus && next->focus->isVisible())
        next->focus->setFocus(Qt::OtherFocusReason);
    else
        next->page.view->setFocus(Qt::OtherFocusReason);
}
QWidget *ProjectHost::openProject(const QString &value) {
    auto path = recentprojects::normalized(value);
    int existing = indexOf(path);
    if (existing >= 0) {
        bar->setCurrentIndex(existing);
        select(existing);
        return currentProject();
    }
    if (!QFileInfo(path).isDir()) {
        QMessageBox::warning(this, "打开项目", "项目目录不存在，可能已被移动或删除。\n" + path);
        return nullptr;
    }
    auto session = std::make_shared<Session>();
    session->path = path;
    session->placeholder = new QWidget;
    stack->addWidget(session->placeholder);
    sessions << session;
    {
        QSignalBlocker block(bar);
        bar->addTab(QFileInfo(path).fileName());
    }
    updateLabels();
    bar->setCurrentIndex(sessions.size() - 1);
    select(sessions.size() - 1);
    return currentProject();
}
QString ProjectHost::startupProject(const QString &requested) {
    auto valid = [](const QString &value) {
        if (value.isEmpty())
            return QString{};
        const auto path = recentprojects::normalized(value);
        return QFileInfo(path).isDir() ? path : QString{};
    };
    if (!requested.isEmpty())
        return valid(requested);
    QSettings settings;
    QStringList candidates{settings.value("projects/active").toString(),
                           settings.value("workspace").toString()};
    candidates += settings.value("projects/open").toStringList();
    for (const auto &candidate : candidates) {
        auto path = valid(candidate);
        if (!path.isEmpty())
            return path;
    }
    return {};
}
void ProjectHost::restore(const QString &requested) {
    // Resolve before creating pages: a page may update the legacy workspace setting.
    const auto selected = startupProject(requested);
    restoring = true;
    auto stored = QSettings().value("projects/open").toStringList();
    QStringList paths;
    for (const auto &raw : stored) {
        auto path = recentprojects::normalized(raw);
        if (!QFileInfo(path).isDir())
            continue;
        bool duplicate = false;
        for (const auto &old : paths)
            duplicate |= recentprojects::same(old, path);
        if (!duplicate)
            paths << path;
    }
    for (const auto &path : paths) {
        auto session = std::make_shared<Session>();
        session->path = path;
        session->placeholder = new QWidget;
        stack->addWidget(session->placeholder);
        sessions << session;
        QSignalBlocker block(bar);
        bar->addTab(QFileInfo(path).fileName());
    }
    updateLabels();
    if (!selected.isEmpty())
        openProject(selected);
    restoring = false;
    persist();
}
bool ProjectHost::closeProject(int index) {
    if (index < 0 || index >= sessions.size() || closing)
        return false;
    if (sessions.size() == 1) {
        QScopedValueRollback intent(closeIntent, CloseIntent::Project);
        return close();
    }
    auto original = active;
    auto session = sessions[index];
    if (session->page.view) {
        bar->setCurrentIndex(index);
        select(index);
        if (session->page.canClose && !session->page.canClose())
            return false;
        if (session->page.stop)
            session->page.stop();
    }
    if (active == session) {
        menuBar()->clear();
        active.reset();
    }
    auto widget = session->page.view ? session->page.view : session->placeholder;
    stack->removeWidget(widget);
    {
        QSignalBlocker block(bar);
        sessions.removeAt(index);
        bar->removeTab(index);
    }
    widget->deleteLater();
    updateLabels();
    if (original && original != session)
        bar->setCurrentIndex(sessions.indexOf(original));
    select(bar->currentIndex());
    updateOpened();
    persist();
    return true;
}
void ProjectHost::closeEvent(QCloseEvent *event) {
    if (closing) {
        event->accept();
        return;
    }
    auto original = active;
    const bool exiting = closeIntent == CloseIntent::Application;
    bool running = false;
    if (exiting)
        for (const auto &session : sessions)
            if (session->page.hasRunningTasks && session->page.hasRunningTasks())
                running = true;
    if (running) {
        QMessageBox prompt(
            QMessageBox::Question, "退出应用",
            "确认退出 Simple IDE 吗？\n退出后，所有项目将关闭，正在运行的程序、调试会话和扩展任务将停止。",
            QMessageBox::Yes | QMessageBox::Cancel, this);
        prompt.setObjectName("confirmApplicationExit");
        prompt.button(QMessageBox::Yes)->setText("退出应用");
        prompt.button(QMessageBox::Cancel)->setText("取消");
        prompt.setDefaultButton(QMessageBox::Cancel);
        prompt.setEscapeButton(QMessageBox::Cancel);
        if (prompt.exec() != QMessageBox::Yes) {
            event->ignore();
            return;
        }
    }
    // Collect every document decision before stopping any project. Application exit
    // uses the document guard only, so task confirmation is never repeated per page.
    for (int i = 0; i < sessions.size(); ++i)
        if (sessions[i]->page.view) {
            bar->setCurrentIndex(i);
            select(i);
            auto &page = sessions[i]->page;
            const auto &guard = exiting && page.prepareExit ? page.prepareExit : page.canClose;
            if (guard && !guard()) {
                event->ignore();
                return;
            }
        }
    if (original) {
        int index = sessions.indexOf(original);
        bar->setCurrentIndex(index);
        select(index);
    }
    for (const auto &session : sessions)
        if (session->page.closeStillValid && !session->page.closeStillValid()) {
            event->ignore();
            return;
        }
    persist();
    closing = true;
    for (const auto &session : sessions)
        if (session->page.stop)
            session->page.stop();
    event->accept();
    if (allClosed)
        allClosed();
}
