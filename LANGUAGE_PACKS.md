# 语言包 v1 设计契约

语言作者可从 [MiniFlow 示例](examples/languages/miniflow/language.json) 开始：修改语言 ID、后缀和语法文件，在 IDE 的扩展入口加载该目录，再打开示例源文件。桌面宿主已支持此流程。语言包使用 language.json，命令插件使用 plugin.json；两者独立注册和版本化。

每份 UTF-8 JSON 清单描述一种语言。必填 apiVersion（整数 1）、id（稳定且唯一）、name（显示名）、syntax（一个提供者）。extensions 是带点的后缀列表；filenames 是可选的完整文件名列表。至少提供一项识别规则。完整文件名优先，其后按最长后缀匹配，自定义规则优先于内置规则。提供者有两种：

| syntax.kind | 字段和语义 |
|---|---|
| lexilla | lexer 引用宿主公布的 lexer ID。可选 keywordSets 按该 lexer 的关键字组编号提供补充词，例如 {"kind":"lexilla","lexer":"sql","keywordSets":{"0":["acme_select"]}}。合并范围仅限当前语言。 |
| textmate | path 指向包内 UTF-8 .tmLanguage.json。v1 支持 scopeName、patterns，以及带 name 的 match 或 begin/end 规则、嵌套 patterns、contentName，以及 repository 内的本地 #规则引用。可选 embeddedGrammars 按 scope 映射包内语法文件，支持显式组合。正则使用 Qt QRegularExpression（PCRE2）语义，并非完整 Oniguruma / TextMate 兼容实现。可显式声明 `regexEngine: "qt"`，其他引擎会被拒绝。未声明的 grammar 引用、注入、捕获分组着色等不受支持，加载器需明确报告不支持的构造。 |

宿主加载时检查版本、ID、提供者、规则引用与正则有效性。解析后的语法路径必须仍位于包目录内。重新加载先验证完整新版本，再替换注册项；错误定位到文件与规则，并保留原有效版本。纯描述包不执行作者代码。语言包增加新的语法时无需编译宿主。

高亮结果是带 scope 的文本范围。宿主按 scope 前缀映射语义主题（例如 keyword、string、comment、constant.numeric），未知项继承最近可识别的上层样式。当前文档与旧文分别保存逐行解析状态，并共享同一份语法与主题。后台着色按版本提交结果，限制语法规模、嵌套深度与匹配开销；超限时保留正文可读并给出诊断。

高亮包不会自动安装语言服务。通过可选 languageServer 声明可接入统一的定义/类型导航，当前默认适配 C/C++、Python、JS/TS/Vue；补全与引用查找仍为后续能力。运行与 DAP 调试通过独立的 [启动类型扩展](LAUNCH_PROVIDERS.md) 提供。

当前不支持 captures、beginCaptures、endCaptures、while、applyEndPatternLast、未声明的 grammar 引用或无终止的循环 include；清单/语法各限 256 KiB、规则数 512、嵌套 64 层。内置 lexer ID 为 cpp、python、java、javascript、bash、sql、html、css、json、yaml、xml、markdown、cmake；keywordSets 使用组编号 0–8。自定义语法逐行缓存，在工作线程解析，旧修订结果不应用到新正文。超长行、大文件或解析预算超限时退化为可读纯文本并在系统消息报告。


## 混合语言与 Vue

`.vue` 已内置支持，无需下载语言服务或手动加载包。实现与 [Vue 示例语言包](examples/languages/vue/language.json) 使用同一套 JSON 语法；开发者可以复制该目录、修改 ID 或规则，从扩展入口加载以覆盖内置匹配。内置包随程序资源编译，运行不依赖源码目录或工作目录。

Vue 提供 HTML 标签、属性、v- / : / @ / # 指令和 `{{ ... }}` 表达式着色；script / script setup 使用 JS/TS 的关键词、字符串、注释、数字和函数角色；style 提供 CSS 及常见 SCSS/Less 变量、属性、数字与注释着色。支持多行 script/style 标签头，脚本字符串及注释中的标签不会切换外层区块。未知预处理语言（如 Pug、Stylus）、JSX/TSX、复杂模板字面量插值、正则字面量与任意嵌套表达式不承诺完整解析；这是轻量词法高亮，不能代替 Vue 编译器或语言服务。

嵌入引用必须在清单中声明，不访问网络或隐式查找其他插件：

```json
{
  "kind": "textmate",
  "path": "vue.tmLanguage.json",
  "embeddedGrammars": {
    "source.js": "javascript.tmLanguage.json",
    "source.css": "css.tmLanguage.json"
  }
}
```

主 grammar 使用 `{"include":"source.js"}` 引用整套规则，或 `{"include":"source.js#rule"}` 引用其 repository 条目。每份 grammar 的本地 #引用会自动隔离命名空间。区域的 `name` 控制起止分隔符样式；可选 `contentName: "text"` 将内文恢复为普通正文，再由嵌入规则着色。额外支持 entity.name.tag、entity.name.function / support.function、entity.other.attribute-name、entity.name.type、meta.directive 语义角色，颜色由宿主统一指定。

最多声明 16 份嵌入 grammar，每份仍限 256 KiB；组合后共享 512 条规则与 64 层嵌套上限。所有文件需留在当前包目录内，跨目录、未知引用与无终止循环会报错；失败重载保留原有效语言包。后台解析继续复用逐行状态、取消与修订检查，旧代码使用相同语法和灰化主题。Vue Run/Debug 仍由 package.json 启动脚本和启动扩展提供，补全、类型检查和跳转属于单独的语言服务能力。


## 扩展管理

通过“扩展 → 扩展管理”添加本地目录、启用/禁用、重新加载或移除注册。名称与可选版本由清单的 `name`、`version` 提供；加载错误和生效来源在管理窗口查看。

## 可选语言服务

可在清单顶层增加 `languageServer`，声明 program、arguments、languageId、initializationOptions 和 settings，接入统一定义/类型导航；它不改变原有 syntax 的必填或解析规则，旧语言包无需修改。当前默认适配与验证范围为 C/C++、Python、JS/TS/Vue，详细协议和后续语言分期见 [代码导航](NAVIGATION.md)。
