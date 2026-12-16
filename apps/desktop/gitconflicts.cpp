// SPDX-License-Identifier: GPL-3.0-only
#include "gitconflicts.h"
#include "backgroundwait.h"
#include "gitui.h"

void gitui::resolveConflicts(QWidget *parent, commitmodel::State state) {
    const auto root = state.repositoryRoot;
    auto read = [&] {
        return background::wait(
            parent, "正在核对 Git 状态…", [root](auto) { return commitmodel::readState(root); }, false);
    };
    const auto operation = state.operation;
    while (state.pending()) {
        const bool resolving = !state.conflicts.isEmpty();
        const auto command = state.operation + " --continue";
        QDialog dialog(parent);
        dialog.setObjectName("gitConflictDialog");
        dialog.setWindowTitle(resolving ? "Git · 标记冲突已解决" : "Git · " + command);
        dialog.resize(600, 420);
        auto layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);
        auto hint = new QLabel(
            resolving ? "请先编辑并保存文件。只勾选已解决的冲突，确认后将按磁盘内容执行 git add（包括删除）。"
                      : "将使用当前 Git 消息继续操作，包含以下全部暂存文件，不受 Changelist "
                        "限制。请核对后再继续。");
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto list = new QListWidget;
        layout->addWidget(list);
        for (const auto &path : resolving ? state.conflicts : state.stagedPaths) {
            auto item = new QListWidgetItem(path, list);
            if (resolving)
                item->setCheckState(Qt::Unchecked);
        }
        if (!list->count())
            list->addItem("（无已暂存文件）");
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        auto submit =
            buttons->addButton(resolving ? QString("标记为已解决") : command, QDialogButtonBox::ActionRole);
        submit->setObjectName("gitConflictSubmit");
        submit->setEnabled(!resolving);
        auto cancel = buttons->button(QDialogButtonBox::Cancel);
        cancel->setDefault(true);
        submit->setAutoDefault(false);
        QStringList selected;
        QObject::connect(list, &QListWidget::itemChanged, &dialog, [&] {
            selected.clear();
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->checkState() == Qt::Checked)
                    selected << list->item(i)->text();
            submit->setEnabled(!selected.isEmpty());
        });
        QObject::connect(submit, &QPushButton::clicked, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        auto fresh = read();
        if (!fresh.error.isEmpty() || state.head != fresh.head || state.branch != fresh.branch ||
            state.operation != fresh.operation || state.operationSnapshot != fresh.operationSnapshot ||
            state.conflicts != fresh.conflicts || state.stagedPaths != fresh.stagedPaths) {
            QMessageBox::warning(parent, "Git", "Git 状态已变化或读取失败，请重新打开 commit。");
            return;
        }
        if (!resolving) {
            QProcessEnvironment env;
            env.insert("GIT_EDITOR", "true");
            runOperation(parent, root, command, {state.operation, "--continue"}, env);
            return;
        }
        if (selected.isEmpty())
            return;
        QByteArray paths;
        for (const auto &path : selected)
            paths += path.toUtf8() + '\0';
        if (runOperation(parent, root, "add",
                         {"--literal-pathspecs", "add", "--pathspec-from-file=-", "--pathspec-file-nul"}, {},
                         paths)
                .code)
            return;
        state = read();
        if (!state.error.isEmpty() || state.operation != operation) {
            QMessageBox::warning(parent, "Git",
                                 state.error.isEmpty() ? "操作已变化，请重新打开 commit。" : state.error);
            return;
        }
    }
}
