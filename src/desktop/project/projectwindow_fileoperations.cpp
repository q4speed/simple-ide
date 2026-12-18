// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "changelists.h"
#include "projectwindow_p.h"
#include "blamegutter.h"

void ProjectWindow::deleteProjectFile(const QString &path) {
    if (!ws || path.isEmpty() || nodeDirectory(path))
        return;
    const auto owner = ws;
    const auto revision = pathRevision;
    const auto absolute = QDir(owner->root).filePath(path);
    auto modified = [&] {
        for (auto it = docs.cbegin(); it != docs.cend(); ++it)
            if (it->path == path && it.key()->code->isModified())
                return true;
        return false;
    };
    if (modified()) {
        dialogui::notice(this, "删除文件", "文件有未保存的更改，请先保存或关闭该标签页。\n" + path);
        return;
    }
#ifdef Q_OS_MACOS
    const auto effect = "文件将移到废纸篓。";
#else
    const auto effect = "文件将移到回收站。";
#endif
    dialogui::Prompt box(this, "删除文件", "确认删除文件“" + path + "”吗？", effect);
    box.setObjectName("deleteProjectFileDialog");
    if (!box.confirmed() || ws != owner || revision != pathRevision || modified())
        return;
    const auto error = documents::trashFile(owner->root, path);
    if (!error.isEmpty()) {
        message(path + " · " + error, systemmessages::State::Error);
        dialogui::notice(this, "删除文件", error);
        return;
    }
    ++pathRevision;
    fileTree->removeFile(path);
    for (auto editor : docs.keys())
        if (docs.value(editor).path == path)
            static_cast<EditorTabs *>(tabs)->closePage(editor);
    for (auto window : findChildren<QWidget *>())
        if (window->isWindow() && window->windowFilePath() == absolute)
            window->close();
    scan(true);
}

void ProjectWindow::renameProjectPath(const QString &path) {
    if (!ws || path.isEmpty())
        return;
    const auto owner = ws;
    const QFileInfo source(QDir(owner->root).filePath(path));
    QDialog dialog(this);
    dialog.setObjectName("renameProjectPathDialog");
    dialog.setWindowTitle("重命名");
    dialog.setMinimumSize(480, 180);
    dialog.resize(520, 180);
    dialog.setSizeGripEnabled(true);
    auto layout = new QVBoxLayout(&dialog);
    dialogui::arrange(layout);
    auto label = new QLabel("新名称：");
    layout->addWidget(label);
    auto input = new QLineEdit(source.fileName());
    input->setObjectName("renameProjectName");
    input->setMinimumHeight(32);
    label->setBuddy(input);
    layout->addWidget(input);
    layout->addStretch();
    dialogui::footer(dialog, layout, "dialogPrimary", "确认", true);
    QTimer::singleShot(0, &dialog, [&] {
        input->setFocus();
        input->setSelection(0, source.isDir() || source.completeBaseName().isEmpty()
                                   ? source.fileName().size()
                                   : source.completeBaseName().size());
    });
    if (dialog.exec() != QDialog::Accepted || ws != owner)
        return;
    const auto name = input->text();
    if (name == source.fileName())
        return;
    const auto parent = QFileInfo(path).path();
    const auto planned = parent == "." ? name : parent + "/" + name;
    auto fail = [&](const QString &error) {
        message(error, systemmessages::State::Error);
        dialogui::notice(this, "重命名", error);
    };
    const auto error = preparePathChange(path, planned);
    if (!error.isEmpty()) {
        fail(error);
        return;
    }
    const auto result = documents::renamePath(owner->root, path, name);
    if (!result.changed) {
        if (!result.error.isEmpty())
            fail(result.error);
        return;
    }
    applyPathChange(path, result.path);
    console->refreshLocalChanges();
    updateMode();
    scan(true);
    if (!result.error.isEmpty())
        fail(result.error);
}

void ProjectWindow::moveProjectFiles(const QStringList &paths, const QString &folder) {
    if (!ws || paths.isEmpty())
        return;
    for (const auto &path : paths) {
        const auto name = QFileInfo(path).fileName();
        const auto dest = folder.isEmpty() ? name : folder + "/" + name;
        if (path == dest)
            continue;
        auto error = preparePathChange(path, dest);
        if (error.isEmpty() && QFileInfo::exists(draftFile(ws->root, dest)))
            error = "目标位置已有未恢复的草稿。";
        if (!error.isEmpty()) {
            dialogui::notice(this, "移动文件", error + "\n" + dest);
            return;
        }
    }
    const auto result = documents::moveFiles(ws->root, paths, folder);
    for (auto it = result.moved.cbegin(); it != result.moved.cend(); ++it)
        applyPathChange(it.key(), it.value());
    if (!result.moved.isEmpty()) {
        console->refreshLocalChanges();
        updateMode();
        scan(true);
    }
    if (!result.error.isEmpty())
        dialogui::notice(this, "移动文件", result.error);
}

QString ProjectWindow::preparePathChange(const QString &path, const QString &planned) {
    auto affected = [&](const QString &value) { return value == path || value.startsWith(path + "/"); };
    for (auto it = docs.cbegin(); it != docs.cend(); ++it) {
        if (!affected(it->path) && (it->path == planned || it->path.startsWith(planned + "/"))) {
            return "目标名称已有打开的文件，请先关闭该文件再重试。";
        }
        if (affected(it->path)) {
            const auto next = documents::renamedPath(it->path, path, planned);
            if (next != it->path && QFileInfo::exists(draftFile(ws->root, next))) {
                return "目标名称已有未恢复的草稿，请先恢复或清理该草稿后重试。";
            }
        }
        if (affected(it->path) && it.key()->code->isModified() &&
            !storeDraft(draftFile(ws->root, it->path), {it->disk, it.key()->code->text()})) {
            return "无法保存草稿恢复副本，未更改文件路径。";
        }
    }
    return {};
}

void ProjectWindow::applyPathChange(const QString &path, const QString &destination) {
    const QFileInfo source(QDir(ws->root).filePath(path));
    for (auto window : findChildren<QWidget *>()) {
        if (!window->isWindow() || window->windowFilePath().isEmpty())
            continue;
        const auto next = documents::renamedPath(window->windowFilePath(), source.absoluteFilePath(),
                                                 QDir(ws->root).filePath(destination));
        if (next != window->windowFilePath()) {
            window->setWindowFilePath(next);
            window->setWindowTitle(QDir(ws->root).relativeFilePath(next));
        }
    }
    ++pathRevision;
    runController->renamed(source.absoluteFilePath(), QDir(ws->root).filePath(destination));
    codeNavigation->renamed(source.absoluteFilePath(), QDir(ws->root).filePath(destination));
    renameOpenDocuments(path, destination);
    for (const auto &watched : watcher.files() + watcher.directories()) {
        const auto next = documents::renamedPath(watched, source.absoluteFilePath(),
                                                 QDir(ws->root).filePath(destination));
        if (next != watched) {
            watcher.removePath(watched);
            watcher.addPath(next);
        }
    }
    fileTree->renameTreeItems(path, destination);
    if (contextPath)
        *contextPath = destination;
    if (snapshot.gitRepository) {
        QDir repo(ws->root);
        while (!QFileInfo::exists(repo.filePath(".git")) && !repo.isRoot())
            repo.cdUp();
        if (QFileInfo::exists(repo.filePath(".git"))) {
            const auto error =
                changelists::Store::acquire(repo.path())
                    ->renamedPaths(repo.relativeFilePath(source.absoluteFilePath()),
                                   repo.relativeFilePath(QDir(ws->root).filePath(destination)));
            if (!error.isEmpty())
                message("路径已更新，更新改动分类失败：" + error, systemmessages::State::Error);
        }
    }
}

void ProjectWindow::renameOpenDocuments(const QString &path, const QString &destination) {
    for (auto it = docs.begin(); it != docs.end(); ++it) {
        if (it->path != path && !it->path.startsWith(path + "/"))
            continue;
        auto editor = it.key();
        const auto oldPath = it->path;
        console->clearFileHistory(oldPath);
        it->path = documents::renamedPath(oldPath, path, destination);
        if (it->blame) {
            it->blame->action->setChecked(false);
            it->blame->refresh(ws->root, it->path);
        }
        ++it->reloadRequest;
        ++it->baselineRequest;
        editor->clearBaseline();
        editor->setFilePath(QDir(ws->root).filePath(it->path));
        const int index = tabs->indexOf(editor);
        tabs->setTabText(index, QFileInfo(it->path).fileName() + (editor->code->isModified() ? " •" : ""));
        tabs->setTabIcon(index, projectIcon(it->path, false));
        tabs->setTabToolTip(index, it->path);
        const auto oldDraft = draftFile(ws->root, oldPath);
        if (!editor->code->isModified() ||
            storeDraft(draftFile(ws->root, it->path), {it->disk, editor->code->text()}))
            QFile::remove(oldDraft);
        else
            message("重命名已完成，但新路径的草稿副本写入失败；原副本仍保留：" + oldDraft,
                    systemmessages::State::Error);
        baseline(editor);
    }
}
