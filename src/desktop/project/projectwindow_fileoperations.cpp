// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "changelists.h"
#include "projectwindow_p.h"
#include "blamegutter.h"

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
    rememberFileAction({FileAction::Rename, "重命名", {{result.path, path}}, {}});
    applyPathChange(path, result.path);
    console->refreshLocalChanges();
    updateMode();
    scan(true);
    if (!result.error.isEmpty())
        fail(result.error);
}

QStringList ProjectWindow::selectedProjectPaths(const QString &path) const {
    if (!ws || path.isEmpty()) return {};
    QStringList paths;
    const auto target = fileTree->node(path);
    if (target && target->isSelected()) {
        for (auto item : tree->selectedItems()) {
            if (!item->parent()) continue;
            bool included = false;
            for (auto parent = item->parent(); parent && parent->parent(); parent = parent->parent())
                if (parent->isSelected()) { included = true; break; }
            if (!included)
                paths << item->data(0, Qt::UserRole + 1).toString();
        }
    } else {
        paths << path;
    }
    return paths;
}

void ProjectWindow::copyProjectItems(const QString &path) {
    QList<QUrl> urls;
    for (const auto &relative : selectedProjectPaths(path))
        urls << QUrl::fromLocalFile(QDir(ws->root).filePath(relative));
    if (urls.isEmpty()) return;
    auto mime = new QMimeData;
    mime->setUrls(urls);
    QApplication::clipboard()->setMimeData(mime);
}

void ProjectWindow::pasteProjectItems(const QString &path) {
    const auto mime = QApplication::clipboard()->mimeData();
    if (!ws || !mime) return;
    QStringList files;
    for (const auto &url : mime->urls()) {
        if (!url.isLocalFile() || !url.host().isEmpty()) return;
        files << url.toLocalFile();
    }
    if (files.isEmpty()) return;
    const auto owner = ws;
    const auto folder = nodeFolder(path);
    documents::CopyResult result;
    {
        // The modal progress loop can dispatch scan timers while the temporary tree is incomplete.
        QScopedValueRollback<bool> busy(copyingFiles, true);
        result = background::wait(this, "正在复制文件和文件夹…", [root = owner->root, files, folder](auto cancel) {
            return documents::copyPaths(root, files, folder, cancel.get());
        });
    }
    if (owner != ws) return;
    if (!result.copied.isEmpty()) {
        FileAction undo{FileAction::Remove, "粘贴", {}, {}};
        for (const auto &item : result.copied)
            undo.paths.insert(item, {});
        rememberFileAction(std::move(undo));
        ++pathRevision;
        fileTree->revealFolder(folder);
        console->refreshLocalChanges();
        scan(true);
        message(result.copied.size() == 1 ? "已粘贴 " + result.copied.first()
                                         : QString("已粘贴 %1 项").arg(result.copied.size()));
    }
    if (!result.error.isEmpty())
        dialogui::notice(this, "粘贴", result.error);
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
        FileAction undo{FileAction::Move, "移动", {}, {}};
        for (auto it = result.moved.cbegin(); it != result.moved.cend(); ++it)
            undo.paths.insert(it.value(), it.key());
        rememberFileAction(std::move(undo));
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
