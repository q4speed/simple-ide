// SPDX-License-Identifier: GPL-3.0-only
#include "languageregistry.h"
#include "extensionstate.h"
static void initializeLanguageResources() { Q_INIT_RESOURCE(builtin_languages); }
namespace languages {
namespace {
QJsonObject json(const QString &path, QString &error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
        error = "无法读取或清单超过256KiB：" + path;
        return {};
    }
    QJsonParseError parse;
    auto doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        error = "JSON 无效：" + path;
    return doc.object();
}
QStringList strings(QJsonArray array) {
    QStringList values;
    for (auto value : array)
        values << value.toString();
    return values;
}
std::shared_ptr<const syntax::Grammar> loadGrammar(const QString &directory, const QJsonObject &spec,
                                                   QString &error) {
    auto root = directory.startsWith(":") ? directory : QFileInfo(directory).canonicalFilePath();
    auto read = [&](QString relative) {
        auto path = QDir(root).filePath(relative);
        path = root.startsWith(":") ? QDir::cleanPath(path) : QFileInfo(path).canonicalFilePath();
        if (relative.isEmpty() || root.isEmpty() || !path.startsWith(root + "/") ||
            !QFileInfo(path).isFile()) {
            error = "语法文件必须位于语言包目录内：" + relative;
            return QJsonObject{};
        }
        return json(path, error);
    };
    auto object = read(spec["path"].toString());
    QHash<QString, QJsonObject> sources;
    auto imports = spec["embeddedGrammars"].toObject();
    if (imports.size() > 16)
        error = "嵌入语法数量超过 16 个。";
    if (!error.isEmpty())
        return {};
    for (auto it = imports.begin(); it != imports.end(); ++it) {
        sources[it.key()] = read(it.value().toString());
        if (!error.isEmpty())
            return {};
    }
    auto grammar = syntax::compile(object, sources);
    if (!grammar->error.isEmpty())
        error = grammar->error;
    return grammar;
}
Definition vue() {
    static Definition definition = [] {
        initializeLanguageResources();
        QString error;
        auto manifest = json(":/languages/language.json", error);
        auto grammar = loadGrammar(":/languages", manifest["syntax"].toObject(), error);
        return Definition{"vue", "Vue", {}, {}, {".vue"}, {}, {}, grammar};
    }();
    return definition;
}
QList<Definition> builtins() {
    return {vue(),
            {"cpp",
             "C/C++",
             "cpp",
             {},
             {".c", ".h", ".cpp", ".hpp", ".hh", ".hxx", ".cc", ".cxx", ".go", ".rs"},
             {},
             {},
             {}},
            {"python", "Python", "python", {}, {".py", ".pyw", ".pyi"}, {}, {}, {}},
            {"java", "Java", "java", {}, {".java"}, {}, {}, {}},
            {"javascript",
             "JavaScript/TypeScript",
             "javascript",
             {},
             {".js", ".ts", ".tsx", ".jsx", ".mjs", ".cjs", ".mts", ".cts"},
             {},
             {},
             {}},
            {"bash", "Shell", "bash", {}, {".sh", ".bash", ".zsh"}, {}, {}, {}},
            {"sql", "SQL", "sql", {}, {".sql"}, {}, {}, {}},
            {"html", "HTML", "html", {}, {".html", ".htm"}, {}, {}, {}},
            {"css", "CSS", "css", {}, {".css"}, {}, {}, {}},
            {"json", "JSON", "json", {}, {".json"}, {}, {}, {}},
            {"yaml", "YAML", "yaml", {}, {".yaml", ".yml"}, {}, {}, {}},
            {"xml", "XML", "xml", {}, {".xml"}, {}, {}, {}},
            {"markdown", "Markdown", "markdown", {}, {".md", ".markdown", ".mdown"}, {}, {}, {}},
            {"cmake", "CMake", "cmake", {}, {".cmake"}, {"CMakeLists.txt"}, {}, {}}};
}
} // namespace
QStringList Registry::reload(const QStringList &directories, bool force) {
    if (initialized && attempted == directories && !force)
        return errors;
    attempted = directories;
    initialized = true;
    errors.clear();
    QList<Definition> next;
    QSet<QString> ids;
    for (const auto &directory : directories) {
        QString error;
        auto root = QFileInfo(directory).canonicalFilePath();
        const auto manifest = json(directory + "/language.json", error);
        Definition item;
        item.source = directory;
        item.id = manifest["id"].toString();
        item.name = manifest["name"].toString();
        item.extensions = strings(manifest["extensions"].toArray());
        item.filenames = strings(manifest["filenames"].toArray());
        if (manifest["apiVersion"].toInt() != 1 ||
            !QRegularExpression("^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$").match(item.id).hasMatch() ||
            ids.contains(item.id) || item.name.isEmpty() ||
            (item.extensions.isEmpty() && item.filenames.isEmpty()))
            error = "语言包版本、ID、名称或文件识别规则无效：" + directory;
        for (const auto &filename : item.filenames)
            if (filename.isEmpty() || filename.contains('/') || filename.contains('\\'))
                error = "filenames 必须是完整文件名，不含目录。";
        for (const auto &extension : item.extensions)
            if (!extension.startsWith('.') || extension.contains('/') || extension.size() > 64)
                error = "无效语言后缀：" + extension;
        item.languageServer = manifest["languageServer"].toObject();
        if (manifest.contains("languageServer") &&
            (!manifest["languageServer"].isObject() || item.languageServer["program"].toString().isEmpty() ||
             !item.languageServer["arguments"].isArray()))
            error = "languageServer 需要 program 与 arguments 数组。";
        if (item.languageServer.contains("arguments")) {
            auto arguments = item.languageServer["arguments"].toArray();
            if (arguments.size() > 64)
                error = "languageServer 参数超过 64 项。";
            for (auto argument : arguments)
                if (!argument.isString())
                    error = "languageServer 参数必须是字符串。";
        }
        auto spec = manifest["syntax"].toObject();
        if (spec.contains("regexEngine") && spec["regexEngine"].toString() != "qt")
            error = "当前仅支持 Qt 正则表达式语法。";
        if (spec["kind"] == "textmate") {
            item.grammar = loadGrammar(directory, spec, error);
        } else if (spec["kind"] == "lexilla") {
            item.lexer = spec["lexer"].toString();
            if (!QStringList{"cpp", "python", "java", "javascript", "bash", "sql", "html", "css", "json",
                             "yaml", "xml", "markdown", "cmake"}
                     .contains(item.lexer))
                error = "不支持的内置 lexer：" + item.lexer;
            auto keywords = spec["keywordSets"].toObject();
            for (auto it = keywords.begin(); it != keywords.end(); ++it) {
                bool ok = false;
                auto set = it.key().toInt(&ok);
                if (!ok || set < 0 || set > 8 || !it.value().isArray()) {
                    error = "keywordSets 无效。";
                    break;
                }
                item.keywords[set] = strings(it.value().toArray());
            }
        } else
            error = "不支持的语法提供者。";
        if (!error.isEmpty())
            errors << error;
        else {
            ids.insert(item.id);
            next << item;
        }
    }
    if (errors.isEmpty()) {
        custom = std::move(next);
        ++version;
    }
    return errors;
}
QList<Definition> Registry::definitions() const {
    auto all = custom;
    for (const auto &item : builtins())
        if (!disabledBuiltins.contains(item.id))
            all << item;
    return all;
}
Definition Registry::match(const QString &path) const {
    auto all = definitions();
    auto filename = QFileInfo(path).fileName();
    for (const auto &item : all)
        if (item.filenames.contains(filename))
            return item;
    Definition picked;
    int length = 0;
    for (const auto &item : all)
        for (const auto &suffix : item.extensions)
            if (suffix.size() > length && filename.endsWith(suffix, Qt::CaseInsensitive)) {
                picked = item;
                length = suffix.size();
            }
    return picked;
}
QList<Definition> builtinDefinitions() { return builtins(); }
void Registry::setDisabledBuiltins(const QStringList &ids) {
    if (disabledBuiltins == ids)
        return;
    disabledBuiltins = ids;
    ++version;
}
void Registry::retainDirectories(const QStringList &directories) {
    auto before = custom.size();
    custom.removeIf([&](const Definition &item) { return !directories.contains(item.source); });
    if (before != custom.size())
        ++version;
}
Registry &registry() {
    static Registry value;
    return value;
}
QStringList reload(bool force) {
    auto directories = extensionstate::directories("languages");
    registry().setDisabledBuiltins(QSettings().value(extensionstate::key("builtinLanguages")).toStringList());
    registry().retainDirectories(directories);
    return registry().reload(directories, force);
}
} // namespace languages
