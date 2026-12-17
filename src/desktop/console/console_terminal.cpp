// SPDX-License-Identifier: GPL-3.0-only
#include "common/activityicons.h"
#include "console.h"
#include "processsupervisor.h"
#include "common/systemmessages.h"
#include "terminal/terminalshells.h"
#include "terminal/terminalview.h"
void Console::installTerminalTools() {
    terminalTools = new QWidget;
    terminalTools->setObjectName("terminalTools");
    auto row = new QHBoxLayout(terminalTools);
    row->setContentsMargins(4, 0, 4, 4);
    row->setSpacing(2);
    auto plus = new QToolButton;
    plus->setObjectName("terminalNew");
    plus->setAutoRaise(true);
    plus->setIcon(activityIcon(Activity::NewSession));
    plus->setToolTip("New Terminal · 新建本地会话");
    row->addWidget(plus);
    auto select = new QToolButton;
    select->setObjectName("terminalShells");
    select->setProperty("role", "shellSelector");
    select->setAutoRaise(true);
    select->setArrowType(Qt::DownArrow);
    select->setToolTip("选择 Shell 并新建会话");
    select->setPopupMode(QToolButton::InstantPopup);
    row->addWidget(select);
    auto menu = new QMenu(select);
    menu->setObjectName("terminalShellMenu");
    select->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        auto preferred = terminals::preferred();
        for (const auto &shell : terminals::shells()) {
            auto action = menu->addAction(shell.name);
            action->setData(shell.program);
            action->setToolTip(shell.program);
            action->setCheckable(true);
            action->setChecked(shell.program == preferred.program);
            connect(action, &QAction::triggered, this, [this, shell] {
                QSettings().setValue("terminal/defaultShell", shell.program);
                newTerminal(tabs->currentWidget()->property("terminalRoot").toString(), shell.program);
            });
        }
    });
    connect(plus, &QToolButton::clicked, this,
            [this] { newTerminal(tabs->currentWidget()->property("terminalRoot").toString()); });
    tabs->setCornerWidget(terminalTools);
    connect(tabs, &QTabWidget::currentChanged, this, [this] { updateTerminalTools(); });
    updateTerminalTools();
}
void Console::updateTerminalTools() {
    auto page = tabs->currentWidget();
    terminalTools->setVisible(page && !page->property("terminalRoot").toString().isEmpty());
}
void Console::terminal(const QString &root) {
    for (int i = tabs->count() - 1; i >= 0; --i) {
        auto page = tabs->widget(i);
        auto process = sessions.value(page);
        if (page->property("terminalRoot").toString() == root && process && processes::active(process)) {
            show();
            tabs->setCurrentIndex(i);
            if (auto view = page->findChild<TerminalView *>())
                view->setFocus();
            return;
        }
    }
    newTerminal(root);
}
void Console::newTerminal(const QString &root, const QString &program) {
    auto shell = terminals::preferred();
    if (!program.isEmpty())
        for (auto candidate : terminals::shells())
            if (candidate.program == program)
                shell = candidate;
    if (shell.program.isEmpty()) {
        systemmessages::center().publish("Terminal", "没有可用的 Shell", systemmessages::State::Error, {},
                                         root);
        return;
    }
    auto page = new QWidget;
    page->setProperty("terminalRoot", root);
    page->setProperty("terminalShell", shell.program);
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto view = new TerminalView;
    layout->addWidget(view);
    connect(view, &TerminalView::error, page, [root](QString error) {
        systemmessages::center().publish("Terminal", "终端会话", systemmessages::State::Warning, error, root);
    });
    connect(view, &TerminalView::ended, page,
            [view](int code) { view->receive(QString("\r\n[会话结束 · %1]\r\n").arg(code).toUtf8()); });
    tabs->addTab(page, "Local · " + shell.name);
    tabs->setCurrentWidget(page);
    show();
    view->closeRequested = [this, page] {
        int index = tabs->indexOf(page);
        if (index >= 0)
            emit tabs->tabCloseRequested(index);
    };
    view->start(shell.program, shell.arguments, root, QProcessEnvironment::systemEnvironment());
    sessions[page] = view->session()->process();
    tabs->setTabIcon(tabs->indexOf(page), activityIcon(Activity::Terminal));
    tabs->setTabToolTip(tabs->indexOf(page), "Terminal · " + root + "\n" + shell.program);
    updateTerminalTools();
    view->setFocus();
}
