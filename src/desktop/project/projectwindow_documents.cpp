// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "editor/imagepreview.h"
#include "asyncresult.h"
#include "commitmodel.h"
#include "projectwindow_p.h"
#include "preview/jsontab.h"
#include "preview/openapipreview.h"
#include "terminal/terminalview.h"
bool ProjectWindow::confirmProjectClose() {
    if (!canClose())
        return false;
    if (hasRunningTasks()) {
        dialogui::Prompt prompt(this, "关闭项目",
                                    "确认关闭项目“" + QFileInfo(ws->root).fileName() + "”吗？",
                                    "此项目正在运行的程序、调试会话和扩展任务将停止。其他项目不受影响。");
        return prompt.confirmed() && closeStillValid();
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
        updateTabFonts();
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
    auto read = background::read(this, "正在打开文件…", [owner, head, path, abs, deleted] {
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
    e->code->addAction(command("toggleComment"));
    e->viewChanged = [this] { updateMode(); };
    e->runEntry = [this](launches::Entry entry, launches::EntryAction action) {
        runController->entry(entry, action);
    };
    docs.insert(e, {path, data, !deleted, deleted, decoded.format.bom, decoded.format.crlf, false,
                    decoded.format.utf8});
    e->openLocal = [this](QString abs) {
        auto rel = QDir(ws->root).relativeFilePath(abs);
        if (!rel.startsWith("../") && QFileInfo(abs).isFile())
            open(rel);
    };
    e->load(ws->root + "/" + path, decoded.text, deleted || !decoded.format.utf8);
    if (!deleted && decoded.format.utf8) {
        attachEditorGit(e);
        attachNavigation(e, QDir::cleanPath(abs));
    }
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
        if (docs.contains(e) && e->code->isModified() &&
            !storeDraft(draftFile(ws->root, docs[e].path), {docs[e].disk, e->code->text()}))
            message("草稿恢复副本写入失败", systemmessages::State::Error);
    });
    if (auto draft = restoreDraft(backup); draft && !deleted && decoded.format.utf8) {
        dialogui::Prompt prompt(this, "恢复草稿", "恢复“" + path + "”上次未保存的草稿吗？",
                                    "恢复后可以继续编辑。放弃草稿将删除恢复副本。");
        const auto reply = prompt.choose(QMessageBox::Yes, "恢复草稿", QMessageBox::Discard, "放弃草稿");
        if (reply == QMessageBox::Yes) {
            docs[e].disk = draft->base;
            e->code->setText(draft->text);
            e->code->setModified(true);
        } else if (reply == QMessageBox::Discard) {
            QFile::remove(backup);
        } else {
            static_cast<EditorTabs *>(tabs)->closePage(e);
            return;
        }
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
    dialogui::Prompt prompt(this, operation, "确认保存更改并执行 " + operation + " 吗？",
                                QString("将先保存 %1 个文件。保存失败时不会执行后续操作。").arg(pending.size()));
    if (!prompt.confirmed())
        return false;
    for (auto editor : pending)
        if (!save(editor))
            return false;
    return true;
}

Editor *ProjectWindow::active() const { return dynamic_cast<Editor *>(tabs->currentWidget()); }

void ProjectWindow::updateTabFonts() {
    for (int i = 0; i < tabs->count(); ++i) {
        auto page = tabs->widget(i);
        if (auto editor = dynamic_cast<Editor *>(page)) editor->applyFont();
        else if (auto json = dynamic_cast<previews::JsonTab *>(page)) json->applyFont();
    }
}

void ProjectWindow::showJsonTab(std::optional<QString> snapshot) {
    auto tab = new previews::JsonTab;
    tab->newTab = [this](std::optional<QString> text) { showJsonTab(std::move(text)); };
    tab->projectFile = [this](const QDropEvent *event) {
        auto relative = static_cast<ProjectTree *>(tree)->draggedFile(event);
        return relative.isEmpty() ? QString{} : QDir(ws->root).filePath(relative);
    };
    tab->draft = [this](const QString &path) -> std::optional<QString> {
        auto relative = QDir(ws->root).relativeFilePath(path);
        for (auto it = docs.cbegin(); it != docs.cend(); ++it)
            if (it->path == relative && it.key()->code->isModified()) return it.key()->code->text();
        return {};
    };
    tabs->setCurrentIndex(tabs->addTab(tab, activityIcon(Activity::Json), QString("JSON %1").arg(++jsonTabNumber)));
    tab->present(std::move(snapshot));
}

void ProjectWindow::message(QString s, systemmessages::State state) {
    systemmessages::center().publish("工作区", s, state, {}, ws ? ws->root : QString{});
}

void ProjectWindow::openRevisionDiff(QString path, QString parent, QString oid,
                                     std::optional<QString> current) {
    if (!ws)
        return;
    const auto key = (current ? QString("working") : oid) + "/" + path;
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->widget(i)->property("revisionDiff").toString() == key) {
            if (current) {
                static_cast<EditorTabs *>(tabs)->closePage(tabs->widget(i));
                break;
            }
            tabs->setCurrentIndex(i);
            return;
        }
    }
    auto editor = new Editor;
    editor->setProperty("revisionDiff", key);
    editor->code->setReadOnly(true);
    auto root = ws->root;
    auto revisions = (parent.isEmpty() ? QString("空版本") : parent.left(10)) + "  →  " + oid.left(10);
    if (current)
        revisions = (parent.isEmpty() ? QString("空版本") : "HEAD " + parent.left(10)) + "  →  当前编辑内容";
    auto title = "Diff · " + QFileInfo(path).fileName() + " · " + (current ? QString("Local") : oid.left(8));
    int index = tabs->addTab(editor, projectIcon(path, false), title);
    tabs->setTabToolTip(index, path + "\n" + revisions);
    tabs->setCurrentIndex(index);
    editor->code->setText("正在读取提交版本…");
    tasks::read(editor, [root, parent, oid, path, current] {
        auto value = commitmodel::previewTrees(root, parent, oid, path);
        if (current && value.text)
            value.after = *current;
        return value;
    }, [this, editor, root, path, revisions](commitmodel::Preview result) {
        if (tabs->indexOf(editor) < 0)
            return;
        if (!result.text) {
            editor->code->setText(result.error.isEmpty() ? result.notice.trimmed() : result.error);
            return;
        }
        editor->viewChanged = [this] { updateMode(); };
        editor->loadRevisionDiff(QDir(root).filePath(path), result.before, result.after, revisions);
    });
}

void ProjectWindow::updateMode() {
    if (!ws)
        return;
    updateGitActions();
    auto e = active();
    for (const auto &id : {QString("navigation.definition"), QString("navigation.typeDefinition")})
        if (auto action = command(id))
            action->setEnabled(e && !e->property("navigationPath").toString().isEmpty());
    if (auto action = command("navigation.back"))
        action->setEnabled(codeNavigation->canBack());
    if (auto action = command("navigation.forward"))
        action->setEnabled(codeNavigation->canForward());
    runController->setCurrentFile(e && docs.contains(e) ? QDir(ws->root).filePath(docs[e].path) : QString{},
                                  e ? e->code->text(0) : QString{});
    static_cast<ProjectTree *>(tree)->locateFile->setEnabled(e && docs.contains(e) && !docs[e].deleted);
    viewJson->setVisible(e && docs.contains(e) && docs[e].path.endsWith(".json", Qt::CaseInsensitive));
    previewActions->setVisible(e && e->hasPreview());
    if (e && e->hasPreview())
        previewModeGroup->button(e->previewMode())->setChecked(true);
    for (auto action : reviewActions) {
        bool usable = e && e->hasChanges();
        if (action->text() == "文件历史")
            usable = e && docs.contains(e);
        else if (action->text() == "展开原文")
            usable = e && e->hasOriginalChanges();
        if (e && e->property("revisionDiff").isValid() && action->text() == "左右对比")
            usable = false;
        action->setVisible(usable);
    }
    if (e && !docs.contains(e)) {
        if (e->property("revisionDiff").isValid()) {
            mode->setText("  Git Diff · 只读   /   " + e->property("revisionDiff").toString().section('/', 1));
            return;
        }
        auto dependency = e->property("navigationPath").toString();
        mode->setText(dependency.isEmpty() ? QString("  最近修改 · 只读")
                                           : "  依赖文件 · 只读   /   " + dependency);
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
        dialogui::Prompt box(this, "磁盘版本已变化", "如何保存“" + d.path + "”的更改？",
                                 exists ? "磁盘内容已变化。覆盖将替换磁盘上的版本。" :
                                          "磁盘上的文件已删除。保存到原路径将重新创建文件。");
        if (exists)
            box.setDetailedText("当前磁盘内容：\n" + readText(current));
        auto choice = box.choose(QMessageBox::Save, "另存草稿", QMessageBox::Discard,
                                 exists ? "覆盖磁盘版本" : "重新创建");
        if (choice == QMessageBox::Save) {
            path = QFileDialog::getSaveFileName(this, "另存草稿", path + ".copy");
            if (path.isEmpty())
                return false;
        } else if (choice != QMessageBox::Discard)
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
        dialogui::notice(this, "保存失败", result.error);
        return false;
    }
    if (path == ws->root + "/" + d.path) {
        d.disk = bytes;
        d.deleted = false;
        d.existed = true;
        fileTree->saved(d.path, bytes);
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
    dialogui::Prompt prompt(this, "未保存的更改", "关闭前保存“" + docs.value(e).path + "”的更改吗？",
                                "放弃更改将丢失本次未保存的内容。");
    auto r = prompt.choose(QMessageBox::Save, "保存", QMessageBox::Discard, "放弃更改");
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
            dialogui::Prompt prompt(this, "运行项目", "运行前保存“" + docs.value(e).path + "”的更改吗？",
                                        "使用磁盘版本时，本次运行不会包含未保存的更改。");
            auto r = prompt.choose(QMessageBox::Yes, "保存更改", QMessageBox::No, "使用磁盘版本");
            if (r == QMessageBox::Cancel)
                return false;
            if (r == QMessageBox::Yes && !save(e))
                return false;
        }
    return true;
}

void ProjectWindow::reloadDocument(Editor *editor, bool baselineChanged) {
    auto request = ++docs[editor].reloadRequest;
    auto owner = ws;
    auto path = docs.value(editor).path;
    auto abs = QDir(owner->root).filePath(path);
    struct Read {
        documents::DiskVersion disk;
        documents::Decoded decoded;
    };
    tasks::read(
        editor,
        [abs] {
            auto disk = documents::read(abs);
            auto decoded = documents::decode(disk.bytes);
            return Read{std::move(disk), std::move(decoded)};
        },
        [this, editor, request, owner, path, baselineChanged](Read result) {
            if (ws != owner || !docs.contains(editor) || docs[editor].reloadRequest != request)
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
}

void ProjectWindow::attachNavigation(Editor *editor, const QString &path) {
    codeNavigation->attach(editor, path);
    editor->openReference = [this, editor](QString relative, QString pointer) {
        const QFileInfo source(editor->property("navigationPath").toString());
        const auto file = QDir::cleanPath(source.absoluteDir().filePath(relative));
        openNavigationTarget({file}, pointer);
    };
}

void ProjectWindow::openNavigationTarget(navigation::Location location, const QString &pointer) {
    const auto path = QDir::cleanPath(location.path);
    if (!QFileInfo(path).isFile()) {
        message("跳转目标已不存在：" + path);
        return;
    }
    Editor *target = nullptr;
    for (int i = 0; i < tabs->count(); ++i) {
        auto editor = dynamic_cast<Editor *>(tabs->widget(i));
        if (!editor) continue;
        if (editor->property("navigationPath").toString() == path) {
            target = editor;
            break;
        }
    }
    if (!target) {
        auto relative = QDir(ws->root).relativeFilePath(path);
        if (!relative.startsWith("../") && !QDir::isAbsolutePath(relative)) {
            open(relative);
            if (active() && active()->property("navigationPath").toString() == path)
                target = active();
        } else {
            if (QFileInfo(path).size() > 2 * 1024 * 1024) {
                message("项目外部文件超过 2 MiB，暂不打开。");
                return;
            }
            auto owner = ws;
            auto revision = pathRevision;
            auto read = background::read(this, "正在打开依赖文件…", [path] { return documents::read(path); });
            if (!read || owner != ws || revision != pathRevision)
                return;
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->widget(i)->property("navigationPath").toString() == path) {
                    openNavigationTarget(location, pointer);
                    return;
                }
            const auto &disk = *read;
            if (!disk.error.isEmpty() || disk.bytes.contains('\0')) {
                message(disk.error.isEmpty() ? "目标不是可预览的文本文件。" : disk.error);
                return;
            }
            auto decoded = documents::decode(disk.bytes);
            target = new Editor;
            target->load(path, decoded.text, true);
            attachNavigation(target, path);
            int index =
                tabs->addTab(target, projectIcon(path, false), QFileInfo(path).fileName() + " · 只读");
            tabs->setTabToolTip(index, path);
        }
    }
    if (!target)
        return;
    tabs->setCurrentWidget(target);
    auto view = target->code;
    if (!pointer.isEmpty()) {
        if (view->length() > 2 * 1024 * 1024 || view->lines() > 50000) {
            message("文件过大，无法定位引用。", systemmessages::State::Warning);
            return;
        }
        location.line = previews::yamlPointerLine(view->text(), pointer);
        if (location.line < 0) {
            message("未找到引用 " + QFileInfo(path).fileName() + pointer, systemmessages::State::Warning);
            return;
        }
        if (target->previewMode() == 1) target->setPreviewMode(2, false);
        view->ensureLineVisible(location.line);
    }
    int line = qBound(0, location.line, view->lines() - 1);
    auto text = view->text(line);
    int pos = view->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE, line) +
              text.left(qMax(0, location.column)).toUtf8().size();
    view->SendScintilla(QsciScintilla::SCI_GOTOPOS, pos);
    view->ensureLineVisible(line);
    view->setFocus();
    updateMode();
}
