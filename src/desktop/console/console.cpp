#include "console.h"
#include "common/activityicons.h"
#include "common/appearance.h"
#include "git/gitlogpanel.h"
#include "git/localchangespanel.h"
#include "logview.h"
#include "processsupervisor.h"
#include "common/systemmessages.h"

Console::Console(QWidget *parent) : QWidget(parent), togglePanel(new QAction("显示/隐藏底部工具区", this)) {
    setProperty("role", "toolPanel");
    setAttribute(Qt::WA_StyledBackground);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(7, 5, 7, 7);
    layout->setSpacing(0);
    tabs = new QTabWidget;
    tabs->setObjectName("consoleTabs");
    tabs->setProperty("role", "toolPanelTabs");
    tabs->tabBar()->setProperty("role", "toolPanelTabs");
    tabs->tabBar()->setDrawBase(false);
    tabs->setTabsClosable(true);
    layout->addWidget(tabs);
    togglePanel->setEnabled(false);
    togglePanel->setToolTip("显示或收起底部工具区，保留当前标签和运行中的会话");
    connect(togglePanel, &QAction::triggered, this, [this] { setVisible(isHidden()); });

    auto corner = new QWidget;
    auto tools = new QHBoxLayout(corner);
    tools->setContentsMargins(4, 0, 4, 4);
    tools->setSpacing(4);
    installTerminalTools();
    tools->addWidget(terminalTools);
    auto minimize = new QToolButton;
    minimize->setObjectName("collapseToolPanel");
    minimize->setAccessibleName("收起底部工具区");
    minimize->setToolTip("收起底部工具区，保留标签和运行中的会话");
    minimize->setAutoRaise(true);
    minimize->setIcon(QIcon(":/icons/controls/minimize.svg"));
    minimize->setIconSize(QSize(16, 16));
    connect(minimize, &QToolButton::clicked, this, &QWidget::hide);
    tools->addWidget(minimize);
    tabs->setCornerWidget(corner, Qt::TopRightCorner);
    gitTitle = new QLabel("Git");
    gitTitle->setObjectName("gitViewTitle");
    gitTitle->setProperty("role", "heading");
    gitTitle->setContentsMargins(10, 0, 12, 0);
    tabs->setCornerWidget(gitTitle, Qt::TopLeftCorner);
    gitTitle->hide();
    connect(tabs, &QTabWidget::currentChanged, this, [this] {
        togglePanel->setEnabled(tabs->count() > 0);
        auto page = tabs->currentWidget();
        auto kind = page ? page->property("gitPage").toString() : QString{};
        gitTitle->setVisible(!kind.isEmpty());
        if (restoringGit || kind.isEmpty())
            return;
        QSettings().setValue(gitSelectionKey, kind);
        if (auto panel = dynamic_cast<LocalChangesPanel *>(page))
            panel->refresh();
        if (auto panel = dynamic_cast<GitLogPanel *>(page))
            panel->refresh();
    });
    connect(tabs, &QTabWidget::tabCloseRequested, this, [this](int n) {
        auto page = tabs->widget(n);
        if (!page || !page->property("gitPage").toString().isEmpty())
            return;
        cancelRestart(page);
        if (auto d = debuggers.take(page)) {
            d->processHandle()->setProperty("userStopped", true);
            d->stop();
        }
        auto p = sessions.value(page);
        if (p && processes::active(p)) {
            stopProcess(p);
            if (page->property("terminalRoot").toString().isEmpty())
                return;
        }
        plans.remove(page);
        sessions.remove(page);
        tabs->removeTab(n);
        page->deleteLater();
        if (!tabs->count())
            hide();
    });
    hide();
}
QProcess *Console::launch(const QString &root, const QString &title, const QString &program, QStringList args,
                          QProcessEnvironment environment) {
    return launchOnPage(root, title, program, args, environment, nullptr);
}
QProcess *Console::launchOnPage(const QString &root, const QString &title, const QString &program,
                                QStringList args, QProcessEnvironment environment, QWidget *page) {
    show();
    if (!page)
        page = new QWidget;
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto log = new ProcessLogView;
    log->setMaximumBlockCount(0);
    log->setFont(appearance::codeFont());
    layout->addWidget(log);
    log->lineClicked = [this, root](QString line) {
        static QRegularExpression re(R"(([^\s()]+?):(\d+)(?::\d+)?)");
        auto m = re.match(line);
        if (m.hasMatch() && openLocation)
            openLocation(QDir(root).absoluteFilePath(m.captured(1)), m.captured(2).toInt());
    };
    auto p = processes::create(page);
    sessions[page] = p;
    p->setWorkingDirectory(root);
    if (!environment.isEmpty())
        p->setProcessEnvironment(environment);
    p->setProcessChannelMode(QProcess::MergedChannels);
    auto buffer = std::make_shared<QByteArray>();
    auto decoder = std::make_shared<QStringDecoder>(QStringDecoder::Utf8);
    auto flush = [log, buffer, decoder] {
        if (buffer->isEmpty())
            return;
        log->appendOutput(QString((*decoder)(*buffer)));
        buffer->clear();
    };
    auto timer = new QTimer(page);
    timer->setInterval(75);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, page, flush);
    connect(p, &QProcess::readyRead, page, [p, buffer, timer] {
        buffer->append(p->readAll());
        if (buffer->size() > 512 * 1024)
            *buffer = "[输出过快，已截断]\n" + buffer->right(256 * 1024);
        if (!timer->isActive())
            timer->start();
    });
    connect(p, &QProcess::finished, page, [=](int code, QProcess::ExitStatus) {
        flush();
        timer->stop();
        log->appendOutput(p->property("userStopped").toBool() ? "\n[已停止]"
                                                              : QString("\n[进程结束 · %1]\n").arg(code));
        log->finishInput();
    });
    connect(p, &QProcess::errorOccurred, page, [=](QProcess::ProcessError error) {
        if (error != QProcess::Crashed || !p->property("userStopped").toBool())
            log->appendOutput(p->errorString() + "\n");
        if (error == QProcess::FailedToStart)
            log->finishInput();
    });
    log->inputSubmitted = [p](QString input) {
        if (p->state() == QProcess::Running)
            p->write(input.toUtf8() + "\n");
    };
    if (tabs->indexOf(page) < 0)
        tabs->addTab(page, title);
    else
        tabs->setTabText(tabs->indexOf(page), title);
    tabs->setCurrentWidget(page);
    log->appendOutput("$ " + program + " " + args.join(' ') + "\n");
    launches::Config config;
    config.id = "console:" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    config.name = title;
    config.type = "builtin.command";
    launches::Plan plan;
    plan.program = program;
    plan.arguments = args;
    plan.cwd = root;
    plan.environment = environment;
    plans[page] = {config, plan};
    addSessionControls(page, layout, log, p);
    log->setFocus();
    p->start(program, args);
    return p;
}
QProcess *Console::startDebug(const launches::Config &config, const launches::Plan &plan, QWidget *page) {
    show();
    if (!page)
        page = new QWidget;
    auto layout = new QVBoxLayout(page);
    auto d = new DebugSession(page);
    debuggers.insert(page, d);
    layout->setContentsMargins(0, 0, 0, 0);
    auto log = new LogView;
    log->setFont(appearance::codeFont());
    log->setReadOnly(true);
    log->setMaximumBlockCount(4000);
    layout->addWidget(log);
    auto input = new QLineEdit;
    input->setObjectName("debugExpression");
    input->setEnabled(false);
    input->setPlaceholderText("暂停时输入表达式");
    layout->addWidget(input);
    connect(input, &QLineEdit::returnPressed, d, [d, input] {
        d->evaluate(input->text());
        input->clear();
    });
    d->output = [log](QString text) { log->appendDebug(text.trimmed()); };
    d->ended = [log, input] {
        log->appendDebug("[调试结束]");
        input->setEnabled(false);
    };
    d->location = openLocation;
    for (auto it = breakpoints.begin(); it != breakpoints.end(); ++it)
        d->setBreakpoints(it.key(), it.value());
    if (tabs->indexOf(page) < 0)
        tabs->addTab(page, "Debug · " + config.name);
    else
        tabs->setTabText(tabs->indexOf(page), "Debug · " + config.name);
    tabs->setCurrentWidget(page);
    addSessionControls(page, layout, log, d->processHandle());
    d->startConfigured(plan.program, plan.arguments, plan.cwd, plan.adapterId, plan.debugArguments,
                       plan.environment, plan.debugTransport);
    return d->processHandle();
}
void Console::stopProcess(QProcess *process) {
    if (process)
        process->setProperty("userStopped", true);
    processes::stop(process);
}
bool Console::hasRunningSessions() const {
    for (auto process : sessions)
        if (processes::active(process))
            return true;
    for (auto debug : debuggers)
        if (debug->running())
            return true;
    return false;
}
void Console::toggleBreakpoint(const QString &path, int line) {
    auto &lines = breakpoints[path];
    if (!lines.removeOne(line))
        lines << line;
    for (auto d : debuggers)
        d->setBreakpoints(path, lines);
}
bool Console::canStop() const {
    auto page = tabs->currentWidget();
    auto p = sessions.value(page);
    auto d = debuggers.value(page);
    return (page && page->property("restartPending").toBool()) || (p && processes::active(p)) ||
           (d && d->running());
}
void Console::stop() {
    cancelRestart(tabs->currentWidget());
    if (auto d = debuggers.value(tabs->currentWidget())) {
        d->processHandle()->setProperty("userStopped", true);
        d->stop();
    }
    stopProcess(sessions.value(tabs->currentWidget()));
    refreshSessionControls(tabs->currentWidget());
}
void Console::stopAll() {
    for (auto timer : findChildren<QTimer *>("runRestartTimer")) {
        if (auto page = qobject_cast<QWidget *>(timer->parent()))
            page->setProperty("restartPending", false);
        timer->stop();
        timer->deleteLater();
    }
    for (auto d : debuggers) {
        d->processHandle()->setProperty("userStopped", true);
        d->stop();
    }
    for (auto p : sessions)
        stopProcess(p);
}

void Console::start(const launches::Config &config, const launches::Plan &plan) {
    startSession(config, plan);
}
void Console::startSession(const launches::Config &config, const launches::Plan &plan, QWidget *page) {
    auto active = runningConfigs.value(config.id);
    for (auto it = active.begin(); it != active.end();)
        if (!*it || !processes::active(it->data()))
            it = active.erase(it);
        else
            ++it;
    if (!config.multiple && !active.isEmpty()) {
        if (auto page = runPages.value(active.first()))
            tabs->setCurrentWidget(page);
        show();
        systemmessages::center().publish("Run", config.name + " · 已在运行", systemmessages::State::Info,
                                         "可使用 Restart 重启，或在配置中启用 Allow multiple instances。",
                                         plan.cwd);
        return;
    }
    if (page && !clearSession(page))
        return;
    auto process = plan.debug ? startDebug(config, plan, page)
                              : launchOnPage(plan.cwd, config.name, plan.program, plan.arguments,
                                             plan.environment, page);
    if (!process)
        return;
    runningConfigs[config.id] = active;
    runningConfigs[config.id] << process;
    page = tabs->currentWidget();
    runPages[process] = page;
    plans[page] = {config, plan};
    refreshSessionControls(page);
    connect(process, &QProcess::errorOccurred, page, [config, plan, process](auto error) {
        if (error == QProcess::Crashed && process->property("userStopped").toBool())
            return;
        systemmessages::center().publish("Run", config.name, systemmessages::State::Error,
                                         process->errorString(), plan.cwd);
    });
    connect(process, &QProcess::finished, page,
            [config, plan, process](int exit, QProcess::ExitStatus status) {
                systemmessages::center().publish(
                    "Run", config.name + " · exit " + QString::number(exit),
                    process->property("userStopped").toBool()     ? systemmessages::State::Canceled
                    : status == QProcess::NormalExit && exit == 0 ? systemmessages::State::Success
                                                                  : systemmessages::State::Error,
                    {}, plan.cwd);
            });
}
bool Console::canRestart() const {
    auto page = tabs->currentWidget();
    return page && page->property("terminalRoot").toString().isEmpty() && plans.contains(page);
}
void Console::restartCurrent() {
    auto page = tabs->currentWidget();
    if (!page || !page->property("terminalRoot").toString().isEmpty() || !plans.contains(page) ||
        page->property("restartPending").toBool())
        return;
    auto pair = plans.value(page);
    auto old = debuggers.contains(page) ? debuggers.value(page)->processHandle() : sessions.value(page);
    stop();
    page->setProperty("restartPending", true);
    auto timer = new QTimer(page);
    timer->setObjectName("runRestartTimer");
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    QPointer<QProcess> previous = old;
    QPointer<QWidget> target = page;
    timer->setInterval(40);
    connect(timer, &QTimer::timeout, this, [this, timer, elapsed, previous, target, pair] {
        if (!target || tabs->indexOf(target) < 0) {
            timer->stop();
            timer->deleteLater();
            return;
        }
        if (!previous || !processes::active(previous)) {
            timer->stop();
            // The page contents are rebuilt below; keep the currently emitting timer alive until return.
            timer->setParent(this);
            timer->deleteLater();
            target->setProperty("restartPending", false);
            startSession(pair.first, pair.second, target);
        } else if (elapsed->elapsed() > 4000) {
            timer->stop();
            timer->deleteLater();
            target->setProperty("restartPending", false);
            refreshSessionControls(target);
            systemmessages::center().publish("Run", pair.first.name + " · 未重启",
                                             systemmessages::State::Error, "旧进程尚未退出。",
                                             pair.second.cwd);
        }
    });
    timer->start();
    refreshSessionControls(page);
}
bool Console::clearSession(QWidget *page) {
    if (tabs->indexOf(page) < 0)
        return false;
    auto debug = debuggers.value(page);
    QPointer<QProcess> process = debug ? debug->processHandle() : sessions.value(page);
    if (process && processes::active(process))
        return false;
    for (auto timer : page->findChildren<QTimer *>())
        timer->stop();
    if (process)
        QObject::disconnect(process, nullptr, page, nullptr);
    debuggers.remove(page);
    sessions.remove(page);
    plans.remove(page);
    for (auto it = runPages.begin(); it != runPages.end();) {
        if (it.value() == page)
            it = runPages.erase(it);
        else
            ++it;
    }
    for (const auto &key : runningConfigs.keys()) {
        auto &list = runningConfigs[key];
        for (auto it = list.begin(); it != list.end();) {
            if (!*it || it->data() == process)
                it = list.erase(it);
            else
                ++it;
        }
        if (list.isEmpty())
            runningConfigs.remove(key);
    }
    qDeleteAll(page->children());
    if (process)
        delete process.data();
    return true;
}
void Console::cancelRestart(QWidget *page) {
    if (!page)
        return;
    for (auto timer : page->findChildren<QTimer *>("runRestartTimer")) {
        timer->stop();
        timer->deleteLater();
    }
    page->setProperty("restartPending", false);
}

bool Console::canStopConfiguration(const QString &id) const {
    if (id.isEmpty())
        return canStop();
    for (auto process : runningConfigs.value(id))
        if (process && processes::active(process))
            return true;
    return canStop();
}
bool Console::canRestartConfiguration(const QString &id) const {
    if (id.isEmpty())
        return canRestart();
    for (auto value : plans)
        if (value.first.id == id)
            return true;
    return canRestart();
}
void Console::stopConfiguration(const QString &id) {
    for (auto timer : findChildren<QTimer *>("runRestartTimer")) {
        auto page = qobject_cast<QWidget *>(timer->parent());
        if (!page || (!id.isEmpty() && plans.value(page).first.id != id))
            continue;
        page->setProperty("restartPending", false);
        timer->stop();
        timer->deleteLater();
    }
    if (id.isEmpty()) {
        stop();
        return;
    }
    bool stopped = false;
    for (auto process : runningConfigs.value(id))
        if (process && processes::active(process)) {
            stopped = true;
            bool debug = false;
            for (auto session : debuggers)
                if (session->processHandle() == process) {
                    session->processHandle()->setProperty("userStopped", true);
                    session->stop();
                    debug = true;
                    break;
                }
            if (!debug)
                stopProcess(process);
        }
    if (!stopped)
        stop();
}
void Console::restartConfiguration(const QString &id) {
    auto current = tabs->currentWidget();
    if (id.isEmpty() || (plans.contains(current) && plans.value(current).first.id == id)) {
        restartCurrent();
        return;
    }
    for (int i = tabs->count() - 1; i >= 0; --i) {
        auto page = tabs->widget(i);
        if (plans.contains(page) && plans.value(page).first.id == id) {
            tabs->setCurrentWidget(page);
            restartCurrent();
            return;
        }
    }
    restartCurrent();
}

void Console::addSessionControls(QWidget *page, QVBoxLayout *layout, LogView *log, QProcess *process) {
    log->openJson = openJson;
    auto bar = new QFrame(page);
    bar->setObjectName("sessionToolbar");
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 3, 8, 3);
    row->setSpacing(4);
    auto button = [&](QString id, QString tip, Activity icon, std::function<void()> clicked) {
        auto b = new QToolButton(bar);
        b->setObjectName(id);
        b->setIcon(activityIcon(icon));
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        row->addWidget(b);
        connect(b, &QToolButton::clicked, page, std::move(clicked));
    };
    button("sessionRestart", "Restart · 重新运行此会话", Activity::Refresh, [this, page] {
        tabs->setCurrentWidget(page);
        restartCurrent();
    });
    button("sessionStop", "Stop · 停止此会话", Activity::Stop, [this, page] {
        tabs->setCurrentWidget(page);
        stop();
    });
    if (auto debug = debuggers.value(page)) {
        button("sessionContinue", "Continue · 继续执行", Activity::Continue,
               [debug] { debug->resume(false); });
        button("sessionStepOver", "Step Over · 单步跳过", Activity::StepOver,
               [debug] { debug->resume(true); });
        debug->stateChanged = [this, page] { refreshSessionControls(page); };
    }
    button("sessionClear", "Clear · 清空此会话日志", Activity::Clear, [log] {
        if (auto processLog = dynamic_cast<ProcessLogView *>(log))
            processLog->clearOutput();
        else {
            log->clear();
            log->refreshLines();
        }
    });
    row->addStretch();
    auto search = new QLineEdit(bar);
    search->setObjectName("sessionSearch");
    search->setPlaceholderText("搜索输出");
    search->setToolTip("搜索此会话输出 · Enter 下一处，Shift+Enter 上一处");
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(300);
    search->setMinimumWidth(140);
    row->addWidget(search);
    auto toggle = [&](QString name, QString text, QString tip) {
        auto b = new QToolButton(bar);
        b->setObjectName(name);
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setAutoRaise(true);
        row->insertWidget(row->count() - 1, b);
        return b;
    };
    auto pause = toggle("sessionPauseScroll", "暂停滚动", "固定阅读位置，继续接收输出。再次点击跟随最新日志");
    connect(pause, &QToolButton::toggled, log, &LogView::setPaused);
    auto fold = toggle("sessionFold", "折叠堆栈", "隐藏调用栈帧，保留异常信息。按关键词过滤时显示命中的栈帧");
    auto empty = new QLabel("无匹配", bar);
    empty->setObjectName("sessionNoMatches");
    empty->setProperty("role", "muted");
    empty->hide();
    row->insertWidget(row->count() - 2, empty);
    log->filterStatus = [fold, empty](int n, bool noMatches) {
        empty->setVisible(noMatches);
        fold->setText(n ? QString("展开堆栈 (%1)").arg(n) : QString("折叠堆栈"));
    };
    auto level = new QComboBox(bar);
    level->setObjectName("sessionLevel");
    level->addItems({"全部", "错误", "警告"});
    level->setToolTip("按日志级别过滤");
    row->insertWidget(row->count() - 1, level);
    auto filter = toggle("sessionFilter", "过滤", "只显示包含搜索词的行，可与日志级别组合使用");
    auto update = [=] {
        search->setPlaceholderText(filter->isChecked() ? "过滤输出" : "搜索输出");
        log->setFilter(level->currentIndex(), filter->isChecked() ? search->text() : QString{}, fold->isChecked());
    };
    connect(level, &QComboBox::currentIndexChanged, log, update);
    connect(fold, &QToolButton::toggled, log, update);
    connect(filter, &QToolButton::toggled, log, update);
    connect(search, &QLineEdit::textChanged, log, [=] { if (filter->isChecked()) update(); });
    connect(search, &QLineEdit::returnPressed, log, [log, search] {
        log->findVisible(search->text(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    layout->insertWidget(0, bar);
    // A parent process can exit before its supervised child group is reaped.
    // Poll only during that short cleanup phase, never for an idle console.
    auto cleanup = new QTimer(page);
    cleanup->setInterval(100);
    connect(cleanup, &QTimer::timeout, page, [this, page, process, cleanup] {
        refreshSessionControls(page);
        if (!processes::active(process))
            cleanup->stop();
    });
    connect(process, &QProcess::stateChanged, page, [this, page, process, cleanup](auto state) {
        refreshSessionControls(page);
        if (state == QProcess::NotRunning && processes::active(process))
            cleanup->start();
    });
    connect(process, &QProcess::errorOccurred, page, [this, page](auto) { refreshSessionControls(page); });
    refreshSessionControls(page);
}
void Console::refreshSessionControls(QWidget *page) {
    if (!page)
        return;
    const auto debug = debuggers.value(page);
    const auto process = debug ? debug->processHandle() : sessions.value(page);
    const bool active = process && processes::active(process);
    const bool stopping = active && process->property("userStopped").toBool();
    const bool pending = page->property("restartPending").toBool();
    const bool paused = active && !stopping && !pending && debug && debug->paused();
    auto enable = [&](const char *id, bool value) {
        if (auto b = page->findChild<QToolButton *>(id))
            b->setEnabled(value);
    };
    enable("sessionStop", pending || (active && !stopping));
    enable("sessionRestart", plans.contains(page) && !pending);
    enable("sessionContinue", paused);
    enable("sessionStepOver", paused);
    if (auto input = page->findChild<QLineEdit *>("debugExpression"))
        input->setEnabled(paused);
}
