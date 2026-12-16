// SPDX-License-Identifier: GPL-3.0-only
#include "changelists.h"
#include "layoutstate.h"
#include "projectwindow_p.h"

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
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    auto label = new QLabel("新名称：");
    layout->addWidget(label);
    auto input = new QLineEdit(source.fileName());
    input->setObjectName("renameProjectName");
    input->setMinimumHeight(32);
    label->setBuddy(input);
    layout->addWidget(input);
    layout->addStretch();
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    auto confirm = buttons->button(QDialogButtonBox::Ok);
    confirm->setText("确认");
    confirm->setProperty("primary", true);
    confirm->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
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
    auto affected = [&](const QString &value) { return value == path || value.startsWith(path + "/"); };
    auto fail = [&](const QString &error) {
        message(error, systemmessages::State::Error);
        QMessageBox::warning(this, "重命名", error);
    };
    for (auto it = docs.cbegin(); it != docs.cend(); ++it) {
        if (!affected(it->path) && (it->path == planned || it->path.startsWith(planned + "/"))) {
            fail("目标名称已有打开的文件，请先关闭该文件再重试。");
            return;
        }
        if (affected(it->path)) {
            const auto next = documents::renamedPath(it->path, path, planned);
            if (next != it->path && QFileInfo::exists(draftFile(owner->root, next))) {
                fail("目标名称已有未恢复的草稿，请先恢复或清理该草稿后重试。");
                return;
            }
        }
        if (affected(it->path) && it.key()->code->isModified() &&
            !storeDraft(draftFile(owner->root, it->path), {it->disk, it.key()->code->text()})) {
            fail("无法保存草稿恢复副本，未执行重命名。");
            return;
        }
    }
    const auto result = documents::renamePath(owner->root, path, name);
    if (!result.changed) {
        if (!result.error.isEmpty())
            fail(result.error);
        return;
    }
    for (auto window : findChildren<QWidget *>()) {
        if (!window->isWindow() || window->windowFilePath().isEmpty())
            continue;
        const auto next = documents::renamedPath(window->windowFilePath(), source.absoluteFilePath(),
                                                 QDir(owner->root).filePath(result.path));
        if (next != window->windowFilePath()) {
            window->setWindowFilePath(next);
            window->setWindowTitle(QDir(owner->root).relativeFilePath(next));
        }
    }
    ++pathRevision;
    ++treeGeneration;
    runController->renamed(source.absoluteFilePath(), QDir(owner->root).filePath(result.path));
    codeNavigation->renamed(source.absoluteFilePath(), QDir(owner->root).filePath(result.path));
    layoutstate::renamedTreePaths(treeState, path, result.path);
    renameOpenDocuments(path, result.path);
    for (const auto &watched : watcher.files() + watcher.directories()) {
        const auto next = documents::renamedPath(watched, source.absoluteFilePath(),
                                                 QDir(owner->root).filePath(result.path));
        if (next != watched) {
            watcher.removePath(watched);
            watcher.addPath(next);
        }
    }
    renameTreeItems(path, result.path);
    if (contextPath)
        *contextPath = result.path;
    if (snapshot.gitRepository) {
        QDir repo(owner->root);
        while (!QFileInfo::exists(repo.filePath(".git")) && !repo.isRoot())
            repo.cdUp();
        if (QFileInfo::exists(repo.filePath(".git"))) {
            const auto error =
                changelists::Store::acquire(repo.path())
                    ->renamedPaths(repo.relativeFilePath(source.absoluteFilePath()),
                                   repo.relativeFilePath(QDir(owner->root).filePath(result.path)));
            if (!error.isEmpty())
                message("重命名已完成，更新改动分类失败：" + error, systemmessages::State::Error);
        }
    }
    console->refreshLocalChanges();
    updateMode();
    scan(true);
    if (!result.error.isEmpty())
        fail(result.error);
}

void ProjectWindow::renameOpenDocuments(const QString &path, const QString &destination) {
    for (auto it = docs.begin(); it != docs.end(); ++it) {
        if (it->path != path && !it->path.startsWith(path + "/"))
            continue;
        auto editor = it.key();
        const auto oldPath = it->path;
        it->path = documents::renamedPath(oldPath, path, destination);
        ++reloadRequests[editor];
        ++baselineRequests[editor];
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

void ProjectWindow::renameTreeItems(const QString &path, const QString &destination) {
    QHash<QString, QByteArray> colors;
    for (auto it = pendingSavedColors.cbegin(); it != pendingSavedColors.cend(); ++it)
        colors.insert(documents::renamedPath(it.key(), path, destination), it.value());
    pendingSavedColors = std::move(colors);
    QHash<QString, QTreeWidgetItem *> nodes;
    for (auto it = treeNodes.cbegin(); it != treeNodes.cend(); ++it) {
        const auto next = documents::renamedPath(it.key(), path, destination);
        auto item = it.value();
        if (next != it.key()) {
            item->setData(0, Qt::UserRole + 1, next);
            if (item->data(0, Qt::UserRole).isValid())
                item->setData(0, Qt::UserRole, next);
            item->setText(0, QFileInfo(next).fileName());
            item->setToolTip(0, QDir(ws->root).filePath(next));
        }
        nodes.insert(next, item);
    }
    treeNodes = std::move(nodes);
}
