// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

// Shared descriptions for commands reused by main menus, context menus and popups.
namespace menuhelp {
inline QString label(QString text) {
    text = text.section('\t', 0, 0).remove('&').trimmed();
    if (text.endsWith("…"))
        text.chop(1);
    else if (text.endsWith("..."))
        text.chop(3);
    return text;
}
inline QString description(QAction *action) {
    static const QHash<QString, QString> commands{
        {"openProject", "选择项目目录并打开；已打开的项目会直接激活"},
        {"cloneRepo", "从 Git URL 克隆仓库到本地，并打开项目"},
        {"closeProject", "关闭当前项目；有未保存内容或运行任务时会先确认"},
        {"save", "将当前文件的编辑内容保存到磁盘"},
        {"closeTab", "关闭当前文件标签；有未保存内容时会先询问"},
        {"settings", "调整外观、编辑器、快捷键及 Git 等设置"},
        {"projectSearch", "在项目或指定目录的文件内容中查找"},
        {"find", "在当前文件中查找文本"},
        {"findNext", "跳到当前查找条件的下一个匹配位置"},
        {"replace", "在当前文件中查找并替换文本"},
        {"toggleComment", "为当前行或选中的多行添加注释，再按一次取消注释"},
        {"goToLine", "输入行号，跳到当前文件的指定行"},
        {"quickOpen", "按文件名快速查找并打开项目文件"},
        {"jsonViewer", "打开 JSON 查看器标签，可拖入文件、粘贴内容或打开本地文件"},
        {"toggleFiles", "显示或隐藏左侧项目文件树"},
        {"zoomIn", "增大界面和代码字号"},
        {"zoomOut", "减小界面和代码字号"},
        {"resetZoom", "将字号恢复为默认的 15 pt"},
        {"fontSize", "设置界面和代码字号"},
        {"recentChanges", "查看项目或所选文件的本地修改历史"},
        {"pull", "从当前分支的 upstream 拉取更新，并以快进方式更新本地分支"},
        {"commit", "选择要提交的文件并填写说明，生成本地提交；不会自动 Push"},
        {"push", "预览待推送提交，选择远程仓库和目标分支后 Push"},
        {"fetch", "同步远程分支，清理远端已删除的跟踪记录，保留本地分支和工作区"},
        {"branches", "查看本地和远程分支，并选择分支操作"},
        {"newBranch", "创建并切换到新分支"},
        {"stage", "先预览未跟踪的新文件，确认后执行 git add"},
        {"gitHistory", "查看提交历史、分支图及每次提交涉及的文件"},
        {"localChanges", "查看本地变更，按 Changelist 分类管理要提交的文件"},
        {"gitView", "打开 Git 工具区，并恢复上次使用的标签"},
        {"gitDiff", "查看当前内容相对于 Git HEAD 的差异"},
        {"copyRelativePath", "复制所选文件或目录相对于项目根目录的路径"},
        {"copyAbsolutePath", "复制所选文件或目录的完整磁盘路径"},
        {"revealDirectory", "在系统文件管理器中打开所选位置"},
        {"renamePath", "修改所选文件或目录的名称，同时更新已打开文件的路径"},
        {"run", "启动当前选择的运行配置"},
        {"debug", "用调试器启动当前配置，可使用断点和单步操作"},
        {"restart", "先停止当前会话，再在同一个标签中重新启动"},
        {"stop", "停止当前运行或调试会话"},
        {"terminal", "打开本地交互式终端，可直接输入 Shell 命令"},
        {"runConfigurations", "新增或修改运行和调试配置、参数、工作目录及环境变量"},
        {"breakpoint", "在当前代码行添加或移除调试断点"},
        {"maximizeEditor", "在应用内最大化编辑区；再次执行恢复原布局"},
        {"systemMessages", "查看后台操作的进度、结果和完整错误信息"},
        {"editor.SelectionUpperCase", "将选中的文本转换为大写字母"},
        {"editor.SelectionLowerCase", "将选中的文本转换为小写字母"},
        {"navigation.definition", "跳转到光标处符号的定义或引用文件"},
        {"navigation.typeDefinition", "跳转到光标处符号对应的类型定义"},
        {"navigation.back", "返回上一次代码跳转前的位置"},
        {"navigation.forward", "前进到刚才返回前的位置"},
        {"navigation.services", "配置各语言的代码导航服务"},
    };
    auto id = action->property("commandId").toString();
    if (commands.contains(id))
        return commands.value(id);
    auto text = label(action->text());
    static const QHash<QString, QString> labels{
        {"Copy Revision Number", "复制此提交的完整 Commit ID"},
        {"Undo Commit", "撤销当前未 Push 的顶端提交，保留文件和暂存内容，可修改后重新提交"},
        {"Revert Commit", "新增一条反向提交，抵消所选提交的修改；原提交记录保留，适合已 Push 的提交"},
        {"revert --continue", "标记已解决的冲突，核对暂存文件后继续 Revert"},
        {"revert --abort", "取消尚未完成的 Revert，恢复到操作前的状态"},
        {"New Branch", "从所选提交创建并切换到新分支"},
        {"switch", "切换到所选本地分支，更新工作区文件"},
        {"switch --track", "为所选远程分支创建本地跟踪分支，并切换过去"},
        {"New Changelist", "创建一个本地变更分类，用于分别组织和选择提交的文件"},
        {"Set as Default", "将此分类设为默认；新变更和提交界面优先使用此分类"},
        {"Rename", "修改此 Changelist 的名称，不重命名磁盘文件"},
        {"Delete Changelist", "删除此分类并将文件移到默认分类；不删除磁盘文件"},
        {"Move to Changelist", "将选中的变更移动到另一分类；不修改文件或 Git 暂存区"},
        {"commit and push", "先完成本地 Commit，成功后打开 Push 预览；失败时不会继续 Push"},
        {"Save as Run Configuration", "将此启动入口保存为可重复使用的运行配置"},
        {"打开", "在当前项目编辑区打开所选文件"},
        {"清理失效记录", "从最近项目中移除已经不存在的目录记录"},
        {"清空最近项目", "清空最近项目记录；不删除项目目录"},
        {"记录当前磁盘快照", "记录当前磁盘内容，作为后续比较的基线"},
        {"使用最近的快照", "将最近记录的磁盘快照作为比较基线"},
        {"使用 Git HEAD", "将当前 Git 提交的内容作为比较基线"},
        {"扩展管理", "查看、启用、禁用或移除已安装的扩展"},
        {"Copy", "将选中的文本复制到剪贴板"},
        {"Paste", "将剪贴板文本粘贴到当前位置"},
        {"Select All", "选中当前区域的全部文本"},
        {"Clear scrollback", "清空终端的滚动历史，不停止当前 Shell"},
        {"Git", "查看并执行提交、同步、分支及历史操作"},
        {"此文件的最近修改", "查看所选文件在本机保存的修改历史"},
        {"关闭其他", "保留当前文件标签，关闭其余文件标签"},
        {"全部关闭", "关闭所有文件标签；有未保存内容时会先询问"},
        {"关闭左侧", "关闭当前文件标签左侧的所有文件标签"},
        {"关闭右侧", "关闭当前文件标签右侧的所有文件标签"},
        {"关闭", "关闭当前文件标签；有未保存内容时会先询问"},
        {"关闭其他标签页", "保留当前文件标签，关闭其余文件标签"},
        {"关闭全部标签页", "关闭所有文件标签；有未保存内容时会先询问"},
        {"关闭未修改标签页", "关闭没有未保存修改的文件标签，保留正在编辑的文件"},
        {"关闭左侧标签页", "关闭当前文件标签左侧的所有文件标签"},
        {"关闭所有标签页", "关闭所有文件标签；有未保存内容时会先询问"},
        {"关闭右侧标签页", "关闭当前文件标签右侧的所有文件标签"},
    };
    if (labels.contains(text))
        return labels.value(text);
    if (text.startsWith("New Branch from '"))
        return "基于所选分支的提交创建并切换到新分支";
    if (text.startsWith("Run '"))
        return "运行此启动入口，并在工具区显示输出";
    if (text.startsWith("Debug '"))
        return "调试此启动入口；仅在对应类型支持调试时可用";
    return {};
}
inline void apply(QAction *action) {
    if (!action || action->isSeparator() || qobject_cast<QWidgetAction *>(action))
        return;
    // Preserve explicit explanations, including reasons why an action is disabled.
    if (action->toolTip().isEmpty() || label(action->toolTip()) == label(action->text()) ||
        action->toolTip() == action->property("generatedMenuHelp").toString()) {
        auto tip = description(action);
        if (!tip.isEmpty()) {
            action->setToolTip(tip);
            action->setStatusTip(tip);
            action->setProperty("generatedMenuHelp", tip);
        }
    }
}
inline void prepare(QMenu *menu) {
    menu->setToolTipsVisible(true);
    for (auto action : menu->actions())
        apply(action);
}
class Filter final : public QObject {
  public:
    using QObject::QObject;
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Show || event->type() == QEvent::ActionAdded)
            if (auto menu = qobject_cast<QMenu *>(object)) {
                prepare(menu);
                if (event->type() == QEvent::ActionAdded)
                    apply(static_cast<QActionEvent *>(event)->action());
            }
        return false;
    }
};
inline void install(QApplication &app) {
    if (app.findChild<QObject *>("menuHelpFilter"))
        return;
    auto filter = new Filter(&app);
    filter->setObjectName("menuHelpFilter");
    app.installEventFilter(filter);
}
} // namespace menuhelp
