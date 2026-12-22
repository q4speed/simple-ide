// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "projectwindow_p.h"

void ProjectWindow::rememberFileAction(FileAction action) {
    if (action.paths.isEmpty()) return;
    if (!fileRedo.isEmpty()) {
        fileRedo.clear();
        // Closing a context menu clears the status tip, so publish after it closes.
        QTimer::singleShot(0, this, [this, owner = ws] {
            if (owner == ws)
                statusBar()->showMessage("文件树有新操作，之前撤销的操作已无法重做。", 5000);
        });
    }
    fileUndo.append(std::move(action));
    if (fileUndo.size() > 30)
        fileUndo.removeFirst();
}

void ProjectWindow::deleteProjectFile(const QString &path) {
    const auto paths = selectedProjectPaths(path);
    if (!paths.isEmpty())
        rememberFileAction(removeProjectItems(paths, Removal::Delete));
}

ProjectWindow::FileAction ProjectWindow::removeProjectItems(const QStringList &paths, Removal mode,
                                                             const QMap<QString, QByteArray> &expected) {
    const bool undoPaste = mode == Removal::UndoPaste;
    FileAction restore{FileAction::Restore, {}};
    const auto owner = ws;
    const auto revision = pathRevision;
    const QDir root(owner->root);
    const QString title = undoPaste ? "撤销" : mode == Removal::RedoDelete ? "重做" : "删除文件";
    auto dirty = [&] {
        for (auto it = docs.cbegin(); it != docs.cend(); ++it)
            for (const auto &path : paths)
                if ((it->path == path || it->path.startsWith(path + "/")) && it.key()->code->isModified())
                    return it->path;
        return QString{};
    };
    if (const auto draft = dirty(); !draft.isEmpty()) {
        dialogui::notice(this, title, "文件有未保存的更改，请先保存或关闭该标签页。\n" + draft);
        return restore;
    }
    if (!undoPaste) {
        QString question = paths.size() == 1 ? "确认删除“" + paths.first() + "”吗？"
                                             : QString("确认删除选中的 %1 项吗？").arg(paths.size());
#ifdef Q_OS_MACOS
        QString effect = "所选项及文件夹内的全部内容将移到废纸篓。";
#else
        QString effect = "所选项及文件夹内的全部内容将移到回收站。";
#endif
        if (paths.size() > 1) {
            effect += "\n" + paths.mid(0, 6).join("\n");
            if (paths.size() > 6) effect += "\n…";
        }
        dialogui::Prompt box(this, title, question, effect);
        box.setObjectName("deleteProjectFileDialog");
        if (paths.size() > 6)
            box.setDetailedText(paths.join("\n"));
        if (!box.confirmed() || ws != owner || revision != pathRevision || !dirty().isEmpty())
            return restore;
    }

    // Qt does not provide a portable way to restore a trashed item. Keep private
    // session snapshots, one directory per item so equal basenames never collide.
    restore.backup = std::make_shared<QTemporaryDir>();
    const auto store = restore.backup->path();
    if (!restore.backup->isValid()) {
        dialogui::notice(this, title, "无法创建撤销副本，未删除任何内容。");
        return restore;
    }
    auto snapshot = background::wait(this, "正在准备撤销副本…", [root, paths, store, expected, mode](auto cancel) {
        documents::CopyResult result;
        for (const auto &path : paths) {
            const auto folder = QString::number(result.copied.size());
            if (!QDir(store).mkdir(folder)) {
                result.error = "无法创建撤销副本。";
                break;
            }
            const auto copy = documents::copyPaths(store, {root.filePath(path)}, folder, cancel.get(), false);
            if (!copy.error.isEmpty()) {
                result.error = copy.error;
                break;
            }
            if (mode != Removal::Delete && copy.fingerprints.value(copy.copied.first()) != expected.value(path)) {
                result.error = "文件或文件夹内容已变化，无法继续操作。\n" + path;
                break;
            }
            result.copied.append(copy.copied);
        }
        return result;
    });
    if (owner != ws || revision != pathRevision || !dirty().isEmpty()) return restore;
    if (!snapshot.error.isEmpty()) {
        dialogui::notice(this, title, snapshot.error + "\n未删除任何内容。");
        return restore;
    }
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const auto &path = paths.at(i);
        const auto error = documents::trashItem(owner->root, path);
        if (!error.isEmpty()) {
            dialogui::notice(this, title, error + "\n" + path);
            break;
        }
        restore.paths.insert(path, QDir(store).filePath(snapshot.copied.at(i)));
        ++pathRevision;
        fileTree->removeFile(path);
        for (auto editor : docs.keys()) {
            const auto file = docs.value(editor).path;
            if (file == path || file.startsWith(path + "/"))
                static_cast<EditorTabs *>(tabs)->closePage(editor);
        }
        const auto absolute = root.filePath(path);
        for (auto window : findChildren<QWidget *>())
            if (window->isWindow() && (window->windowFilePath() == absolute ||
                                       window->windowFilePath().startsWith(absolute + "/")))
                window->close();
    }
    if (!restore.paths.isEmpty()) {
        console->refreshLocalChanges();
        scan(true);
    }
    return restore;
}

void ProjectWindow::replayFileAction(bool redo) {
    auto &from = redo ? fileRedo : fileUndo;
    auto &to = redo ? fileUndo : fileRedo;
    if (!ws) return;
    const QString title = redo ? "重做" : "撤销";
    if (from.isEmpty()) {
        statusBar()->showMessage("当前没有可" + title + "的文件树操作。", 3500);
        return;
    }
    const auto owner = ws;
    const auto action = from.last();
    FileAction inverse{action.kind, {}};
    if (action.kind != FileAction::Restore) {
        for (const auto &path : action.paths.keys()) {
            if (!QFileInfo::exists(QDir(owner->root).filePath(path))) {
                dialogui::notice(this, title, "文件树已变化，无法继续操作。\n" + path);
                return;
            }
        }
    }
    QString error;
    QStringList completed;
    if (action.kind == FileAction::Remove) {
        inverse = removeProjectItems(action.paths.keys(), redo ? Removal::RedoDelete : Removal::UndoPaste,
                                     action.fingerprints);
        completed = inverse.paths.keys();
    } else if (action.kind == FileAction::Restore) {
        inverse.kind = FileAction::Remove;
        const QDir root(ws->root);
        for (const auto &path : action.paths.keys()) {
            const QFileInfo target(root.filePath(path));
            if (target.exists() || target.isSymLink() || !target.dir().exists()) {
                dialogui::notice(this, title, "原位置已被占用或父目录不存在，未覆盖任何内容。\n" + path);
                return;
            }
        }
        QScopedValueRollback<bool> busy(copyingFiles, true);
        const auto result = background::wait(this, "正在恢复文件…", [root, action](auto cancel) {
            documents::CopyResult restored;
            for (auto it = action.paths.cbegin(); it != action.paths.cend(); ++it) {
                const auto parent = QFileInfo(it.key()).path();
                auto copy = documents::copyPaths(root.path(), {it.value()}, parent == "." ? QString{} : parent,
                                                 cancel.get(), false);
                restored.copied.append(copy.copied);
                restored.fingerprints.insert(copy.fingerprints);
                if (!copy.error.isEmpty()) {
                    restored.error = copy.error;
                    break;
                }
            }
            return restored;
        });
        if (ws != owner) return;
        error = result.error;
        completed = result.copied;
        inverse.fingerprints = result.fingerprints;
        for (const auto &path : completed) {
            ++pathRevision;
            inverse.paths.insert(path, {});
            const auto parent = QFileInfo(path).path();
            fileTree->revealFolder(parent == "." ? QString{} : parent);
        }
    } else {
        for (auto it = action.paths.cbegin(); it != action.paths.cend(); ++it) {
            error = preparePathChange(it.key(), it.value());
            if (error.isEmpty() && QFileInfo::exists(draftFile(ws->root, it.value())))
                error = "目标位置已有未恢复的草稿。";
            if (!error.isEmpty()) {
                dialogui::notice(this, title, error);
                return;
            }
        }
        documents::MoveResult result;
        if (action.kind == FileAction::Rename) {
            const auto path = action.paths.firstKey();
            auto change = documents::renamePath(ws->root, path, QFileInfo(action.paths.first()).fileName());
            if (change.changed) result.moved.insert(path, change.path);
            result.error = change.error;
        } else {
            result = documents::relocateFiles(ws->root, action.paths);
        }
        error = result.error;
        for (auto it = result.moved.cbegin(); it != result.moved.cend(); ++it) {
            applyPathChange(it.key(), it.value());
            inverse.paths.insert(it.value(), it.key());
            completed << it.key();
        }
    }
    if (ws != owner) return;
    if (!completed.isEmpty()) {
        // On cancellation or a partial failure only advance the items actually changed.
        for (const auto &path : completed) {
            from.last().paths.remove(path);
            from.last().fingerprints.remove(path);
        }
        if (from.last().paths.isEmpty()) from.removeLast();
        to.append(std::move(inverse));
        if (action.kind != FileAction::Remove) {
            console->refreshLocalChanges();
            updateMode();
            scan(true);
        }
        message(title + QString(" · %1 项").arg(completed.size()));
    }
    if (!error.isEmpty()) dialogui::notice(this, title, error);
}
