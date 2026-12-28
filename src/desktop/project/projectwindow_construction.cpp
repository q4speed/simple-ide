// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "layout/layoutstate.h"
#include "layout/editorareafocus.h"
#include "terminal/terminalview.h"
#include "projectwindow_p.h"
#include "preview/jsontab.h"
ProjectWindow::ProjectWindow(const QString &root, QWidget *parent)
    : QMainWindow(parent, parent ? Qt::Widget : Qt::Window) {
    extensionTasks = new AsyncTasks(this);
    codeNavigation = new CodeNavigation(this);
    codeNavigation->feedback = [this](QString text) { message(text); };
    codeNavigation->openTarget = [this](navigation::Location location) { openNavigationTarget(location); };
    setProperty("commandScope", true);
    if (parent)
        menuBar()->setNativeMenuBar(false);
    resize(1190, 790);
    setWindowTitle("Simple IDE");
    setAcceptDrops(false);
    auto bar = new QToolBar("活动栏", this);
    addToolBar(Qt::LeftToolBarArea, bar);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(23, 23));
    bar->setFloatable(false);
    bar->setFixedWidth(48);
    bar->setProperty("role", "activity");
    bar->setMovable(false);
    auto fileMenu = menuBar()->addMenu("文件");
    auto editMenu = menuBar()->addMenu("编辑");
    auto viewMenu = menuBar()->addMenu("视图");
    auto navigationMenu = menuBar()->addMenu("导航");
    auto definition = navigationMenu->addAction("转到定义", QKeySequence(Qt::Key_F12), this, [this] { codeNavigation->go(active()); });
    auto typeDefinition = navigationMenu->addAction("转到类型定义", QKeySequence("Ctrl+Alt+F12"), this, [this] { codeNavigation->go(active(),true); });
    navigationMenu->addSeparator();
    auto back = navigationMenu->addAction("返回上一位置", QKeySequence(QKeySequence::Back), this, [this] { codeNavigation->back(active()); });
    auto forward = navigationMenu->addAction("前进到下一位置", QKeySequence(QKeySequence::Forward), this, [this] { codeNavigation->forward(active()); });
    navigationMenu->addSeparator();
    auto serviceSettings = navigationMenu->addAction("语言服务…", this, [this] { codeNavigation->configure(); });
    shortcuts::bind(definition,"navigation.definition","导航");
    shortcuts::bind(typeDefinition,"navigation.typeDefinition","导航");
    shortcuts::bind(back,"navigation.back","导航");
    shortcuts::bind(forward,"navigation.forward","导航");
    shortcuts::bind(serviceSettings,"navigation.services","导航");
    auto reviewMenu = menuBar()->addMenu("审阅");
    auto gitMenu = menuBar()->addMenu("Git");
    auto runMenu = menuBar()->addMenu("运行");
    extensions = menuBar()->addMenu("扩展");
    rebuildExtensions();
    auto openProject = fileMenu->addAction("打开项目…", QKeySequence::Open, this, [this] {
        auto dir = QFileDialog::getExistingDirectory(this, "打开项目", ws->root);
        if (!dir.isEmpty())
            switchProject(dir);
    });
    auto cloneRepo = fileMenu->addAction("clone…", this, [this] {
        auto dir = gitui::clone(this);
        if (!dir.isEmpty())
            switchProject(dir);
    });
    auto closeProject = fileMenu->addAction("关闭项目", this, [this] {
        if (closeProjectRequested)
            closeProjectRequested();
        else
            close();
    });
    closeProject->setShortcut(QKeySequence("Ctrl+Alt+W"));
    fileMenu->addSeparator();
    auto saveFile = fileMenu->addAction("保存", QKeySequence::Save, this, [this] { save(active()); });
    auto closeTab = fileMenu->addAction("关闭标签页", QKeySequence::Close, this, [this] {
        static_cast<EditorTabs *>(tabs)->closePage(tabs->currentWidget());
    });
    auto recent = reviewMenu->addAction("最近修改…", this, [this] { history(false); });
    auto bases = reviewMenu->addMenu("比较基线");
    bases->addAction("记录当前磁盘快照", this, [this] {
        for (auto it = docs.begin(); it != docs.end(); ++it)
            it->compareGit = false;
        ws->captureRequested = true;
        scan();
    });
    bases->addAction("使用最近的快照", this, [this] {
        for (auto it = docs.begin(); it != docs.end(); ++it)
            it->compareGit = false;
        ws->useSnapshot = true;
        scan();
    });
    bases->addAction("使用 Git HEAD", this, [this] {
        for (auto it = docs.begin(); it != docs.end(); ++it)
            it->compareGit = false;
        ws->useSnapshot = false;
        scan();
    });
    auto pullBranch = gitMenu->addAction("pull", this, [this] {
        if (saveGitDrafts("pull") && gitui::pull(this, ws->root))
            scan(true);
    });
    auto commitChanges = gitMenu->addAction("commit…", this, [this] {
        const auto scope = contextPath;
        if (!saveGitDrafts("commit", scope.value_or(QString{})))
            return;
        gitui::commit(this, ws->root, scope);
        scan(true);
    });
    auto gitView = gitMenu->addAction("Git view", this, [this]{
        if(console->isVisible() && console->gitViewActive())console->hide();
        else console->showGit(ws->root);
    });
    auto localChanges = gitMenu->addAction("Local Changes…", this, [this]{console->showLocalChanges(ws->root);});
    auto pushBranch = gitMenu->addAction("push…", this, [this] {
        if (gitui::push(this, ws->root))
            scan(true);
    });
    auto fetchRemote = gitMenu->addAction("fetch", this, [this] {
        if (gitui::fetch(this, ws->root)) {
            message("远程信息已更新");
            scan(true);
        }
    });
    gitMenu->addSeparator();
    auto branches = gitMenu->addAction("branch…", this, [this] {
        branchMenu->popup(branchButton->mapToGlobal(QPoint(0, branchButton->height())));
    });
    auto newBranch = gitMenu->addAction("New Branch…", this, [this] {
        if (gitui::createBranch(this, ws->root, [this] { return saveGitDrafts("switch"); }))
            scan(true);
    });
    newBranch->setToolTip("git switch -c · 创建并切换到新分支");
    newBranch->setProperty("branchCreate",true);
    gitMenu->addSeparator();
    auto stage = gitMenu->addAction("add", this, [this] {
        auto path = gitTarget();
        if (saveGitDrafts("add", path) && gitui::stagePath(this, ws->root, path))
            scan(true);
    });
    auto gitHistory = gitMenu->addAction(
        "log…", this, [this] { console->showGitLog(ws->root, contextPath.value_or(QString{})); });
    auto gitDiff = gitMenu->addAction("diff HEAD", this, [this] {
        auto path = gitTarget();
        if (path.isEmpty() || nodeDirectory(path))
            return;
        open(path);
        auto editor = active();
        if (!editor || !docs.contains(editor) || docs[editor].path != path)
            return;
        docs[editor].compareGit = true;
        if (docs[editor].deleted)
            editor->load(QDir(ws->root).filePath(path), QString{}, true);
        baseline(editor);
        if (editor->hasPreview())
            editor->setPreviewMode(0, false);
        editor->code->setFocus();
        updateMode();
    });
    repoActions = {gitView, localChanges, pullBranch, commitChanges, pushBranch, fetchRemote, branches,
                   newBranch, stage, gitHistory, gitDiff};
    auto projectBar = new QToolBar("项目", this);
    projectBar->setObjectName("projectHeader");
    projectBar->setProperty("role", "projectHeader");
    projectBar->setMovable(false);
    projectBar->setFloatable(false);
    projectBar->setFixedHeight(40);
    addToolBar(Qt::TopToolBarArea, projectBar);
    projectTitle = new QToolButton;
    projectTitle->setObjectName("projectButton");
    projectTitle->setProperty("role", "projectTitle");
    projectTitle->setMaximumWidth(270);
    projectTitle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    projectTitle->setIconSize(QSize(24, 24));
    projectTitle->setPopupMode(QToolButton::InstantPopup);
    projectMenu = new ProjectMenu(this, {openProject, cloneRepo});
    projectMenu->openRequested = [this](const QString &path) { switchProject(path); };
    projectTitle->setMenu(projectMenu);
    projectBar->addWidget(projectTitle);
    branchButton = new QToolButton;
    branchButton->setObjectName("gitBranchButton");
    branchButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    branchButton->setMaximumWidth(360);
    branchButton->setIcon(activityIcon(Activity::Branch));
    branchButton->setIconSize(QSize(18, 18));
    branchButton->setPopupMode(QToolButton::InstantPopup);
    branchMenu = new GitBranchMenu(
        this, {commitChanges, pullBranch, pushBranch, fetchRemote, newBranch},
        [this] { return saveGitDrafts("switch"); }, [this] { scan(true); });
    branchButton->setMenu(branchMenu);
    projectBar->addWidget(branchButton);
    runController = new RunController(this);
    runController->beforeRun = [this] { return canRun(); };
    runController->execute = [this](const launches::Config &config, const launches::Plan &plan) {
        console->start(config, plan);
    };
    auto run = runMenu->addAction("Run", this, [this] { runController->run(); });
    auto editRun = runMenu->addAction("Edit Configurations…", this, [this] { runController->edit(); });
    shortcuts::bind(editRun, "runConfigurations", "运行");
    addAction(editRun);
    auto stop =
        runMenu->addAction("停止", this, [this] { console->stopConfiguration(runController->selectedId()); });
    auto openTerminal = runMenu->addAction("打开终端", this, [this] {
        console->terminal(contextPath ? QDir(ws->root).filePath(nodeFolder(*contextPath)) : ws->root);
    });
    auto startDebug = runMenu->addAction("Debug", this, [this] { runController->run(true); });
    auto restart = runMenu->addAction("Restart", this,
                                      [this] { console->restartConfiguration(runController->selectedId()); });
    shortcuts::bind(restart, "restart", "运行");
    addAction(restart);
    auto runSpacer = new QWidget;
    runSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    projectBar->addWidget(runSpacer);
    projectBar->addWidget(runController->selector());
    run->setIcon(activityIcon(Activity::Run));
    startDebug->setIcon(activityIcon(Activity::Debug));
    restart->setIcon(activityIcon(Activity::Refresh));
    stop->setIcon(activityIcon(Activity::Stop));
    for (auto action : {run, startDebug, restart, stop})
        projectBar->addAction(action);
    runController->stateChanged = [this, run, startDebug] {
        run->setEnabled(runController->canRun());
        startDebug->setEnabled(runController->canDebug());
        startDebug->setToolTip(
            runController->canDebug() ? "Debug" : "所选类型未提供 Debug 能力，或当前文件不是可运行入口。");
    };
    auto renamePath = fileMenu->addAction("重命名…", this, [this] { renameProjectPath(gitTarget()); });
    renamePath->setShortcut(QKeySequence(Qt::Key_F2));
    renamePath->setToolTip("重命名文件或文件夹");
    shortcuts::bind(renamePath, "renamePath", "文件");
    auto copyRelative = fileMenu->addAction("复制相对路径", this, [this] {
        QApplication::clipboard()->setText(gitTarget().isEmpty() ? "." : gitTarget());
    });
    auto copyAbsolute = fileMenu->addAction("复制绝对路径", this, [this] {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(QDir(ws->root).filePath(gitTarget())));
    });
#ifdef Q_OS_MAC
    auto reveal = fileMenu->addAction("在 Finder 中打开目录", this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(ws->root).filePath(nodeFolder(gitTarget()))));
    });
#else
    auto reveal = fileMenu->addAction("在文件管理器中打开目录", this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(ws->root).filePath(nodeFolder(gitTarget()))));
    });
#endif
    auto fonts = reviewMenu->addMenu("字号");
    auto changeFont = [this](int size) {
        QSettings().setValue("appearance/fontPoints", qBound(10, size, 32));
        appearance::applyUiFont();
        auto revision = qApp->property("preferencesRevision").toLongLong() + 1;
        qApp->setProperty("preferencesRevision", revision);
        preferencesRevision = revision;
        updateTabFonts();
        for (auto view : console->findChildren<QPlainTextEdit *>())
            view->setFont(appearance::codeFont());
        for (auto view : console->findChildren<TerminalView *>())
            view->applyFont();
        tree->setIconSize(QSize(appearance::points() + 5, appearance::points() + 5));
        message(QString("字号：%1 pt").arg(appearance::points()));
    };
    fileMenu->addSeparator();
    auto prefs = fileMenu->addAction("设置…", QKeySequence::Preferences, this,
                                     [this, changeFont] { workbench::settings(this, gitui::settingsPage(ws->root), changeFont); });
    prefs->setMenuRole(QAction::PreferencesRole);

    auto larger = fonts->addAction("放大", this, [changeFont] { changeFont(appearance::points() + 1); });
    larger->setShortcuts({QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")});
    auto smaller = fonts->addAction(
        "缩小", QKeySequence("Ctrl+-"), this, [changeFont] { changeFont(appearance::points() - 1); });
    auto resetFont = fonts->addAction(
        "恢复默认（15 pt）", QKeySequence("Ctrl+0"), this,
        [changeFont] { changeFont(appearance::defaultPoints); });
    auto chooseFont = fonts->addAction("设置字号…", this, [this, changeFont] {
        bool ok = false;
        auto n =
            dialogui::getInt(this, "字号", "界面和代码字号（pt）", appearance::points(), 10, 32, 1, &ok);
        if (ok)
            changeFont(n);
    });
    auto h = new QSplitter;
    h->setProperty("role", "workspaceSplit");
    h->setHandleWidth(8);
    setCentralWidget(h);

    auto left = new QWidget;
    auto l = new QVBoxLayout(left);
    l->setContentsMargins(0, 0, 0, 0);
    auto projectTree = new ProjectTree;
    projectTree->historyRequested = [this](bool redo) { replayFileAction(redo); };
    projectTree->deleteRequested = [this](const QString &path) { deleteProjectFile(path); };
    projectTree->moveRequested = [this](const QStringList &paths, const QString &folder) {
        moveProjectFiles(paths, folder);
    };
    projectTree->copyRequested = [this](const QString &path) { copyProjectItems(path); };
    projectTree->pasteRequested = [this](const QString &path) { pasteProjectItems(path); };
    tree = projectTree;
    fileTree = new ProjectFileTree(tree);
    fileTree->selectionFailed = [this] {
        statusBar()->showMessage("当前文件未显示在项目树中。", 3500);
    };
    connect(projectTree->locateFile, &QToolButton::clicked, this, [this] {
        const auto it = docs.constFind(active());
        if (it != docs.cend())
            fileTree->selectFile(it->path);
    });
    tree->setFrameShape(QFrame::NoFrame);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    tree->setIndentation(18);
    tree->setIconSize(QSize(appearance::points() + 5, appearance::points() + 5));
    tree->setUniformRowHeights(true);
    l->addWidget(tree);

    searchPanel = new SearchPanel;
    auto searchDialog = new QDialog(this);
    searchDialog->setWindowTitle("在文件中查找");
    searchDialog->resize(780, 550);
    auto searchLayout = new QVBoxLayout(searchDialog);
    dialogui::arrange(searchLayout);
    searchLayout->addWidget(searchPanel);
    h->addWidget(left);
    searchPanel->scope = [this] {
        SearchScope s{ws->root, {}, {}};
        for (const auto &path : snapshot.paths)
            if (!snapshot.isIgnored(path))
                s.files << path;
        for (auto e : docs.keys())
            if (!snapshot.isIgnored(docs[e].path) && e->code->isModified())
                s.drafts.insert(docs[e].path, e->code->text());
        return s;
    };
    searchPanel->jump = [this, searchDialog](QString path, int line, int col, QString query) {
        open(path);
        auto e = active();
        if (!e || docs.value(e).path != path)
            return;
        e->code->setCursorPosition(line, 0);
        e->code->ensureLineVisible(line);
        auto text = e->code->text(line);
        if (text.mid(col, query.size()).compare(query, Qt::CaseInsensitive) == 0) {
            auto start = e->code->positionFromLineIndex(line, 0) + text.left(col).toUtf8().size();
            e->code->SendScintilla(QsciScintilla::SCI_SETSEL, start,
                                   start + text.mid(col, query.size()).toUtf8().size());
        }
        searchDialog->hide();
        e->code->setFocus();
    };
    auto files = bar->addAction(activityIcon(Activity::Files), "项目文件");
    auto search = editMenu->addAction("在文件中查找…");
    searchAction = search;
    search->setShortcut(QKeySequence("Ctrl+Shift+F"));

    files->setShortcut(QKeySequence("Ctrl+Shift+E"));
    connect(files, &QAction::triggered, this, [left] { left->setVisible(!left->isVisible()); });
    connect(search, &QAction::triggered, this, [this, searchDialog] {
        QString path;
        auto selected = tree->currentItem();
        if (selected) {
            path = selected->data(0, Qt::UserRole + 1).toString();
            if (selected->data(0, Qt::UserRole).isValid())
                path = QFileInfo(path).path();
        } else if (active() && docs.contains(active()))
            path = QFileInfo(docs[active()].path).path();
        if (path == ".")
            path.clear();
        searchPanel->setFolder(path, contextPath.has_value());
        searchDialog->show();
        searchDialog->raise();
        searchDialog->activateWindow();
        searchPanel->focusSearch();
    });
    recent->setIcon(activityIcon(Activity::History));
    bar->addAction(recent);
    gitHistory->setIcon(activityIcon(Activity::Branch));
    gitHistory->setToolTip("Git log");
    gitView->setIcon(activityIcon(Activity::Branch));
    gitView->setToolTip("Git · Local Changes / Log");
    bar->addAction(gitView);
    openTerminal->setIcon(activityIcon(Activity::Terminal));
    openTerminal->setToolTip("Terminal · 打开本地终端");
    bar->addAction(openTerminal);
    auto jsonViewer = viewMenu->addAction(activityIcon(Activity::Json), "JSON 查看器", this,
                                          [this] { showJsonTab(); });
    shortcuts::bind(jsonViewer, "jsonViewer", "视图");
    jsonViewer->setToolTip("JSON 查看器 · 粘贴内容或打开文件");
    bar->addAction(jsonViewer);
    run->setIcon(activityIcon(Activity::Run));

    auto spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    bar->addWidget(spacer);
    prefs->setIcon(activityIcon(Activity::Settings));
    bar->addAction(prefs);
    auto v = new QSplitter(Qt::Vertical);
    v->setProperty("role", "workspaceSplit");
    v->setHandleWidth(8);
    h->addWidget(v);
    h->setStretchFactor(1, 1);

    auto pane = new QWidget;
    auto m = new QVBoxLayout(pane);
    m->setContentsMargins(0, 0, 0, 0);
    auto controls = new QHBoxLayout;
    mode = new QLabel;
    controls->addWidget(mode, 1);
    auto reviewAction = [&](QString id, QString title, auto callback) {
        auto action = reviewMenu->addAction(title, this, callback);
        reviewActions << action;
        shortcuts::bind(action, id, "审阅");
    };
    reviewAction("previousChange", "上一处改动", [this] {
        if (active())
            active()->navigate(-1);
    });
    reviewAction("nextChange", "下一处改动", [this] {
        if (active())
            active()->navigate(1);
    });
    reviewAction("showOriginal", "展开原文", [this] {
        if (active())
            active()->toggleOriginal();
    });
    reviewAction("sideBySide", "左右对比", [this] {
        if (active())
            active()->toggleSideBySide();
    });
    reviewAction("fileHistory", "文件历史", [this] { history(true); });

    auto editorTabs = new EditorTabs;
    tabs = editorTabs;
    connect(tabs,&QTabWidget::currentChanged,this,[this]{
        codeNavigation->cancelRequests();
        QPointer<Editor> editor = active();
        QTimer::singleShot(600, this, [this,editor]{
            if(editor && editor == active() && isVisible()) codeNavigation->prepare(editor);
        });
    });
    editorTabs->confirmClose = [this](QWidget *page) {
        auto editor = dynamic_cast<Editor *>(page);
        return !editor || confirm(editor);
    };
    editorTabs->isModified = [](QWidget *page) {
        auto editor = dynamic_cast<Editor *>(page);
        return editor && editor->code->isModified();
    };
    editorTabs->release = [this](QWidget *page) {
        auto editor = dynamic_cast<Editor *>(page);
        if (!editor) return;
        discarded.remove(editor);
        console->clearFileHistory(docs.take(editor).path);
        refreshTreeColors();
    };
    tabs->setTabsClosable(true);
    tabs->setDocumentMode(true);
    tabs->setMovable(true);
    tabs->tabBar()->setDrawBase(false);
    auto context = new QWidget;
    context->setLayout(controls);
    controls->setContentsMargins(3, 0, 3, 0);
    controls->removeWidget(mode);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setContentsMargins(0, 0, 0, 0);
    statusBar()->addPermanentWidget(mode);
    shortcuts::bind(systemmessages::install(this,viewMenu), "systemMessages", "视图");
    viewJson = new QToolButton(context);
    viewJson->setObjectName("viewCurrentJson");
    viewJson->setIcon(activityIcon(Activity::Json));
    viewJson->setIconSize(QSize(19, 19));
    viewJson->setToolTip("在 JSON 查看器中打开当前内容");
    viewJson->setAccessibleName(viewJson->toolTip());
    viewJson->hide();
    controls->addWidget(viewJson);
    connect(viewJson, &QToolButton::clicked, this, [this] {
        auto editor = active();
        if (editor && docs.contains(editor))
            showJsonTab(editor->code->text());
    });
    previewActions = new QWidget(context);
    auto previewRow = new QHBoxLayout(previewActions);
    previewRow->setContentsMargins(0, 0, 0, 0);
    previewRow->setSpacing(2);
    previewModeGroup = new QButtonGroup(this);
    const QList<Activity> icons{Activity::Source, Activity::Preview, Activity::Split};
    const QStringList labels{"源码", "预览", "分屏"};
    for (int i = 0; i < icons.size(); ++i) {
        auto button = new QToolButton;
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setIcon(activityIcon(icons[i]));
        button->setIconSize(QSize(18, 18));
        button->setToolTip(labels[i]);
        button->setAccessibleName(labels[i]);
        previewModeGroup->addButton(button, i);
        previewRow->addWidget(button);
    }
    controls->addWidget(previewActions);
    previewActions->hide();
    connect(previewModeGroup, &QButtonGroup::idClicked, this, [this](int mode) {
        if (active())
            active()->setPreviewMode(mode);
    });
    tabs->setCornerWidget(context);
    m->addWidget(tabs);
    v->addWidget(pane);
    console = new Console;
    viewMenu->addAction(console->togglePanel);
    shortcuts::bind(console->togglePanel, "toggleToolPanel", "视图");
    console->openJson = [this](QString text) { showJsonTab(std::move(text)); };
    console->beforeGitChange = [this](QString operation) { return saveGitDrafts(operation); };
    console->repositoryChanged = [this] { scan(true); };
    console->commitRequested = [commitChanges]{commitChanges->trigger();};
    stop->setEnabled(false);
    auto syncStop = new QTimer(this);
    syncStop->setInterval(300);
    connect(syncStop, &QTimer::timeout, this, [this, stop, restart] {
        stop->setEnabled(console->canStopConfiguration(runController->selectedId()));
        restart->setEnabled(console->canRestartConfiguration(runController->selectedId()));
    });
    syncStop->start();
    v->addWidget(console);
    v->setStretchFactor(0, 4);
    v->setStretchFactor(1, 1);
    layoutstate::splitter(h, "workspace.columns", [](const QSplitter &s) {
        int side=qBound(240,s.width()/5,340); return QList<int>{side,qMax(300,s.width()-side)};
    },root,1);
    layoutstate::splitter(v, "workspace.output", [](const QSplitter &s) {
        int output=qBound(340,s.height()/2,600); return QList<int>{qMax(180,s.height()-output),output};
    },root,0);

    QList<QWidget *> focusPanels{left, console};
    for(auto dock:findChildren<QDockWidget*>())focusPanels.append(dock);
    auto editorFocus = new EditorAreaFocus(this, focusPanels);
    auto maximizeEditor = viewMenu->addAction("最大化编辑区");
    maximizeEditor->setCheckable(true);
    maximizeEditor->setEnabled(false);
    maximizeEditor->setShortcut(QKeySequence("Ctrl+Shift+F12"));
    maximizeEditor->setToolTip("双击文件标签可最大化编辑区，再次双击恢复布局");
    shortcuts::bind(maximizeEditor,"maximizeEditor","视图");
    QPointer<QAction> maximizeGuard(maximizeEditor);
    QPointer<EditorAreaFocus> focusGuard(editorFocus);
    editorFocus->changed=[maximizeGuard](bool maximized){if(maximizeGuard)maximizeGuard->setChecked(maximized);};
    connect(maximizeEditor,&QAction::triggered,editorFocus,[editorFocus]{editorFocus->toggle();});
    editorTabs->toggleMaximize=[maximizeGuard]{if(maximizeGuard)maximizeGuard->trigger();};
    connect(tabs,&QTabWidget::currentChanged,maximizeEditor,[this,focusGuard,maximizeGuard]{
        if(maximizeGuard)maximizeGuard->setEnabled(tabs->count()>0);
        if(!tabs->count()&&focusGuard)focusGuard->restore();
    });

    console->openRevisionDiff = [this](QString path, QString parent, QString oid) {
        openRevisionDiff(path, parent, oid);
    };
    console->openLocation = [this](QString path, int line) {
        auto rel = QDir(ws->root).relativeFilePath(path);
        if (!rel.startsWith("../") && QFileInfo::exists(path)) {
            open(rel);
            if (active()) {
                if (line > 0)
                    active()->code->setCursorPosition(line - 1, 0);
                active()->code->setFocus(Qt::OtherFocusReason);
            }
        }
    };
    connect(tabs, &QTabWidget::currentChanged, this, [this] {
        fileTree->cancelSelection();
        treeTargetPreferred = false;
        updateMode();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (!now || !ws || !isAncestorOf(now))
            return;
        if (now == tree || tree->isAncestorOf(now))
            treeTargetPreferred = true;
        else if (qobject_cast<QsciScintilla *>(now))
            treeTargetPreferred = false;
        else
            return;
        updateGitActions();
    });
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](auto item, int) {
        auto path = item->data(0, Qt::UserRole).toString();
        if (!path.isEmpty())
            open(path);
    });

    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree, &QTreeWidget::customContextMenuRequested, this, [this](QPoint point) {
        auto item = tree->itemAt(point);
        if (!item)
            return;
        auto path = item->data(0, Qt::UserRole + 1).toString();
        showProjectContext(path, tree->viewport()->mapToGlobal(point));
    });
    connect(tree, &QTreeWidget::currentItemChanged, this, [this] { updateGitActions(); });
    auto breakpoint = runMenu->addAction("切换断点");
    breakpoint->setShortcut(QKeySequence(Qt::Key_F9));
    connect(breakpoint, &QAction::triggered, this, [this] {
        auto e = active();
        if (!e || !docs.contains(e))
            return;
        int line, col;
        e->code->getCursorPosition(&line, &col);
        auto path = ws->root + "/" + docs[e].path;
        console->toggleBreakpoint(path, line + 1);
        e->code->markerDeleteAll(2);
        for (int n : console->breakpointLines(path))
            e->code->markerAdd(n - 1, 2);
    });
    auto comment = editMenu->addAction("切换行注释");
    comment->setShortcut(QKeySequence("Ctrl+/"));
    comment->setShortcutContext(Qt::WidgetShortcut);
    shortcuts::bind(comment, "toggleComment", "编辑器");
    connect(comment, &QAction::triggered, this, [this] {
        if (auto editor = active(); editor && editor->code->isVisible())
            editor->toggleComment();
    });
    editMenu->addSeparator();
    auto find = editMenu->addAction("查找…");
    find->setShortcut(QKeySequence::Find);
    connect(find, &QAction::triggered, this, [this] {
        if (auto json = dynamic_cast<previews::JsonTab *>(tabs->currentWidget())) json->find();
        else if (auto editor = active()) editor->showFind();
    });
    auto jump = editMenu->addAction("跳到行…");
    jump->setShortcut(QKeySequence("Ctrl+L"));
    connect(jump, &QAction::triggered, this, [this] {
        if (!active())
            return;
        bool ok;
        auto row = dialogui::getInt(this, "跳到行", "行号", 1, 1, active()->code->lines(), 1, &ok);
        if (ok) {
            active()->code->setCursorPosition(row - 1, 0);
            active()->code->ensureLineVisible(row - 1);
        }
    });
    auto replace = editMenu->addAction("替换…");
    replace->setShortcut(QKeySequence("Ctrl+H"));
    connect(replace, &QAction::triggered, this, [this] {
        auto e = active();
        if (!e || e->code->isReadOnly())
            return;
        bool ok = false;
        auto needle =
            dialogui::getText(this, "替换", "查找", QLineEdit::Normal, e->code->selectedText(), &ok);
        if (!ok || needle.isEmpty())
            return;
        auto replacement = dialogui::getText(this, "替换", "替换为", QLineEdit::Normal, {}, &ok);
        if (ok && e->code->findFirst(needle, false, false, false, true))
            e->code->replace(replacement);
    });
    auto quick = editMenu->addAction("快速定位文件");
    quick->setShortcut(QKeySequence("Ctrl+P"));
    connect(quick, &QAction::triggered, this, [this] {
        QDialog picker(this);
        picker.setWindowTitle("快速打开文件");
        picker.resize(540, 400);
        QVBoxLayout layout(&picker);
        dialogui::arrange(&layout);
        QLineEdit input;
        input.setPlaceholderText("输入文件名或路径");
        QListWidget list;
        layout.addWidget(&input);
        layout.addWidget(&list);
        auto fill = [&] {
            list.clear();
            for (auto &path : snapshot.paths)
                if (path.contains(input.text(), Qt::CaseInsensitive)) {
                    list.addItem(path);
                    if (list.count() == 150)
                        break;
                }
            list.setCurrentRow(0);
        };
        fill();
        connect(&input, &QLineEdit::textChanged, &picker, fill);
        connect(&input, &QLineEdit::returnPressed, &picker, &QDialog::accept);
        connect(&list, &QListWidget::itemActivated, &picker, &QDialog::accept);
        if (picker.exec() == QDialog::Accepted && list.currentItem())
            open(list.currentItem()->text());
    });
    auto next = editMenu->addAction("下一个匹配");
    next->setShortcut(QKeySequence::FindNext);
    connect(next, &QAction::triggered, this, [this] {
        if (active())
            active()->code->findNext();
    });
    shortcuts::bind(openProject, "openProject", "文件");
    shortcuts::bind(cloneRepo, "cloneRepo", "文件");
    shortcuts::bind(saveFile, "save", "文件");
    shortcuts::bind(closeTab, "closeTab", "文件");
    shortcuts::bind(closeProject, "closeProject", "文件");
    shortcuts::bind(prefs, "settings", "文件");
    shortcuts::bind(search, "projectSearch", "编辑");
    shortcuts::bind(find, "find", "编辑");
    shortcuts::bind(next, "findNext", "编辑");
    shortcuts::bind(replace, "replace", "编辑");
    shortcuts::bind(jump, "goToLine", "编辑");
    shortcuts::bind(quick, "quickOpen", "编辑");
    shortcuts::bind(files, "toggleFiles", "视图");
    shortcuts::bind(larger, "zoomIn", "视图");
    shortcuts::bind(smaller, "zoomOut", "视图");
    shortcuts::bind(resetFont, "resetZoom", "视图");
    shortcuts::bind(chooseFont, "fontSize", "视图");
    shortcuts::bind(recent, "recentChanges", "审阅");
    shortcuts::bind(pullBranch, "pull", "Git");
    shortcuts::bind(commitChanges, "commit", "Git");
    shortcuts::bind(pushBranch, "push", "Git");
    shortcuts::bind(fetchRemote, "fetch", "Git");
    shortcuts::bind(branches, "branches", "Git");
    shortcuts::bind(newBranch, "newBranch", "Git");
    shortcuts::bind(stage, "stage", "Git");
    shortcuts::bind(gitHistory, "gitHistory", "Git");
    shortcuts::bind(localChanges, "localChanges", "Git");
    shortcuts::bind(gitView, "gitView", "Git");
    shortcuts::bind(gitDiff, "gitDiff", "Git");
    shortcuts::bind(copyRelative, "copyRelativePath", "文件");
    shortcuts::bind(copyAbsolute, "copyAbsolutePath", "文件");
    shortcuts::bind(reveal, "revealDirectory", "文件");
    shortcuts::bind(run, "run", "运行");
    shortcuts::bind(stop, "stop", "运行");
    shortcuts::bind(openTerminal, "terminal", "运行");
    shortcuts::bind(startDebug, "debug", "运行");
    shortcuts::bind(breakpoint, "breakpoint", "运行");
    editMenu->addSeparator();
    editorcommands::registerActions(this, editMenu, [this] { return active() ? active()->code : nullptr; });
    // Older settings persisted Scintilla's WordPartLeft default before Ctrl+/ was reserved.
    const QKeySequence slash("Ctrl+/");
    if (comment->shortcuts().contains(slash))
        if (auto wordLeft = command("editor.WordPartLeft"))
            shortcuts::migrateConflictingDefault(this, wordLeft, {slash});
    shortcuts::migrateConflictingDefault(this, typeDefinition, {QKeySequence("Ctrl+Shift+F12")});
    auto changedOnDisk = [this](const QString &) {
        if (!wake.isActive())
            wake.start();
    };
    wake.setSingleShot(true);
    wake.setInterval(120);
    connect(&wake, &QTimer::timeout, this, [this] { scan(); });
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, changedOnDisk);
    connect(&watcher, &QFileSystemWatcher::fileChanged, this, changedOnDisk);
    connect(&poll, &QTimer::timeout, this, [this] { scan(); });
    poll.start(2000);
    for (auto action : shortcuts::commands(this))
        if (!action->property("editorCommand").isValid())
            addAction(action);
    setFocusProxy(tree);
    openRoot(root);
}
