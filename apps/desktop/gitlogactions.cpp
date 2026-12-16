// SPDX-License-Identifier: GPL-3.0-only
#include "gitlogactions.h"
#include "menuhelp.h"
#include "backgroundwait.h"
#include "gitactions.h"
#include "gitquery.h"
#include "historyactions.h"
#include "systemmessages.h"
namespace {
bool confirm(QWidget *parent, const QString &title, const QString &message, const QStringList &parents,
             int &mainline, QString *name = nullptr) {
    QDialog dialog(parent);
    dialog.setObjectName("gitLogActionConfirm");
    dialog.setWindowTitle(title);
    dialog.resize(540, 210);
    dialog.setMinimumWidth(480);
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    auto label = new QLabel(message);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);
    QLineEdit *nameInput = nullptr;
    if (name) {
        layout->addWidget(new QLabel("Branch name"));
        nameInput = new QLineEdit;
        nameInput->setObjectName("gitLogBranchName");
        nameInput->setMinimumHeight(32);
        layout->addWidget(nameInput);
    }
    QComboBox *choice = nullptr;
    if (parents.size() > 1) {
        layout->addWidget(new QLabel("Mainline parent"));
        choice = new QComboBox;
        choice->setObjectName("revertMainline");
        for (int i = 0; i < parents.size(); ++i)
            choice->addItem(QString("%1 · %2").arg(i + 1).arg(parents[i].left(12)));
        layout->addWidget(choice);
    }
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    auto ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText("确认");
    ok->setProperty("primary", true);
    ok->setObjectName("gitLogActionAccept");
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    if (name)
        *name = nameInput->text().trimmed();
    mainline = choice ? choice->currentIndex() + 1 : 0;
    return true;
}
void execute(QWidget *parent, QString root, QString oid, historyactions::Action action,
             const std::function<bool(QString)> &before, const std::function<void()> &changed) {
    const QString title = action == historyactions::Action::Undo             ? "Undo Commit"
                          : action == historyactions::Action::Revert         ? "Revert Commit"
                          : action == historyactions::Action::ContinueRevert ? "revert --continue"
                                                                             : "revert --abort";
    if (action != historyactions::Action::Undo && before && !before(title))
        return;
    const auto plan = background::wait(parent, "正在核对提交…", [=](auto token) {
        return historyactions::prepare(root, oid, action, token);
    });
    if (!plan.error.isEmpty()) {
        QMessageBox::information(parent, title, plan.error);
        return;
    }
    const auto text =
        action == historyactions::Action::Undo
            ? QString("确认撤销当前提交 %1？\n工作区文件和暂存内容会保留，分支返回父提交 %2。")
                  .arg(plan.oid.left(12), plan.parents.first().left(12))
        : action == historyactions::Action::Revert
            ? QString("确认 Revert 提交 %1？\n将创建新的反向提交，保留原提交历史。").arg(oid.left(12))
        : action == historyactions::Action::ContinueRevert
            ? "确认继续当前 Revert？请确保冲突已解决并 git add。"
            : "确认取消当前 Revert？本次 Revert 和冲突处理中的改动将被放弃。";
    int mainline = 0;
    if (!confirm(parent, title, text, action == historyactions::Action::Revert ? plan.parents : QStringList{},
                 mainline))
        return;
    bool ran = false;
    auto result = background::wait(
        parent, "正在执行 " + title + "…",
        [&, plan, mainline](auto) {
            return historyactions::execute(
                plan, mainline, [&](const auto &args, const auto &env, const auto &input) {
                    gitprocess::Result result;
                    QMetaObject::invokeMethod(
                        parent,
                        [&] {
                            ran = true;
                            result = gitui::runOperation(parent, root, title, args, env, input);
                        },
                        Qt::BlockingQueuedConnection);
                    return result;
                });
        },
        false);
    if (!result.error.isEmpty() && !ran) {
        systemmessages::center().publish("Git", title + " · 未执行", systemmessages::State::Warning,
                                         result.error, root);
        QMessageBox::information(parent, title, result.error);
    }
    if (changed)
        changed();
}
} // namespace
QMenu *gitlogui::contextMenu(QWidget *parent, const QString &root, const gitlog::Commit &commit,
                             const QString &head, bool reverting, std::function<bool(QString)> beforeChange,
                             std::function<void()> changed) {
    auto menu = new QMenu(parent);
    menu->setObjectName("gitLogContextMenu");
    menu->setToolTipsVisible(true);
    auto copy = menu->addAction("Copy Revision Number");
    copy->setObjectName("gitLogCopyRevision");
    QObject::connect(copy, &QAction::triggered, menu,
                     [oid = commit.oid] { QApplication::clipboard()->setText(oid); });
    menu->addSeparator();
    auto undo = menu->addAction("Undo Commit…");
    undo->setObjectName("gitLogUndoCommit");
    const bool canUndo = !reverting && commit.oid == head && !commit.parents.isEmpty() &&
                         commit.publication == gitlog::Publication::LocalOnly;
    undo->setEnabled(canUndo);
    undo->setToolTip(canUndo ? "撤销当前未 Push 的顶端提交，保留文件和暂存内容，可修改后重新提交"
                             : "仅支持当前 HEAD、具有父提交且未在已知远程分支中的提交");
    QObject::connect(undo, &QAction::triggered, menu, [=] {
        execute(parent, root, commit.oid, historyactions::Action::Undo, beforeChange, changed);
    });
    auto revert = menu->addAction("Revert Commit…");
    revert->setObjectName("gitLogRevertCommit");
    revert->setEnabled(!reverting);
    QObject::connect(revert, &QAction::triggered, menu, [=] {
        execute(parent, root, commit.oid, historyactions::Action::Revert, beforeChange, changed);
    });
    if (reverting) {
        for (auto action : {historyactions::Action::ContinueRevert, historyactions::Action::AbortRevert}) {
            auto item = menu->addAction(
                action == historyactions::Action::ContinueRevert ? "revert --continue…" : "revert --abort…");
            QObject::connect(item, &QAction::triggered, menu,
                             [=] { execute(parent, root, commit.oid, action, beforeChange, changed); });
        }
    }
    menu->addSeparator();
    auto branch = menu->addAction("New Branch…");
    branch->setObjectName("gitLogNewBranch");
    QObject::connect(branch, &QAction::triggered, menu, [=] {
        QString name;
        int unused = 0;
        if (!confirm(parent, "New Branch", "基于提交 " + commit.oid.left(12) + " 创建并切换分支。", {},
                     unused, &name))
            return;
        if (name.isEmpty() || name.startsWith('-') ||
            gitui::query(root, {"check-ref-format", "--branch", name}).code) {
            QMessageBox::information(parent, "New Branch", "请输入有效的 Branch name。");
            return;
        }
        if (beforeChange && !beforeChange("New Branch"))
            return;
        auto source =
            gitui::query(root, {"rev-parse", "--verify", "--end-of-options", commit.oid + "^{commit}"});
        if (source.code) {
            QMessageBox::information(parent, "New Branch", "来源提交已不存在，请刷新后重试。");
            return;
        }
        gitui::runOperation(parent, root, "switch -c " + name,
                            {"switch", "-c", name, "--no-track", source.text()});
        if (changed)
            changed();
    });
    menuhelp::prepare(menu);
    return menu;
}
