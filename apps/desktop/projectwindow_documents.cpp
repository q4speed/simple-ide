// SPDX-License-Identifier: GPL-3.0-only
#include "projectwindow_p.h"
#include "terminalview.h"
#include "imagepreview.h"
bool ProjectWindow::confirmProjectClose() {
    if (!canClose())
        return false;
    if (hasRunningTasks()) {
        QMessageBox prompt(QMessageBox::Question, "关闭项目",
                           "确认关闭此项目吗？\n此项目正在运行的程序、调试会话和扩展任务将停止。",
                           QMessageBox::Yes | QMessageBox::Cancel, this);
        prompt.button(QMessageBox::Yes)->setText("关闭项目");
        prompt.button(QMessageBox::Cancel)->setText("取消");
        prompt.setDefaultButton(QMessageBox::Cancel);
        prompt.setEscapeButton(QMessageBox::Cancel);
        return prompt.exec() == QMessageBox::Yes && closeStillValid();
    }
    return true;
}

bool ProjectWindow::prepareApplicationExit() { return canClose(); }
bool ProjectWindow::hasRunningTasks() const {
    return console->hasRunningSessions() || extensionTasks->activeCount();
}

ProjectWindow::~ProjectWindow() { scanCancellation->store(true); }

bool ProjectWindow::closeStillValid() const {
    for (auto it = docs.cbegin(); it != docs.cend(); ++it)
        if (it.key()->code->isModified() &&
            (!discarded.contains(it.key()) || discarded.value(it.key()) != it->revision))
            return false;
    return true;
}

void ProjectWindow::finishClose() {
    for (auto it = discarded.cbegin(); it != discarded.cend(); ++it)
        if (docs.contains(it.key()) && docs.value(it.key()).revision == it.value()) {
            // Do not let a pending debounce recreate a discarded draft during teardown.
            it.key()->code->setModified(false);
            QFile::remove(draftFile(ws->root, docs.value(it.key()).path));
        }
    discarded.clear();
}

void ProjectWindow::stopProject() {
    finishClose();
    scanCancellation->store(true);
    extensionTasks->cancelAll();
    console->stopAll();
    codeNavigation->stop();
}

void ProjectWindow::setSessionActive(bool active, const QStringList &opened) {
    projectMenu->setOpenProjects(opened);
    bool was = property("sessionActive").toBool();
    setProperty("sessionActive", active);
    poll.setInterval(active ? 2000 : 10000);
    if (!active) {
        codeNavigation->stop();
        for (auto dialog : findChildren<QDialog *>())
            if (dialog->isVisible() && !dialog->isModal())
                dialog->hide();
        return;
    }
    auto extensionRevision = qApp->property("extensionsRevision").toULongLong();
    if (property("extensionRevision").toULongLong() != extensionRevision) {
        setProperty("extensionRevision", extensionRevision);
        applyExtensions(true);
    }
    languages::reload();
    plugins::reload();
    if (languageVersion != languages::registry().generation() ||
        pluginVersion != plugins::registry().generation()) {
        applyExtensions();
    }
    auto revision = qApp->property("preferencesRevision").toLongLong();
    if (preferencesRevision != revision) {
        preferencesRevision = revision;
        for (auto action : shortcuts::commands(this))
            action->setShortcuts(
                shortcuts::parse(QSettings().value("shortcuts/" + action->property("commandId").toString(),
                                                   action->property("defaultShortcuts"))));
        for (int i = 0; i < tabs->count(); ++i)
            static_cast<Editor *>(tabs->widget(i))->applyFont();
        for (auto view : console->findChildren<QPlainTextEdit *>())
            view->setFont(appearance::codeFont());
        for (auto view : console->findChildren<TerminalView *>())
            view->applyFont();
        tree->setIconSize(QSize(appearance::points() + 5, appearance::points() + 5));
    }
    if (!was)
        scan(true);
}

void ProjectWindow::open(const QString &path) {
    for (auto e : docs.keys())
        if (docs[e].path == path) {
            tabs->setCurrentWidget(e);
            return;
        }
    auto abs = ws->root + "/" + path;
    QFileInfo info(abs);
    if (info.isSymLink() || info.size() > 16 * 1024 * 1024) {
        message("符号链接或超过 16 MiB 的文件仅支持在系统应用中查看");
        return;
    }
    bool deleted = !info.exists();
    auto owner = ws;
    auto head = snapshot.head;
    const auto revision = pathRevision;
    auto read =
        background::read(this, "正在打开文件…", [owner, head, path, abs, deleted] {
            if (!deleted)
                return documents::read(abs);
            bool ok = false;
            auto bytes = owner->original(head, path, ok);
            return documents::DiskVersion{false, bytes, ok ? QString{} : QString("无法读取删除前的版本")};
        });
    if (!read || ws != owner || revision != pathRevision || (deleted && snapshot.head != head))
        return;
    for (auto e : docs.keys())
        if (docs[e].path == path) {
            tabs->setCurrentWidget(e);
            return;
        }
    const auto &disk = *read;
    if (!disk.error.isEmpty()) {
        message(disk.error, systemmessages::State::Error);
        return;
    }
    QByteArray data = disk.bytes;
    if (data.contains('\0')) {
        QImageReader reader(abs);
        auto size = reader.size();
        if (reader.canRead() && size.isValid() && qint64(size.width()) * size.height() < 40000000) {
            auto image = reader.read();
            if (image.isNull()) {
                message("无法解码图片 · " + reader.errorString(), systemmessages::State::Error);
                return;
            }
            auto preview = new ImagePreview(std::move(image), path, this);
            preview->setWindowFilePath(abs);
            preview->show();
        } else
            message("二进制文件 · " + QString::number(data.size()) + " 字节");
        return;
    }
    auto decoded = documents::decode(data);
    if (!decoded.format.utf8)
        message("此文件不是 UTF-8 文本，已只读打开");
    if (!deleted && !watcher.files().contains(abs))
        watcher.addPath(abs);
    auto e = new Editor;
    e->syntaxDiagnostic = [this, e](QString error) {
        message("语法着色 · " + docs.value(e).path + " · " + error, systemmessages::State::Warning);
    };
    e->viewChanged = [this] { updateMode(); };
    e->runEntry=[this](launches::Entry entry,launches::EntryAction action){runController->entry(entry,action);};
    docs.insert(e, {path, data, !deleted, deleted, decoded.format.bom, decoded.format.crlf, false,
                    decoded.format.utf8});
    e->openLocal = [this](QString abs) {
        auto rel = QDir(ws->root).relativeFilePath(abs);
        if (!rel.startsWith("../") && QFileInfo(abs).isFile())
            open(rel);
    };
    e->load(ws->root + "/" + path, decoded.text, deleted || !decoded.format.utf8);
    if (!deleted && decoded.format.utf8) codeNavigation->attach(e,QDir::cleanPath(abs));
    tabs->setCurrentIndex(tabs->addTab(e, projectIcon(path, false), QFileInfo(path).fileName()));
    e->applyShortcuts();
    tabs->setTabToolTip(tabs->indexOf(e), path);
    connect(e->code, &QsciScintilla::modificationChanged, this, [this, e](bool dirty) {
        if (docs.contains(e)) {
            tabs->setTabText(tabs->indexOf(e), QFileInfo(docs[e].path).fileName() + (dirty ? " •" : ""));
            refreshTreeColors();
            updateMode();
        }
    });
    auto backup = draftFile(ws->root, path);
    auto timer = new QTimer(e);
    timer->setSingleShot(true);
    timer->setInterval(900);
    connect(e->code, &QsciScintilla::textChanged, timer, [this, timer, e] {
        if (!docs.contains(e))
            return;
        ++docs[e].revision;
        if (active() == e)
            runController->setCurrentFile(QDir(ws->root).filePath(docs[e].path), e->code->text(0));
        timer->start();
    });
    connect(timer, &QTimer::timeout, e, [this, e] {
        if (docs.contains(e) && e->code->isModified() && !storeDraft(draftFile(ws->root, docs[e].path), {docs[e].disk, e->code->text()}))
            message("草稿恢复副本写入失败", systemmessages::State::Error);
    });
    if (auto draft = restoreDraft(backup); draft && !deleted && decoded.format.utf8) {
        auto reply = QMessageBox::question(this, "恢复编辑", "恢复上次未保存的草稿？",
                                           QMessageBox::Yes | QMessageBox::No);
        if (reply == QMessageBox::Yes) {
            docs[e].disk = draft->base;
            e->code->setText(draft->text);
            e->code->setModified(true);
        } else
            QFile::remove(backup);
    }
    baseline(e);
}

void ProjectWindow::closeEvent(QCloseEvent *event) {
    if (!confirmProjectClose() || !closeStillValid()) {
        event->ignore();
        return;
    }
    stopProject();
    event->accept();
}

QAction *ProjectWindow::command(const QString &id) const {
    for (auto action : shortcuts::commands(const_cast<ProjectWindow *>(this)))
        if (action->property("commandId") == id)
            return action;
    return nullptr;
}

bool ProjectWindow::saveGitDrafts(const QString &operation, const QString &path) {
    QList<Editor *> pending;
    for (auto editor : docs.keys())
        if (editor->code->isModified() &&
            (path.isEmpty() || docs[editor].path == path || docs[editor].path.startsWith(path + "/")))
            pending << editor;
    if (pending.isEmpty())
        return true;
    QMessageBox prompt(QMessageBox::Question, operation,
                       QString("有 %1 个文件尚未保存。保存后继续%2？").arg(pending.size()).arg(operation),
                       QMessageBox::NoButton, this);
    prompt.setOption(QMessageBox::Option::DontUseNativeDialog);
    auto yes = prompt.addButton("保存并继续", QMessageBox::AcceptRole);
    auto cancel = prompt.addButton("取消", QMessageBox::RejectRole);
    prompt.setDefaultButton(cancel);
    prompt.exec();
    if (prompt.clickedButton() != yes)
        return false;
    for (auto editor : pending)
        if (!save(editor))
            return false;
    return true;
}

Editor *ProjectWindow::active() const { return static_cast<Editor *>(tabs->currentWidget()); }

void ProjectWindow::message(QString s, systemmessages::State state) {
    systemmessages::center().publish("工作区", s, state, {}, ws ? ws->root : QString{});
}

void ProjectWindow::updateMode() {
    if (!ws)
        return;
    updateGitActions();
    auto e = active();
    for(const auto &id:{QString("navigation.definition"),QString("navigation.typeDefinition")})
        if(auto action=command(id))action->setEnabled(e&&!e->property("navigationPath").toString().isEmpty());
    if(auto action=command("navigation.back"))action->setEnabled(codeNavigation->canBack());
    if(auto action=command("navigation.forward"))action->setEnabled(codeNavigation->canForward());
    runController->setCurrentFile(e && docs.contains(e) ? QDir(ws->root).filePath(docs[e].path) : QString{},
                                  e ? e->code->text(0) : QString{});
    markdownActions->setVisible(e && e->isMarkdown());
    if (e && e->isMarkdown())
        markdownModeGroup->button(e->markdownMode())->setChecked(true);
    for (auto action : reviewActions) {
        bool usable = e && e->hasChanges();
        if (action->text() == "文件历史")
            usable = e && docs.contains(e);
        else if (action->text() == "展开原文")
            usable = e && e->hasOriginalChanges();
        action->setVisible(usable);
    }
    if (e && !docs.contains(e)) {
        auto dependency=e->property("navigationPath").toString();
        mode->setText(dependency.isEmpty()?QString("  最近修改 · 只读"):"  依赖文件 · 只读   /   "+dependency);
        return;
    }
    QString base = e && docs.value(e).compareGit           ? "Git HEAD · " + snapshot.gitHead.left(8)
                   : snapshot.head.startsWith("snapshot:") ? "手动快照"
                   : snapshot.head.isEmpty()               ? "本地工作区"
                                                           : "Git HEAD · " + snapshot.head.left(8);
    mode->setText("  " + base + (e ? "   /   " + docs[e].path : ""));
}

bool ProjectWindow::save(Editor *e) {
    if (!e || !docs.contains(e) || !e->code->isModified())
        return true;
    auto &d = docs[e];
    if (!d.encodingSupported) {
        message("此文件的编码不支持安全保存，请使用其他编辑器转换为 UTF-8。", systemmessages::State::Error);
        return false;
    }
    QString path = ws->root + "/" + d.path;
    QFile f(path);
    auto exists = f.exists();
    QByteArray current;
    if (exists) {
        if (!f.open(QIODevice::ReadOnly)) {
            message(f.errorString(), systemmessages::State::Error);
            return false;
        }
        current = f.readAll();
        f.close();
    }
    if (exists != d.existed || current != d.disk) {
        QMessageBox box(QMessageBox::Warning, "磁盘版本已变化", "外部程序修改了 " + d.path,
                        QMessageBox::Cancel, this);
        box.setDetailedText("当前磁盘内容：\n" + readText(current));
        auto copy = box.addButton("另存草稿", QMessageBox::ActionRole);
        auto over = box.addButton("覆盖此版本", QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() == copy) {
            path = QFileDialog::getSaveFileName(this, "另存草稿", path + ".copy");
            if (path.isEmpty())
                return false;
        } else if (box.clickedButton() != over)
            return false;
        else {
            QFile verify(path);
            if (verify.exists() != exists ||
                (exists && (!verify.open(QIODevice::ReadOnly) || verify.readAll() != current))) {
                message("磁盘再次变化，请重新保存");
                return false;
            }
        }
    }
    auto bytes = documents::encode(e->code->text(), {d.encodingSupported, d.bom, d.crlf});
    auto expected =
        path == ws->root + "/" + d.path ? documents::DiskVersion{exists, current, {}} : documents::read(path);
    auto result = documents::write(path, bytes, expected);
    if (result.status != documents::WriteStatus::Saved) {
        systemmessages::center().publish("文件", "保存失败", systemmessages::State::Error,
                                         d.path + "\n" + result.error, ws->root);
        QMessageBox::warning(this, "保存失败", result.error);
        return false;
    }
    if (path == ws->root + "/" + d.path) {
        d.disk = bytes;
        d.deleted = false;
        d.existed = true;
        if (snapshot.isIgnored(d.path))
            pendingSavedColors.remove(d.path);
        else if (bytes.size() <= 1024 * 1024)
            pendingSavedColors[d.path] = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        else {
            QFileInfo info(path);
            pendingSavedColors[d.path] = QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ":" +
                                         QByteArray::number(info.size());
        }
        e->code->setModified(false);
        refreshTreeColors();
        QFile::remove(draftFile(ws->root, d.path));
    } else {
        message("草稿副本已保存");
        return false;
    }
    message("已保存 " + d.path, systemmessages::State::Success);
    scan();
    return true;
}

bool ProjectWindow::confirm(Editor *e, bool defer) {
    if (!e || !e->code->isModified())
        return true;
    const auto revision = docs.value(e).revision;
    auto r = QMessageBox::question(this, "未保存的更改", "保存 " + docs.value(e).path + "？",
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Discard) {
        if (!docs.contains(e) || revision != docs.value(e).revision)
            return false;
        if (defer)
            discarded.insert(e, revision);
        else
            QFile::remove(draftFile(ws->root, docs[e].path));
        return true;
    }
    return r == QMessageBox::Save && save(e);
}

bool ProjectWindow::canClose() {
    discarded.clear();
    for (auto e : docs.keys())
        if (!confirm(e, true)) {
            discarded.clear();
            return false;
        }
    return closeStillValid();
}

bool ProjectWindow::canRun() {
    for (auto e : docs.keys())
        if (e->code->isModified()) {
            auto r = QMessageBox::question(this, "运行项目", "保存草稿并运行？选择 No 使用磁盘版本。",
                                           QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
            if (r == QMessageBox::Cancel)
                return false;
            if (r == QMessageBox::Yes && !save(e))
                return false;
        }
    return true;
}

void ProjectWindow::reloadDocument(Editor *editor, bool baselineChanged) {
    auto request = ++reloadRequests[editor];
    auto owner = ws;
    auto path = docs.value(editor).path;
    auto abs = QDir(owner->root).filePath(path);
    struct Read {
        documents::DiskVersion disk;
        documents::Decoded decoded;
    };
    auto watch = new QFutureWatcher<Read>(editor);
    connect(watch, &QFutureWatcherBase::finished, editor,
            [this, editor, watch, request, owner, path, baselineChanged] {
                auto result = watch->result();
                watch->deleteLater();
                if (ws != owner || !docs.contains(editor) || reloadRequests.value(editor) != request)
                    return;
                auto &document = docs[editor];
                if (!result.disk.error.isEmpty()) {
                    message(path + " · " + result.disk.error, systemmessages::State::Error);
                    return;
                }
                if (!result.disk.exists) {
                    if (!document.deleted) {
                        document.deleted = true;
                        if (!editor->code->isModified())
                            editor->code->setReadOnly(true);
                        message(path + " 已从磁盘删除");
                    }
                    return;
                }
                if (result.disk.bytes != document.disk || document.deleted) {
                    if (editor->code->isModified()) {
                        message(path + " 外部已修改，保存时可比较");
                        return;
                    }
                    int line, column;
                    editor->code->getCursorPosition(&line, &column);
                    auto first = editor->code->firstVisibleLine();
                    document.disk = result.disk.bytes;
                    document.existed = true;
                    document.deleted = false;
                    document.bom = result.decoded.format.bom;
                    document.crlf = result.decoded.format.crlf;
                    document.encodingSupported = result.decoded.format.utf8;
                    editor->load(QDir(owner->root).filePath(path), result.decoded.text,
                                 !document.encodingSupported);
                    editor->code->setCursorPosition(qMin(line, editor->code->lines() - 1), column);
                    editor->code->setFirstVisibleLine(first);
                    baseline(editor);
                } else if (baselineChanged)
                    baseline(editor);
            });
    watch->setFuture(QtConcurrent::run([abs] {
        auto disk = documents::read(abs);
        auto decoded = documents::decode(disk.bytes);
        return Read{std::move(disk), std::move(decoded)};
    }));
}

void ProjectWindow::openNavigationTarget(navigation::Location location) {
    const auto path=QDir::cleanPath(location.path);
    if(!QFileInfo(path).isFile()){message("跳转目标已不存在："+path);return;}
    Editor *target=nullptr;
    for(int i=0;i<tabs->count();++i){auto editor=static_cast<Editor *>(tabs->widget(i));if(editor->property("navigationPath").toString()==path){target=editor;break;}}
    if(!target){
        auto relative=QDir(ws->root).relativeFilePath(path);
        if(!relative.startsWith("../")&&!QDir::isAbsolutePath(relative)){open(relative);if(active()&&active()->property("navigationPath").toString()==path)target=active();}
        else {
            if(QFileInfo(path).size()>2*1024*1024){message("项目外部文件超过 2 MiB，暂不打开。");return;}
            auto owner = ws;
            auto revision = pathRevision;
            auto read = background::read(this,"正在打开依赖文件…",[path]{return documents::read(path);});
            if (!read || owner != ws || revision != pathRevision)
                return;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->widget(i)->property("navigationPath").toString() == path) {
                    openNavigationTarget(location);
                    return;
                }
            const auto &disk = *read;
            if(!disk.error.isEmpty()||disk.bytes.contains('\0')){message(disk.error.isEmpty()?"目标不是可预览的文本文件。":disk.error);return;}
            auto decoded=documents::decode(disk.bytes);target=new Editor;target->load(path,decoded.text,true);
            codeNavigation->attach(target,path);int index=tabs->addTab(target,projectIcon(path,false),QFileInfo(path).fileName()+" · 只读");tabs->setTabToolTip(index,path);
        }
    }
    if(!target)return;tabs->setCurrentWidget(target);
    auto view=target->code;int line=qBound(0,location.line,view->lines()-1);auto text=view->text(line);int pos=view->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE,line)+text.left(qMax(0,location.column)).toUtf8().size();
    view->SendScintilla(QsciScintilla::SCI_GOTOPOS,pos);view->ensureLineVisible(line);view->setFocus();updateMode();
}
