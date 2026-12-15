# Simple IDE 交付与构建

当前开发版本：**0.1.65**。这是持续自用验证的桌面应用；实现边界见 [技术架构](ARCHITECTURE.md)，产品行为见 [概要设计](DESIGN.md)。最新版本号以 CMakeLists.txt 为准。

## 当前状态

| 能力 | 已有实现与验证 | 尚需验收或后续扩展 |
|---|---|---|
| 项目与代码审阅 | 多项目标签、最近项目、活动项目恢复；文件树颜色、展开状态记忆、Git HEAD/手动快照、旧文浮层和内容对比 | 更大真实项目及长时间连续使用验证 |
| 修改历史与草稿 | 72 小时观察记录、固定版本比较、编码和原子保存、外部变化冲突时保留草稿 | 极端磁盘压力及恢复流程的实机回放 |
| Git | add 预览、选择文件 commit、分支管理、可选择分支的 push、Git Log、进度和系统消息 | 更多远程认证环境及复杂仓库场景 |
| 运行与调试 | 多种运行类型、npm/Python/Shell 源码运行入口、配置自动保留、同标签 Stop→Start 重启；Python/debugpy、Node/js-debug、可执行文件 DAP | 浏览器调试、Attach 和远程目标 |
| 交互终端 | 原生 PTY/ConPTY 与 libvterm；macOS 已验证 Ctrl+C、方向键、中文、备用屏幕、尺寸变化及进程清理 | Windows ConPTY 原生交互验收、更多交互程序兼容性 |
| 阅读与布局 | Markdown 编辑/预览/对比、原生阅读排版；双击标签最大化；工具面板像素尺寸与内容对比比例分别记忆；主窗口大小位置恢复 | Markdown 代码块语法着色、引用装饰线及大图自适应 |
| 语言与扩展 | 内置高亮、命令插件、语言包及第三方启动类型；JSON 契约与示例 | 完整 TextMate 兼容、LSP 补全、自定义预览器 |
| 代码导航 | C/C++、Python、JS/TS/Vue 定义/类型定位，Vue 模板组件、项目别名、Cmd/Ctrl 点击与前进/返回 | 其余语言的默认语义服务按 NAVIGATION.md 分批接入 |
| 安装与分发 | Apple Silicon 应用与 DMG 本地打包、签名检查；Windows x64 手动构建工作流和安装器配方 | Windows 原生构建/安装/升级、干净 macOS 安装、正式签名与公证 |

0.1.49 macOS Release 全量回归 **49/49 通过**；相关启动扩展、源码图标及脚本执行测试的 ASan/UBSan 检查通过，原生窗口检查包括排版、滚动与启动入口交互。sanitizer 使用立即失败设置，Qt 环境关闭 leak detection，不能据此宣称无泄漏。macOS 检查不替代 Windows 原生验收。

## macOS 本地构建与启动

需要 Xcode Command Line Tools，以及 C11/C++20 编译器、CMake、Qt 6 Widgets/Concurrent/Network、QScintilla for Qt 6、SQLite 和 Git。使用当前 Homebrew 配方：

```sh
brew install qtbase qscintilla2 cmake
./packaging/macos/bundle.sh
./tools/open-latest.sh
```

`bundle.sh` 配置 Release、构建并将 Qt、QScintilla、调试适配器及许可证放入应用包。当前产物文件名沿用 `dist/Sample IDE.app`；也可在 Finder 中双击。`open-latest.sh` 先请求旧实例正常退出，保留保存和停止确认，再打开该应用。脚本仅在应用包不存在时自动构建；更新代码后应先重新运行 `bundle.sh`。

首次配置 CMake 会下载并校验固定版本的 js-debug 适配器，后续复用构建缓存；Node、包管理器及其他语言运行时沿用本机环境。离线准备方法见 [启动类型扩展](LAUNCH_PROVIDERS.md)。libvterm 随仓库提供，无需另行安装。

需要 DMG 时，在应用打包完成后执行：

```sh
hdiutil create -ov -format UDZO -volname 'Simple IDE' \
  -srcfolder 'dist/Sample IDE.app' dist/Sample-IDE-macOS-arm64.dmg
hdiutil verify dist/Sample-IDE-macOS-arm64.dmg
```

本地打包采用 ad-hoc 签名并校验；尚未完成正式 Developer ID 签名与公证。

## 回归检查

```sh
./tools/check.sh
IDE_BENCHMARK=1 ./tools/check.sh
```

第一条执行架构依赖检查、Release 构建及全部 CTest；第二条额外运行 1000、10000、30000 文件基准。若 Qt 尚未被 CMake 找到，可先用 `bundle.sh` 完成配置。心跳间隔不是输入延迟或 FPS，性能比较须保持平台、构建配置及工作负载一致。

验证要包含真实项目中的保存冲突、连续外部写入、目录增删、双向滚动、布局冷启动、运行/调试停止与重启、终端交互及大批量日志。可能丢失用户修改、无法清理进程或导致安装后不能启动的问题应先处理。

## Windows 与正式发布

[Windows 工作流](.github/workflows/windows.yml) 仅通过 GitHub Actions 的手动入口触发，commit/push 不会自动运行。工作流安装 UCRT64 的 Qt、QScintilla、SQLite 和工具链，执行构建与测试，再使用 Inno Setup 生成 x64 EXE；版本来自 CMake。

当前没有 Windows 原生构建和安装验收证据，因此不能标记为已完成双平台发布。发布前须补齐 Windows 实机安装/升级/终端检查、干净 macOS 安装，以及正式签名、公证和许可证核对。GPL-3.0-only 源码、构建步骤与相应第三方许可证应与发布版本对应。

0.1.50 调整 Run 正文输入和工具栏搜索：相关运行、调试、重启、源码入口与链接回归 6/6 通过；控制台交互与链接测试的 ASan/UBSan 检查通过。输入草稿随输出刷新保留，历史日志不可编辑；原生窗口验证输入法与工具栏布局。

0.1.51 修复通过 Shell 启动 Python 服务时启动信息被管道缓冲的问题：内置启动类型传递 Python 无缓冲环境默认值，保留显式覆盖。相关 6/6 回归通过，新增测试确认服务仍在运行时，Run 正文已收到启动信息。

0.1.52 修复直接运行 Python 包内入口时缺少项目导入路径的问题：保留已有 PYTHONPATH，补充项目及普通包根目录，并与 Debug 的目标环境保持一致。相关 6/6 回归通过，含自定义工作目录、额外导入路径、src 包入口 Run 与真实断点 Debug；实际 wiki-star/server.py --help 导入验证通过，未启动项目服务。

0.1.53 集中编辑器语法配色，增加淡缩进线与 C/C++ 可见区域函数提示，保持旧代码灰化与字体设置一致。相关 7/7 回归及新增装饰测试的 ASan/UBSan 检查通过；同一 commitguard.cpp 的 macOS 原生窗口截图已检查。函数提示属于语法层阅读辅助，不是完整语义分析。

0.1.54 内置 Vue 混合语法包并扩展语言包的 embeddedGrammars / contentName 契约。全量 macOS Release 回归 51/51 通过，Vue 与增量语法测试的 ASan/UBSan 检查通过，Vue 原生窗口及旧代码高亮已验证。实现为轻量语法高亮，完整 Vue 语言服务与预处理器编译不在本次范围。

0.1.55 统一扩展管理入口，覆盖内置语言支持与本地语言/命令/运行扩展的来源、版本、错误、生效匹配、启停、重载及移除注册。全量 macOS Release 回归 52/52 通过；管理生命周期 ASan/UBSan 检查通过，原生管理窗口已检查。禁用/移除优先于失败回退，旧目录配置保持兼容，磁盘源文件不被删除。

0.1.56 交付代码导航第一阶段：统一修饰键点击、定义/类型定位、多目标选择、前进/返回、服务设置及外部依赖只读预览。macOS 全量回归 55/55 通过，包含真实 clangd/Pyright 的跨文件、未保存正文和外部依赖变化验证；真实导航流程的 ASan/UBSan 检查通过，原生设置界面与鼠标交互已检查。本机 Python 服务已独立安装配置，未进入项目依赖或应用包。其他内置语言按 NAVIGATION.md 分期，未列为已完成。

0.1.57 优化导航响应：当前文件后台准备，悬停/点击合并请求，短期复用最近目标；正文及依赖变化使缓存失效，正常跳转不再写入系统消息。

本版全量回归 55/55、真实 clangd/Pyright 的 ASan/UBSan 和 macOS 原生交互检查通过。当前项目 commitguard.cpp（Qt 依赖）冷启动首次定位约 1532 ms，准备后再次协议查询低于 1 ms；测试中的最近目标缓存命中同步完成、无额外请求。小型跨文件夹具 C++/Python 暖查询约 23–30 ms；这些是本机样本，不是所有项目的延迟保证。

0.1.58 完善修饰键悬停反馈：已解析目标显示蓝色文字、下划线及手形光标，松键、移出或切换窗口后恢复语法配色；覆盖先按键后移入、先定位后按键，以及异步查到后点击不重复请求。

0.1.59 将 Command/Ctrl 悬停样式与解析结果解耦：文字立即变蓝并加下划线，未知语言也有同样反馈；后台预取仍保留，点击再按实际结果定位。

0.1.60 接入 JS/TS/Vue，共用 TypeScript Language Server 与官方 Vue 插件，覆盖脚本、模板组件、类型、混合草稿以及配置和 Vite 静态别名。语言工具已安装在本机独立用户目录，不进入项目依赖或应用包；本机 Node 使用绝对路径配置，避免 GUI 启动时 PATH 缺少 nvm 的问题。现有 frontend 项目只读实测：useStore 定义与 @/i18n 导入均正确，冷启动约 1853 ms，下一次定位约 1 ms，不代表所有项目的响应保证。

本版完整回归 58/58 通过；C/C++、Python 和 Web 导航的 ASan/UBSan 检查 6/6 通过，macOS 原生混合草稿跳转与设置界面已验证。同时修复应用级悬停监听在编辑器派生类型销毁后仍访问其接口的问题。Windows 共享实现，原生安装与服务实测仍待 Windows 环境验证。

0.1.61 增加本地 Changelist 分类：Local Changes 管理默认分类和文件归属，Commit 优先默认分类并按当前分类展示/勾选，支持手动切换。分类按 worktree 保存在本机，保留其他分类的未提交修改和暂存边界，不向项目添加元数据。

本版全量回归 60/60、分类/提交/共享文件模型的 ASan/UBSan 检查 5/5 通过，原生 Local Changes 与 Commit 界面已检查。测试覆盖默认分类优先、分类切换后勾选保留、跨重启归属、损坏记录保护、仓库子目录、普通提交与部分暂存提交的隔离，以及原有 Commit/Push/Pull 流程。

0.1.62 将左侧 Git 入口改为直接打开/收起统一视图，固定 Local Changes / Log 两个不可关闭标签，并按项目恢复上次选中的 Git 标签；显式菜单/快捷键仍可直接选择某个标签。

本版全量回归 61/61、Git 视图/运行会话/分类提交的 ASan/UBSan 检查 4/4 通过，macOS 原生界面已检查。覆盖固定标签的关闭保护、隐藏后恢复、视图重建后的项目级选择、显式打开某个标签，以及普通输出标签可关闭。

0.1.63 增加 Local Changes 文件拖放分类，支持多选、空/收起分类，放下后展开并保持文件选择。拖放修改本地分类，不改文件内容、磁盘路径或 Git index。

本版完整回归 62/62、拖放/分类提交/共享文件模型的 ASan/UBSan 检查 3/3 通过，macOS 原生拖入、悬停和放下事件已验证。覆盖单选、多选、空/收起分类、放下后展开并恢复选择，以及拒绝外部文件和无效位置，且磁盘内容与 Git index 保持不变。

0.1.64 扩大分类拖放命中区域，拖到标题、子文件及分类空白区域都会定位到对应分类；以蓝色细边框和淡背景高亮标题，放下按已高亮分类处理。

本版完整回归 62/62、拖放/分类提交/共享文件模型的 ASan/UBSan 检查 3/3 通过。原生测试覆盖鼠标停在子文件上时标题仍有蓝色边框，并可直接放下到该分类；标题高亮使用共享主题色。

0.1.65 将删除本地分支对话框的操作按钮文案改为“确认”。
