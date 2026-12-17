// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "gitactions.h"
#include "gitquery.h"
#include "common/theme.h"
#include <QtConcurrent>
namespace {
void fit(QMenu *menu, int minimum = 320) {
    int width = minimum;
    for (auto action : menu->actions())
        if (action->isVisible() && !action->isSeparator()) {
            auto shortcut = action->shortcut().toString(QKeySequence::NativeText);
            width = qMax(width,
                         menu->fontMetrics().horizontalAdvance(action->text()) +
                             (shortcut.isEmpty() ? 0 : menu->fontMetrics().horizontalAdvance(shortcut) + 32) +
                             88);
        }
    menu->setMinimumWidth(qMin(width, qMax(120, menu->screen()->availableGeometry().width() - 32)));
    menu->setToolTipsVisible(true);
}
QString groupFor(const gitui::Branch &branch) { return "remote:" + branch.remoteName; }
} // namespace
GitBranchMenu::GitBranchMenu(QWidget *parent, QList<QAction *> items, std::function<bool()> before,
                             std::function<void()> after)
    : QMenu(parent), commands(items), beforeChange(std::move(before)), changed(std::move(after)) {
    setObjectName("gitBranchMenu");
    auto search = new QWidgetAction(this);
    auto box = new QWidget;
    auto layout = new QHBoxLayout(box);
    layout->setContentsMargins(8, 6, 8, 6);
    filter = new QLineEdit(box);
    filter->setObjectName("gitBranchFilter");
    filter->setPlaceholderText("Search branches");
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);
    search->setDefaultWidget(box);
    addAction(search);
    addSeparator();
    for (auto action : commands) {
        if (action->property("branchCreate").toBool())
            addSeparator();
        action->setShortcutVisibleInContextMenu(true);
        addAction(action);
    }
    addSeparator();
    fit(this, 440);
    connect(filter, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(this, &QMenu::aboutToShow, this, [this] {
        filter->clear();
        fit(this, 440);
        refresh();
    });
}
void GitBranchMenu::addGroup(const QString &id, const QString &label, int indent) {
    auto action = new QWidgetAction(this);
    action->setText(label);
    auto box = new QWidget;
    auto layout = new QHBoxLayout(box);
    layout->setContentsMargins(8 + indent, 0, 8, 0);
    auto button = new QToolButton(box);
    button->setText(label);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setObjectName("gitBranchGroup");
    button->setProperty("groupId", id);
    button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    button->setFixedHeight(qMax(30, fontMetrics().height() + 10));
    button->setStyleSheet("QToolButton { text-align:left; }");
    button->setArrowType(collapsed.contains(id) ? Qt::RightArrow : Qt::DownArrow);
    layout->addWidget(button, 0, Qt::AlignLeft);
    layout->addStretch();
    action->setDefaultWidget(box);
    addAction(action);
    dynamicActions << action;
    groups[id] = action;
    groupButtons[id] = button;
    connect(button, &QToolButton::clicked, this, [this, id] {
        if (collapsed.contains(id))
            collapsed.remove(id);
        else
            collapsed.insert(id);
        applyFilter();
    });
}
QMenu *GitBranchMenu::branchActions(const gitui::Branch &branch, const QString &directory) {
    auto menu = new QMenu(this);
    menu->setObjectName("gitBranchActions");
    menu->setProperty("branchRef", branch.ref);
    if (!branch.current) {
        auto action = menu->addAction(branch.remote ? "switch --track…" : "switch");
        action->setObjectName("gitSwitchBranch");
        connect(action, &QAction::triggered, this, [this, directory, branch] {
            if (directory == root && gitui::checkout(parentWidget(), directory, branch, beforeChange) &&
                changed)
                changed();
        });
    }
    auto create = menu->addAction("New Branch from '" + branch.name + "'…");
    create->setObjectName("gitNewBranchFrom");
    create->setEnabled(!branch.unborn);
    connect(create, &QAction::triggered, this, [this, directory, branch] {
        if (directory == root && gitui::createBranch(parentWidget(), directory, beforeChange, branch.ref) &&
            changed)
            changed();
    });
    if (branch.current && !branch.remote) {
        for (auto original : commands) {
            const auto id = original->property("commandId").toString();
            if (id != "pull" && id != "push")
                continue;
            auto action = menu->addAction(original->text());
            action->setEnabled(original->isEnabled());
            action->setProperty("commandId", id);
            connect(action, &QAction::triggered, this, [this, directory, branch, original] {
                if (directory != root)
                    return;
                if (gitui::query(directory, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text() !=
                    branch.name) {
                    dialogui::notice(parentWidget(), "Git", "当前分支已变化，请重新打开分支菜单。");
                    return;
                }
                original->trigger();
            });
        }
    }
    if (!branch.remote) {
        menu->addSeparator();
        auto remove = menu->addAction("Delete… (branch -d)");
        remove->setObjectName("gitDeleteBranchAction");
        remove->setEnabled(!branch.current && !branch.unborn);
        remove->setToolTip(branch.current ? "请先 switch 到其他分支。" : "删除本地分支；使用 branch -d。");
        connect(remove, &QAction::triggered, this, [this, directory, branch] {
            if (directory == root && gitui::deleteBranch(parentWidget(), directory, branch) && changed)
                changed();
        });
    }
    fit(menu);
    return menu;
}
void GitBranchMenu::refresh() {
    auto request = ++generation;
    const auto directory = root;
    for (auto action : dynamicActions) {
        removeAction(action);
        if (auto child = action->menu())
            delete child;
        else
            delete action;
    }
    dynamicActions.clear();
    rows.clear();
    groups.clear();
    groupButtons.clear();
    noMatches = nullptr;
    auto loading = addAction("正在读取…");
    loading->setEnabled(false);
    dynamicActions << loading;
    auto watcher = new QFutureWatcher<gitui::Branches>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, directory] {
        auto result = watcher->result();
        watcher->deleteLater();
        if (request != generation || directory != root)
            return;
        for (auto action : dynamicActions) {
            removeAction(action);
            delete action;
        }
        dynamicActions.clear();
        if (!result.error.isEmpty()) {
            auto error = addAction("读取失败");
            error->setToolTip(result.error);
            error->setEnabled(false);
            dynamicActions << error;
            return;
        }
        addGroup("Local", "Local");
        auto addBranch = [&](const gitui::Branch &branch, const QString &title) {
            auto child = branchActions(branch, directory);
            child->setTitle(title);
            auto action = addMenu(child);
            action->setToolTip(branch.ref);
            action->setCheckable(true);
            action->setChecked(branch.current);
            rows << Row{branch, action};
            dynamicActions << action;
        };
        for (const auto &branch : result.items)
            if (!branch.remote)
                addBranch(branch, "    " + branch.name + (branch.unborn ? "（尚无提交）" : QString{}) +
                                      (branch.upstream.isEmpty() ? QString{} : "    → " + branch.upstream));
        addGroup("Remote", "Remote");
        QMap<QString, QList<gitui::Branch>> remotes;
        for (const auto &branch : result.items)
            if (branch.remote)
                remotes[branch.remoteName] << branch;
        for (auto it = remotes.cbegin(); it != remotes.cend(); ++it) {
            addGroup("remote:" + it.key(), it.key(), 20);
            for (const auto &branch : it.value())
                addBranch(branch, "        " + branch.name.mid(it.key().size() + 1));
        }
        noMatches = addAction("暂无分支");
        noMatches->setEnabled(false);
        dynamicActions << noMatches;
        applyFilter();
        fit(this, 440);
        adjustSize();
    });
    watcher->setFuture(QtConcurrent::run(gitui::readBranches, directory));
}
void GitBranchMenu::applyFilter() {
    const auto text = filter->text().trimmed();
    const bool searching = !text.isEmpty();
    QSet<QString> matches;
    for (const auto &row : rows) {
        const auto &branch = row.branch;
        bool match = !searching || branch.name.contains(text, Qt::CaseInsensitive) ||
                     branch.upstream.contains(text, Qt::CaseInsensitive);
        const auto group = branch.remote ? QString("Remote") : QString("Local");
        if (match) {
            matches.insert(group);
            if (branch.remote)
                matches.insert(groupFor(branch));
        }
        row.action->setVisible(match &&
                               (searching || (!collapsed.contains(group) &&
                                              (!branch.remote || !collapsed.contains(groupFor(branch))))));
    }
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        bool visible = matches.contains(it.key());
        if (it.key().startsWith("remote:") && !searching && collapsed.contains("Remote"))
            visible = false;
        it.value()->setVisible(visible);
        groupButtons[it.key()]->setEnabled(!searching);
        groupButtons[it.key()]->setToolTip(searching ? "搜索时自动展开匹配分组"
                                                     : "展开 / 收起 " + it.value()->text());
        groupButtons[it.key()]->setArrowType(searching || !collapsed.contains(it.key()) ? Qt::DownArrow
                                                                                        : Qt::RightArrow);
    }
    if (noMatches) {
        noMatches->setText(searching ? "暂无匹配分支" : "暂无分支");
        noMatches->setVisible(matches.isEmpty());
    }
    fit(this, 440);
    if (isVisible())
        adjustSize();
}
