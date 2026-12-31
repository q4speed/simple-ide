# Simple IDE 技术架构

本文描述当前实现和开发约束。产品目标见 [DESIGN.md](DESIGN.md)，界面颜色与控件规则统一在 `theme.h`，Markdown 排版参数在 `markdownstyle.h`。语言包接口见 [语言包](LANGUAGE_PACKS.md)。

## 目录与开发入口

- `src/core` 按领域组织可独立测试的逻辑。核心模块不依赖桌面组件，构建定义在 `cmake/Core.cmake`。
- `src/desktop` 由 `main.cpp` 启动。项目窗口和文件树在 `project`，编辑器和 Markdown 排版在 `editor`，文本预览宿主和 JSON 界面在 `preview`，代码跳转在 `navigation`，Git 界面在 `git`。
- 运行配置与调试控制在 `run`，输出面板和会话标签在 `console`，终端控件在 `terminal`。设置页在 `settings`，布局状态在 `layout`，通用界面组件在 `common`。桌面构建定义在 `cmake/Desktop.cmake`。
- `tests` 按功能放置回归测试，公共辅助代码放在 `support`，固定样例放在 `fixtures`，独立驱动放在 `drivers`。测试目标在 `cmake/Tests.cmake` 注册。

根 `CMakeLists.txt` 负责依赖、应用入口与平台打包。新增模块时同步更新对应构建文件，并运行 `python3 tools/check-architecture.py` 检查依赖边界。

## 工程与依赖

产品是 C++20 / Qt 6 Widgets / QScintilla 原生桌面应用，macOS 和 Windows 共用核心和界面。自有实现使用 C++20，随源码构建的 libvterm 使用 C11。SQLite 随应用链接；项目运行、Git、调试适配器和命令插件在子进程中执行。第三方扩展使用版本化 JSON，不暴露内部 C++ / Qt ABI。许可证为 GPL-3.0-only。

| 目录 / CMake 目标 | 职责与依赖 |
|---|---|
| `src/core/launch` / `ide_launch` | 配置值、内置/外部启动类型、脚本位置识别及本地/项目存储。依赖 execution 与 Qt Core。 |
| `src/core/terminal` / `ide_terminal` | 原生 PTY/ConPTY 会话、输入背压和尺寸通知，依赖 execution 与 Qt Core（Linux 另链接系统 util）。 |
| `src/core/execution` / `ide_process` | 有界进程 I/O、取消、超时、进程组监督。仅 Qt Core；POSIX 进程组和 Windows Job Object 隐藏在实现内。 |
| `src/core/git` / `ide_git_core` | Git 执行、提交快照与引用事务保护。依赖 execution，不依赖控件。 |
| `src/core/documents` / `ide_documents` | UTF-8 编解码、原始字节、BOM/换行保留、有预期版本的原子保存。仅 Qt Core。 |
| `src/core/history` / `ide_history` | SQLite 连接、版本迁移、事件保留、快照事务。SQLite C API 仅在此实现中使用。 |
| `src/core/workspace` / `ide_workspace` | 串行目录扫描、磁盘版本、Git 状态、内存缓存和文件层级。依赖 history 和 Git Core。 |
| `src/core/review/filehierarchy.*` / `ide_file_tree` | 可取消的变更路径层级构建、排序和勾选聚合；仅 Qt Core。 |
| `src/core/review` / `ide_review`, `ide_comparison` | 目录状态算法、可取消行差异计算。差异不依赖 Workspace 或 SQLite。 |
| `src/core/languages` / `ide_languages` | 文件识别、语言注册、关键字组、自定义语法编译及逐行解析。仅 Qt Core。 |
| `src/core/extensions` / `ide_extensions` | 插件清单事务加载、稳定命令 ID、受限请求/响应。依赖 execution。 |
| `src/core/application` / `ide_tasks` | 单执行任务与替换待办、受限扩展任务、取消域。依赖 Qt Concurrent 和 execution。 |
| `src/desktop/layout/layoutstate.*`, `editorareafocus.*` / `ide_layout` | 可复用分隔条、列宽、Dock 尺寸及按项目目录树展开状态的保存恢复，含默认布局、可见性保护和编辑区临时最大化；只依赖 Qt Widgets。 |
| `src/desktop/editor/imagepreview.*` / `ide_image_preview` | 独立图片窗口、缩放和画布拖动；复用 ide_layout 的窗口状态，只依赖 Qt Widgets，不修改源文件。 |
| `src/desktop/editor` / `ide_editor` | Scintilla 适配、差异标记/旧文、Markdown 预览、内容滚动映射。依赖 comparison、languages、tasks，不依赖 SQLite。 |
| `ide_file_tree_ui` | ChangedFilesView 按需生成 QModelIndex，Git Log、Push、Commit 共用；后台构建，保留路径选择与展开状态。 |
| `ide_terminal_ui` | 原生网格绘制、键盘/IME、滚动历史与链接；通过 MIT 许可的 libvterm 维护 VT 状态，依赖 ide_terminal。 |
| `ide_git_ui`, `ide_projects`, `ide_messages` | Git 界面、项目宿主与最近项目、系统消息。 |
| `ide_project_ui` | 项目级装配与交互编排、文件树、搜索、Console、DebugSession。 |
| `src/desktop/main.cpp` | 只负责应用初始化和 ProjectHost 装配。开发场景驱动位于 `tests/drivers/DesktopDriver.cpp`，不编入正式程序。 |

项目文件树由 ProjectFileTree 负责节点索引、增量更新、按需加载、改名和展开状态。异步目录读取按持久模型索引验证节点，改名只重试受影响的展开目录。项目窗口提供扫描快照和编辑中的路径。

项目界面实现按 construction、documents、workspace、fileoperations、editorgit、extensions 六个文件组织；`projectwindow_p.h` 是内部控制器声明，不是插件接口。它持有界面状态并调用服务，不能新增 SQLite 操作、进程轮询或语法解析实现。增加功能优先放入对应模块，而不是继续扩大构造函数。终端入口/标签操作在 `console_terminal.cpp`，`terminalshells.*` 只负责 Shell 检测与选择。`src/core/terminal` 负责 PTY/ConPTY，`TerminalView` 负责原始键盘与 VT 屏幕；Run/Debug 继续使用日志视图。libvterm 0.3.3 源码固定在 `third_party/libvterm`，MIT 许可证随安装包分发，不依赖安装时下载。会话复用 Supervisor 管理进程组；终端退出会清理同一会话内的前后台作业组。输出驱动刷新，空闲不轮询，停止宽限期与父进程已退出但子组仍活动时才开启监督定时器。Windows ConPTY 分离读写线程，以有界队列向 GUI 交付输出。跨模块公开头使用值、结果和小接口；只在确有替代实现时引入抽象类。

`tools/check-architecture.py` 检查核心目标依赖、禁止核心引用 Widgets / Scintilla，禁止 SQLite API 逃逸及测试开关进入生产入口。修改依赖需要同时更新检查规则并说明理由。

## 跨模块操作

- ide_workbench 负责全局样式、菜单提示、外观与快捷键设置。通过 SettingsPage 接收 Git 页面及保存回调。依赖 Qt Widgets，macOS 使用 Carbon 在按键搜索框聚焦期间临时管理系统快捷键，通过 ApplicationServices 查询辅助功能授权。
- 批量退出先收集各项目的草稿决定，最终核对内容版本，通过后再清理放弃的恢复副本。取消关闭保留副本。
- 文件改名由项目窗口通知文档、文件树、导航、改动分类和运行配置。运行模块只改写本地路径字段，共享配置提示人工核对。行号栏和 Current File 共用脚本首行识别与默认配置。
- 只读文件请求使用 background::read 丢弃已取消的结果。Commit 和历史操作共用 gitui::transaction，区分命令是否已执行和最终核对结果。
- 常规 commit 只使用工作区选中文件。冲突处理单独确认已解决路径，继续 merge、cherry-pick、revert 前展示全部暂存路径并复核仓库状态。
- 新增 ide_ 库必须在 tools/check-architecture.py 中登记。

## 布局状态

所有 QSplitter 在添加完子控件后使用 `layoutstate::splitter` 注册稳定语义 ID 和默认布局函数，禁止各页面自行读写尺寸设置、在 show/切换模式时重新 setSizes。默认函数在有效可见几何产生后执行；有用户记录时恢复记录。按用途声明恢复策略：代码/Markdown 对比保留比例；主文件树、底部输出及 Git Log 两侧工具列保留像素尺寸，由指定的弹性内容区域吸收窗口尺寸变化。空间不足时按最小尺寸约束临时压缩，窗口恢复后重新应用原有目标尺寸，不把压缩结果写入偏好；沿用 v1 中保存的真实拖动尺寸。隐藏子面板、窗口重排与程序主动 resize 不产生用户偏好；再次显示恢复最后展开状态，不能用隐藏时的零尺寸覆盖。主工作区与 Git Log 以项目路径散列隔离；编辑器与对话框按用途复用。列宽使用 `layoutstate::header`，只有实际鼠标调整产生持久记录；Git 初始列宽按字体与数据测量，已有用户记录优先。消息 Dock 高度也由同模块处理。应用主窗口通过 `layoutstate::window` 保存大小、位置和窗口状态，冷启动在加载项目页面前恢复，并由 Qt 处理屏幕边界。

模块将设置保存在 QSettings 的 `layout/v1` 下，180 ms 合并写入，控件销毁时提交尚未落盘的记录；不依赖退出顺序、不接入 Workspace/SQLite。恢复时验证方向、子项数及数值，损坏或不兼容数据回退到默认布局。新增可拖动布局必须接入此模块，架构检查核对各文件的 QSplitter 创建与注册数量。默认布局和历史布局的职责分开，后续修改默认值不会覆盖用户的已有调整。

目录树展开状态由 `layoutstate::tree` 统一绑定，使用项目路径隔离的稳定相对目录路径保存。恢复动作不反写用户状态；惰性加载的 Git 忽略目录在子节点异步到达后继续恢复。折叠父目录保留其后代的展开记忆，完全收起根节点也会保留；新项目仅显示展开的根节点。批量操作合并写入，绑定销毁前刷新最后一次变更，切换项目时先销毁旧绑定再建立新绑定。

编辑区临时最大化由 UI 层 EditorAreaFocus 管理，文件标签双击与视图命令共用该控制器。隐藏面板前快照可见性及分隔状态，恢复时暂停外围面板布局服务的自动恢复和写入，避免临时尺寸污染持久化偏好；编辑器内部的对比分隔仍正常保存用户拖动。显式打开工具面板或关闭最后一个文件标签时恢复；不移动编辑器所有权、不重启运行会话，也不保存临时最大化模式。

## 文件预览

文件查看有编辑器内嵌和工具标签两种入口。Markdown 内嵌预览由编辑器持有唯一可写正文。内嵌文本查看器在 `src/desktop/preview/previewhost.cpp` 的注册表中声明稳定 ID、扩展名、创建函数和可选的内容识别函数。宿主绑定文件时按路径和内容选择查看器。YAML 仅在识别到 OpenAPI 3.x 或 Swagger 2.x 声明时创建接口预览，按缩进提取块格式的接口与模型，预览按层级索引本文件映射键，将可解析的 $ref 作为 UTF-8 字节范围与目标行交给编辑器，源码和详情共用定位回调。相对路径引用在点击时复用文件导航，按目标编辑缓冲区解析 JSON Pointer。宿主每次只创建一个查看器，重命名跨类型时释放旧查看器并保留源码控件。普通文件和 Git 历史对比无需创建查看器。

- 新文本格式实现 `TextPreview`，接收路径和只读文本快照。按需提供滚动定位、字体和资源打开能力。宿主合并 180 ms 内的源码变化。源码模式延后渲染，恢复预览时读取最新缓冲区。独立 JSON 标签自行处理搜索和错误定位，后台解析通过 `LatestTask` 只接收最新结果。
- 模式偏好按类型存放在 `editor/<id>Mode`，分屏通过 `layoutstate` 注册为 `editor.<id>`。错误定位、查找、Git 对比引起的临时切换不写入偏好。树形查看器可复用 `PreviewTools` 的搜索导航、计数、展开收起和窄屏操作菜单。
- `ide_json` 只依赖 Qt Core。节点按源码顺序记录范围，保留数字字面量，字符串按解码值比较，对象按键、数组按下标对比。预览与对比使用同一解析器。独立的 `ide_json_ui` 不依赖 Scintilla、项目窗口、Git 或工作区，可由控制台直接传入文本。依赖边界由架构检查覆盖。
- JSON 不在内嵌注册表中。项目窗口负责连接全局入口与当前文档按钮，编辑器目标不依赖 JSON 界面。每个 JsonTab 独立持有输入、解析任务和撤销记录。树形编辑通过快照中的键和值范围更新临时输入，由输入重新生成预览。工具标签与文件编辑器共用关闭、切换及最大化机制，文件命令先检查标签类型。项目树拖入只接受复制，优先读取已打开的未保存文本。打开文件和对比共用有大小限制的 UTF-8 读取逻辑，输入变化时取消旧读取结果。临时文本不写入项目、历史或设置。
- 图片和 SQLite 等二进制内容应在文本解码前分流。日志的持续追加也应使用独立数据源，避免对每条输出重新解析整个文件。当前注册表面向内置文本查看器，不向外部插件暴露 Qt 对象。
- 接入新格式时增加识别、模式记忆、草稿不变、错误恢复、文档切换和任务销毁测试。新解析模块在 `cmake/Core.cmake` 注册，界面目标在 `cmake/Desktop.cmake` 注册，依赖约束同步更新。

## 图标资源

`resources/icons/app` 存放应用原图和各平台导出文件，生成方式见 [应用图标说明](resources/icons/app/README.md)。静态 SVG 按操作、控件、文件类型分别放在 `actions`、`controls`、`files`，统一在 `cmake/Desktop.cmake` 注册到 `ide_workbench`，通过 `:/icons/` 访问。文字徽标由文件类型动态生成。

## SVG 预览

SVG 与 Markdown 共用预览宿主。Qt Svg 使用编辑缓冲区快照绘制静态矢量图，预览限制为 4 Mi 个 UTF-16 代码单元。解析失败或引用外部图片时显示提示，源码仍可编辑。

## Markdown 预览

MarkdownPreview 负责原生 Markdown 解析后的阅读排版，统一参数在 `markdownstyle.h`，颜色归入 `theme::markdown`。样式直接写入段落、字符与表格格式；只改变预览文档，不修改源代码文本、脏状态或撤销记录。样式应用完成后由 Editor 重建源文与预览的滚动锚点；窗口宽度变化只更新阅读页边距和布局，不重复解析 Markdown。

预览使用 QTextDocument/QTextBrowser，不加载浏览器内核。当前提供标题、段落、列表、表格、代码字体与底色等基础样式；代码块复用编辑器的内置词法分析器，单次排版着色预算为 128 Ki 个 UTF-16 代码单元，超出预算或未识别语言的代码块保留纯文本样式。引用装饰线和大图自适应仍为后续扩展。

## 所有权与异步结果

- ProjectHost 只拥有项目页生命周期、标签、菜单与焦点。每个 ProjectWindow 拥有独立 Workspace、文档、文件树、进程会话和任务取消域。后台页继续运行，降低轮询频率；重启时只创建活动项目。
- Workspace 的 `scan` 必须串行调用，扫描中保持上次已完成索引；取消不发布半成品。监控合并后扫描，额外紧急刷新最多保留一次。工作线程只捕获数据和共享服务，不能访问 QWidget。
- 文档原始磁盘字节、编码和比较来源属于项目文档状态；可编辑文本及撤销栈属于 Scintilla。外部重载带请求代数和 Workspace 身份，旧请求不能覆盖新会话；完成时再次检查脏状态。无法解码的文件保持只读，恢复为有效 UTF-8 后才恢复编辑。
- tasks::read 负责一次性后台读取，接收对象销毁后丢弃回调。扫描串行化、文档请求序号仍由调用方管理。提交快照和 diff 预览各用一个 LatestTask，勾选变化时立即使旧快照失效，写操作仍由 Git 事务处理。
- LatestTask 调用完成回调前复制 callable，并在回调后通过 QPointer 检查生命周期；回调可以销毁 owner、提交替换任务或取消。
- Editor 的 diff 使用 LatestTask：每个编辑器最多一个执行任务和一个可替换待办。新请求取消旧任务，结果同时检查版本；失败显示诊断，不伪装成“没有差异”。自定义语法也以修订号提交后台结果，逐行状态可复用。
- GUI 中的 Git 查询和文件读入交给工作线程。需要返回值的用户操作使用模态等待边界，保持绘制和事件循环响应；后台刷新使用异步回调。提交编排在后台，实际交互进程通过 GUI 执行。
- 进程由应用级 Supervisor 持有，视图关闭只解除交互并请求停止。终止宽限期独立于视图和父进程寿命，超时仍清理整个进程组。退出应用执行有界清理。

文件树在扫描线程形成层级和目录颜色，在 GUI 只创建已展开分支。小批量目录变化复用现有节点，保留选择和滚动位置；展开全部分批处理。忽略目录的内容按需异步枚举。文件树颜色以磁盘/Git 状态为基础，未保存编辑叠加修改色。

## 数据与一致性

默认比较 Git 的固定 HEAD；未使用 Git 时以会话初始磁盘状态标记修改。手动磁盘快照与 Git 比较分开。最近修改记录的是实际观察到的落盘版本，不承诺捕获外部 AI 的每一个写入中间态，也不需要读取 AI 任务。

历史库位于应用数据目录，按规范化项目路径散列命名。schema `user_version=1`，旧库事务升级并为旧快照补发持久令牌；遇到更高版本拒绝写入和解释，不覆盖原文件。事件和可选快照在同一事务中写入，COMMIT 成功后才能发布新快照令牌。当前只保留一份手动基线，旧令牌失效后返回不可用，绝不读取新基线冒充旧版本。

历史默认保留 72 小时，同时受事件数和内容预算限制。超过内容限制的事件可保留“发生变化”的事实，但旧文不可用。新库使用 WAL、短 busy timeout、页数/WAL 上限与有界清理，存储故障报告到系统消息，不影响继续编辑和运行项目。历史库不是源文件或草稿的唯一副本。

保存使用 QSaveFile，在原子替换前再次核对预期磁盘字节。冲突或写失败保留编辑缓冲及草稿恢复副本。BOM 和 CRLF 随文档保留。不协作的外部程序仍可能在最后核对与替换之间写入，因此不承诺跨程序的文件锁定。

commit 使用临时 index 保存用户审阅的树。执行前核对 HEAD/index，引用事务 prepared 阶段在 Git 锁内再次核对预期分支、提交和树；并转发既有 hooks。Git 2.29 以下拒绝安全提交。引用事务完成与后续失败分开报告；并发 index 变化时保留真实 index。push 使用确认的提交 OID，不能因本地分支随后移动而多推未确认的提交；不使用 force。

## 扩展与资源边界

命令插件与语言包各有唯一稳定 ID。完整候选配置验证成功后才替换注册表；失败保留上一份有效注册。插件命令用 `plugin/<包 ID>/<命令 ID>` 绑定快捷键。刷新和移除沿用统一菜单及系统消息，不允许插件直接访问宿主 Qt 对象。

| 资源 | 当前默认边界 |
|---|---|
| 可打开文本 | 16 MiB；非 UTF-8 只读 |
| 观察旧文缓存 | 每项目 32 MiB；单文件最多 1 MiB，较大文件仍以元数据识别修改 |
| 历史记录 | 72 小时、10000 条、128 MiB 内容预算；单次事务旧文最多 16 MiB |
| 历史数据库 | 131072 页；WAL 超过 256 MiB 暂停写入并报告 |
| 通用后台进程 | 默认 8 秒；stdout 32 MiB、stderr 1 MiB，运行期间即检查并停止超限输出 |
| 命令插件 | 10 秒、stdout 256 KiB、stderr 64 KiB；选区 128 Ki 字符、响应 message 4096 字符；每项目最多 4 个排队/执行任务，工作池 2 线程 |
| 自定义语法 | 清单/语法各 256 KiB，512 条规则、64 层嵌套、单行 16 KiB、200000 行、每轮约 200 ms；剩余部分保留纯文本并报告 |
| Markdown 预览 | 源文本最多 1 MiB，超出后提示使用编辑视图；本地图片单个最多 16 MiB、4000 万像素 |
| 终端回滚历史 | 内容预算 4 MiB、最多 4000 行；不是会话总内存限制 |
| Console / Git 日志控件 | 约 2 Mi 字符，另有限制行数和待刷入缓冲；超量截断 |

工作预算是退化保护，不是硬实时保证；单次第三方正则调用不能强制中断。所有打开文档和已加载项目仍有各自的必要缓冲，不能把单项目缓存预算当作整个应用总内存上限。

## 开发与交付检查

运行 `./tools/check.sh` 执行依赖检查、构建及全部回归。设置 `IDE_BENCHMARK=1` 额外运行 1000 / 10000 / 30000 文件性能场景。性能场景输出 JSON，可比较界面心跳和峰值 RSS；20 ms 心跳不是输入延迟或 FPS，不设置容易受机器负载影响的绝对时间测试。

长期回归覆盖提交竞态、hook 扩大提交、事务失败/旧令牌、缓存预算、编码与原子保存、外部重载保草稿、进程组/取消/输出上限、增量语法、单任务调度、插件契约，以及既有 UI 功能。发布前另跑 ASan/UBSan 和原生窗口检查。Windows 工作流仅 `workflow_dispatch` 手动触发；安装器版本从 CMake 统一生成。macOS 本地测试通过不能替代 Windows 原生运行验证。

运行配置与第三方启动类型的真实契约见 [运行扩展 v1](LAUNCH_PROVIDERS.md)。配置界面、RunController 与 RunGutter 位于桌面适配层；Console 只执行已解析计划，不再判断 npm/Python 等类型。运行入口单独占用 Scintilla margin 3 / marker 8，不占用断点和 diff 的位置。

## 变更文件模型与 Push 一致性

变更文件读取与层级构建分开：Git 返回路径值，ChangedFilesView 通过 LatestTask 后台构建共享 Tree。UI 只给可见索引取显示值，不创建每文件一个 QObject，不全量展开。提交勾选按子树累计叶子计数，最终输出显式选中路径；加载期间禁用旧树，过期结果不能覆盖新树。选择和展开通过路径恢复，不保留已失效的模型索引。

Push 预览仅在拉取和推送 URL 相同、目标跟踪引用唯一且本地严格领先时使用本地跟踪记录，并在窗口标注来源。手动刷新直接查询推送目标。执行前必须重新核对源提交、推送 URL 和线上目标提交，查询失败或不一致时中止。

Push Plan 固定完整目标 URL、源提交 OID、目标 ref；执行不重新解析 remote 别名。成功后只在 remote URL/fetch 映射仍一致时，通过 compare-and-swap 更新远程跟踪 ref；设置 upstream 前再次核对本地源分支。后续元数据更新失败显示独立警告，不把已经成功的 push 说成失败，不覆盖其他工具推进的跟踪分支。

仓库文档在根目录维护；`docs/` 仅保存本地规范与检查记录并被 Git 忽略，公共文档不能依赖其中的文件。构建与启动步骤见 [交付记录](DELIVERY.md)。测试目录中的 Markdown 是固定回归样本，不能随产品文档整理而改写。

Python/Shell 的保守入口识别位于 `src/core/launch/scriptdiscovery.cpp`，只读取源码值，不执行项目代码；位置以 UTF-16 偏移返回，界面复用 RunGutter。Shell/Python 解释器解析属于启动提供者，显式路径优先；自动选择及准备错误经统一启动管线处理。源码图标、Current File 和保存配置复用相同计划解析，能力不足的类型不显示 Debug 菜单。

Run 的 ProcessLogView 复用 LogView 的链接展示，维护只读输出与可编辑 stdin 尾部的边界。输出批量刷入时暂存并还原输入草稿与光标，按字符和行数限制历史；键盘、粘贴和 IME 只能编辑输入尾部。Console 仍以 QProcess 管理运行、停止和重启，不将普通 Run 伪装成 PTY；Terminal 的 VT/PTY 实现保持独立。Run/Debug 共用工具栏右侧会话搜索，状态由可用控制按钮及结束日志表达。

`src/desktop/editor/editorpresentation.*` 集中管理编辑器语法角色颜色、旧文灰化、缩进线和 C/C++ 可见区域函数提示。函数提示独立于语言分析层，使用 indicator 20 且不修改文档；按 20ms 合并刷新，每次最多 64 KiB，不全量扫描大型文档，也不宣称语义解析能力。编辑器、只读对照与旧代码弹层共用规则，字体/行距仍由 appearance 管理。

Vue 使用随 `ide_languages` 静态资源打包的描述式语言包；`embeddedGrammars` 将显式声明的包内 grammar 按 scope 隔离后编译成一份受限状态机，复用原有逐行后台解析和版本检查。资源由语言注册模块初始化，与桌面控件无依赖；示例包同内置资源共用源文件，第三方可加载覆盖。区块的 contentName 分离分隔符与内文样式，不在 Editor 内硬编码 Vue 扫描逻辑。

`ide_extension_state` 是仅依赖 Qt Core 的头文件接口，供语言和命令注册模块读取统一的启停偏好。它不依赖 Widgets、不执行扩展，也不改变既有目录注册键；架构检查明确约束这个依赖。语言注册表支持按内置 ID 禁用，语言/命令注册表先剔除已禁用目录再尝试事务重载；运行注册表也在保留旧版本前剔除已禁用提供者，避免错误回退让已禁用扩展复活。

`src/desktop/settings/extensionmanager.*` 负责扩展清单列表、来源/版本/错误展示和本地注册编排，复用现有注册器验证而不另造插件执行器。`ProjectWindow::applyExtensions` 统一刷新菜单、运行提供者、普通编辑页及历史预览；全局修订使其他项目切回时应用变更。列表列宽和详情分隔条接入 layoutstate，界面沿用统一主题。

`ide_navigation` 只依赖进程监管、语言注册与 Qt Core，负责受限 LSP 消息、文档版本同步、取消、URI/位置解析和轻量本地链接。`src/desktop/navigation/codenavigation.*` 提供修饰键点击、可见提示、目标选择、项目导航历史及服务设置；ProjectWindow 负责页面装配与外部依赖只读打开。服务策略、当前语言范围和后续分期见 [代码导航](NAVIGATION.md)。

Web 导航适配集中在 src/core/navigation/webservice.*（SDK/插件与共享服务配置）和 webaliases.*（有界、只读的 Vite 静态别名解析）。JS/TS/Vue 复用 Client 与界面，Vue 源码位置由官方 TypeScript 插件提供；启动设置屏障和配置变更重启由 Server 值描述，不向 Editor 增加逐语言分支。

Changelist 元数据由 src/core/changelists（ide_changelists，仅 Qt Core）管理，用规范 worktree 路径的哈希隔离本机 QSettings 记录。记录带版本、上限和输入验证，损坏记录阻止 Commit 自动勾选，不静默回退为全选。GUI 线程按 worktree 共享 Store；分类变更只持久化元数据，不调用 Git。

LocalChangesPanel 与 CommitDialog 复用同一 Store。前者后台读取状态，复用 ChangedFilesView / filehierarchy 的可选平面分组模式；后者在既有快照准备和版本核对之前按分类过滤候选文件，沿用 commitmodel 的临时 index 与部分暂存保护。readState 返回规范 repositoryRoot，避免打开仓库子目录时产生不同分类记录；Git 对未跟踪嵌套仓库的尾部斜杠规范化为路径节点。未变化的成员集合不重写设置，隐藏的 Local Changes 不做额外 Git 查询，切回时刷新。

逐行标注由 ide_git_core 解析 git blame --porcelain 输出。BlameGutter 通过 LatestTask 查询当前编辑器文本，编辑或 HEAD 变化时使旧结果失效。标注使用 Scintilla 第 4 号边栏，运行入口继续使用第 3 号边栏。

Run 和 Debug 共用 LogView，过滤与折叠以 QTextBlock 可见性实现。追加时从发生变化的块开始更新匹配计数，日志截断后重算。复制和 JSON 快照只取选区中可见的行。

Git 工具标签的装配、固定关闭策略和项目级标签偏好集中在 src/desktop/console/console_git.cpp。Console 只在 Git 视图首次打开时创建两个固定页面，用稳定 gitPage ID 保存选择；页面创建阶段禁止覆盖已存偏好，非 Git 页面切换不改写 Git 偏好。固定页面的关闭按钮移除，关闭请求也检查页面角色，其他会话复用原有清理流程。

ChangedFilesView 的分类拖放通过显式 GroupMove 回调启用，其他 Git 文件列表保持只读。模型使用私有 MIME 和当前实例 token，只携带受限的真实相对路径，不提供文件 URL；只允许 Move 到分类节点，过滤无效、过期与同类无变化的拖放。界面调用既有 Store::move 后，在后台树重建完成时恢复多选并展开目标，不调用文件系统移动或 Git add。

分类拖放在 ChangedFilesView 适配层将鼠标所在分类区段归一为分类节点，模型仍只接受分类 ID 的元数据移动。悬停与放下共享持久索引目标，标题高亮由共享主题 token 绘制，不依赖 Qt 默认“仅落在标题行”的命中规则；模型刷新、离开和结束拖放都会清理目标。

`ChangeOverview` 是编辑器侧的轻量绘制控件，只接收已完成且版本有效的 Hunk 列表与当前文档行数，不读取磁盘或重新计算差异。绘制与命中共享行位置映射；Editor 负责跳转、展开折叠和同步比较视图。

终端绘制以同一浮点格宽定位文字、光标、选区和输入法候选区域，不用整段自然字宽推算终端列。背景先于字形绘制；单元格字形通过有界 QStaticText 缓存复用，避免 ANSI 分段改变布局或逐帧重复排版。

文件树重命名由 documentservice 验证同目录新名称并执行无覆盖移动，桌面层集中编排标签、草稿、导航、监控、树状态及分类的路径更新。草稿定时器始终读取文档当前路径；路径操作使旧的后台扫描和重载结果失效。文件内容与 Git index 不随重命名自动改写。

Git 提交图布局位于 `src/core/git/graphmodel.*`，仅使用 Qt Core；筛选后通过已加载的父提交关系投影图线，布局由 LatestTask 后台计算，绘制适配位于 `gitgraphdelegate.*`。发布状态通过有界本地可达性查询计算，截断或失败时保留 Unknown，不伪装成远程已包含。`historyactions.*` 负责历史操作预检和执行；Undo 复用引用事务保护，文件与 index 不随引用回退修改，桌面菜单及确认表单位于 `gitlogactions.*`。

Workspace 快照以本地 Git 引用摘要检测分支、标签与远程跟踪引用变化；Log 刷新不只依赖 HEAD，Push/Fetch 后可在 HEAD 不变时更新发布标记。重新显示 Git 视图也会读取最新状态。

Git Log 使用 `--date-order` 按提交时间交错各开发线，同时保留子提交先于父提交的约束；避免 `--topo-order` 将主线 Merge 链整段提前，导致旁支延后与大量长期未收拢的图线。图布局仍基于完整的父提交关系，不以隐藏真实分支换取更少图线。

Git Log 按固定引用 OID 快照分页，每批 200 条并使用 offset 读取；批大小有界，历史总条数不设产品上限。列表接近底部才请求下一页，忙碌时合并重复触发；新结果追加条目，旧条目对象、选中和滚动位置保留。刷新后台重新分批读取到已加载深度；切换范围取消旧请求。失败不清空已加载数据，不自动循环重试。

### 语言服务与启动入口的职责

语言包的服务声明由 navigation 统一转换为 Profile。设置页按 serverSettings 提供的字段、提示和存储键生成表单。启动入口交给 launches::Registry::entryConfig 生成配置，项目内脚本使用相对路径，Python 模块名保持原样。入口转换和重命名共用路径字段判断。
