// SPDX-License-Identifier: GPL-3.0-only
#include "launchtypes.h"
namespace launches {
namespace {
Field field(QString key, QString label, QString kind, QString initial = {}, bool required = false,
            QStringList choices = {}) {
    return {key, label, kind, {}, initial, choices, required};
}
QStringList strings(QJsonArray a) {
    QStringList out;
    for (auto v : a)
        out << v.toString();
    return out;
}
QString executable(QString value) {
    if (QDir::isAbsolutePath(value))
        return QFileInfo(value).isFile() ? value : QString{};
    return QStandardPaths::findExecutable(value);
}
QJsonObject package(const QString &file, QString &error) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024) {
        error = "无法读取 package.json，或文件超过 1 MiB。";
        return {};
    }
    QJsonParseError parse;
    auto bytes = f.read(1024 * 1024 + 1);
    if (bytes.size() > 1024 * 1024) {
        error = "package.json 读取期间超过上限。";
        return {};
    }
    auto doc = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        error = "package.json JSON 无效。";
    return doc.object();
}
QJsonObject invoke(const Type &t, const QJsonObject &body, processes::Cancellation token, QString &error) {
    auto request = QJsonDocument(body).toJson(QJsonDocument::Compact);
    if (request.size() > 2 * 1024 * 1024) {
        error = "运行扩展请求超过上限。";
        return {};
    }
    processes::Request p{t.program, {t.entry}, t.directory, {}, request + "\n"};
    p.timeoutMs = 10000;
    p.stdoutLimit = 256 * 1024;
    p.stderrLimit = 64 * 1024;
    auto r = processes::run(p, token);
    if (r.code) {
        error = r.err.isEmpty() ? "运行扩展失败" : QString::fromUtf8(r.err);
        return {};
    }
    QJsonParseError parse;
    auto doc = QJsonDocument::fromJson(r.out, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        error = "运行扩展响应必须是 JSON 对象。";
    auto object = doc.object();
    if (object.contains("error"))
        error = object["error"].toString();
    return object;
}
bool clean(const QString &value) { return !value.contains(QChar(0)); }
} // namespace
Registry::Registry(const QStringList &dirs) {
    registered = {
        {"builtin.command",
         "Command",
         {field("command", "Command", "text", {}, true),
          Field{"shell",
                "Run through shell",
                "boolean",
                "管道或 && 使用 shell；Shell 模式的参数请直接写入 Command。",
                false,
                {},
                false}},
         false,
         {}},
        {"builtin.npm",
         "npm / pnpm / Yarn",
         {field("packageJson", "package.json", "file", "package.json", true),
          field("script", "Script", "choice", {}, true),
          field("manager", "Package manager", "choice", "auto", false, {"auto", "npm", "pnpm", "yarn"}),
          field("managerPath", "Package manager executable", "file"), field("node", "Node runtime", "file")},
         true,
         {"package.json"}},
        {"builtin.python",
         "Python",
         {field("interpreter", "Interpreter (auto / path)", "file", "auto", true),
          field("targetKind", "Target", "choice", "script", false, {"script", "module"}),
          field("target", "Script / module", "text", {}, true)},
         true,
         {"*.py", "*.pyw"}},
        {"builtin.shell",
         "Shell",
         {field("script", "Script", "file", {}, true),
          field("interpreter", "Interpreter (auto / path)", "file", "auto", true)},
         false,
         {"*.sh", "*.bash", "*.zsh", "*.dash", "*.ksh", "*.fish"}},
        {"builtin.executable",
         "Executable",
         {field("program", "Executable", "file", {}, true),
          field("adapter", "DAP adapter", "file", "lldb-dap")},
         true,
         {}},
    };
    QSet<QString> ids;
    for (auto t : registered)
        ids.insert(t.id);
    QList<Type> external;
    for (auto directory : dirs) {
        QFile f(directory + "/launch.json");
        QString problem;
        QJsonParseError parse;
        QJsonObject o;
        if (!f.open(QIODevice::ReadOnly) || f.size() > 256 * 1024)
            problem = "无法读取 launch.json";
        else {
            auto bytes = f.read(256 * 1024 + 1);
            if (bytes.size() > 256 * 1024)
                problem = "launch.json 超过上限";
            else
                o = QJsonDocument::fromJson(bytes, &parse).object();
        }
        Type t;
        t.id = o["id"].toString();
        t.title = o["name"].toString();
        t.debug = o["debug"].toBool();
        t.filenames = strings(o["filenames"].toArray());
        t.directory = QFileInfo(directory).canonicalFilePath();
        t.program = o["runtime"].toString();
        t.entry = QFileInfo(QDir(directory).filePath(o["entry"].toString())).canonicalFilePath();
        t.external = true;
        if (parse.error != QJsonParseError::NoError || o["apiVersion"].toInt() != 1 ||
            !QRegularExpression("^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,127}$").match(t.id).hasMatch() ||
            ids.contains(t.id) || t.title.isEmpty() || t.program.isEmpty() ||
            !t.entry.startsWith(t.directory + "/") || !QFileInfo(t.entry).isFile())
            problem = "运行扩展版本、ID、运行时或入口无效";
        QSet<QString> keys;
        for (auto v : o["fields"].toArray()) {
            auto x = v.toObject();
            Field field{x["key"].toString(),   x["label"].toString(), x["kind"].toString(),
                        x["help"].toString(),  x["default"],          strings(x["choices"].toArray()),
                        x["required"].toBool()};
            if (field.key.isEmpty() || field.label.isEmpty() || keys.contains(field.key) ||
                !QStringList{"text", "file", "directory", "choice", "boolean"}.contains(field.kind))
                problem = "运行扩展字段定义无效";
            keys.insert(field.key);
            t.fields << field;
        }
        if (t.fields.size() > 32)
            problem = "运行扩展字段超过 32 个";
        if (!problem.isEmpty())
            errors_ << directory + " · " + problem;
        else {
            ids.insert(t.id);
            external << t;
        }
    }
    if (errors_.isEmpty())
        registered.append(external);
}
Type Registry::type(const QString &id) const {
    for (auto t : registered)
        if (t.id == id)
            return t;
    return {};
}
void Registry::retainDirectories(const QStringList &directories) {
    QStringList canonical;
    for (const auto &path : directories) canonical << QFileInfo(path).canonicalFilePath();
    registered.removeIf([&](const Type &type) { return type.external && !canonical.contains(type.directory); });
}
bool Registry::recognizes(const QString &file, const QString &text) const {
    if (!scriptHeader(file, text).type.isEmpty())
        return true;
    for (auto t : registered)
        for (auto pattern : t.filenames)
            if (QDir::match(pattern, QFileInfo(file).fileName()))
                return true;
    return false;
}
QStringList Registry::choices(const Config &c, const QString &root, const QString &key, QString &error,
                              processes::Cancellation token) const {
    if (c.type == "builtin.npm" && key == "script") {
        auto object = package(projectPath(root, c.options["packageJson"].toString("package.json")), error);
        return object["scripts"].toObject().keys();
    }
    auto t = type(c.type);
    if (t.external) {
        auto r = invoke(
            t,
            {{"apiVersion", 1}, {"action", "choices"}, {"root", root}, {"field", key}, {"config", encode(c)}},
            token, error);
        return strings(r["choices"].toArray());
    }
    for (auto f : t.fields)
        if (f.key == key)
            return f.choices;
    return {};
}
Discovery Registry::discover(const QString &file, const QString &text, processes::Cancellation token) const {
    Discovery out;
    if (text.size() > 1024 * 1024)
        return out;
    out = scriptEntries(file, text, token);
    for (auto t : registered) {
        bool matches = false;
        for (auto pattern : t.filenames)
            matches |= QDir::match(pattern, QFileInfo(file).fileName());
        if (!matches)
            continue;
        if (t.id == "builtin.npm") {
            auto found = npmEntries(file, text, token);
            out.entries.append(found.entries);
            out.error = found.error;
        } else if (t.external) {
            QString error;
            auto r = invoke(t, {{"apiVersion", 1}, {"action", "discover"}, {"file", file}, {"text", text}},
                            token, error);
            if (!error.isEmpty()) {
                out.error = error;
                continue;
            }
            for (auto v : r["entries"].toArray()) {
                auto e = v.toObject();
                int a = e["start"].toInt(-1), b = e["end"].toInt(-1);
                if (a < 0 || b <= a || b > text.size() || out.entries.size() >= 2000)
                    continue;
                out.entries << Entry{e["id"].toString(),
                                     e["name"].toString(),
                                     t.id,
                                     file,
                                     a,
                                     b,
                                     int(text.left(a).count('\n')),
                                     e["options"].toObject(),
                                     t.debug};
            }
        }
    }
    return out;
}
Plan Registry::resolve(const QString &root, const Config &original, bool debugging,
                       processes::Cancellation token) const {
    Plan plan;
    plan.debug = debugging;
    auto fail = [&](QString s) {
        plan.error = s;
        return plan;
    };
    auto c = original;
    auto t = type(c.type);
    for (auto field : t.fields)
        if (!c.options.contains(field.key) && !field.initial.isUndefined())
            c.options[field.key] = field.initial;
    if (t.id.isEmpty())
        return fail("缺少运行类型扩展：" + c.type);
    if (debugging && !t.debug)
        return fail("此运行类型尚未提供 Debug 能力。");
    for (auto f : t.fields)
        if (f.required && c.options.value(f.key).toVariant().toString().trimmed().isEmpty())
            return fail("请填写 " + f.label);
    plan.cwd = projectPath(root, c.cwd.isEmpty() ? "." : c.cwd);
    plan.environment = QProcessEnvironment::systemEnvironment();
    // Pipe-backed Run consoles must also receive Python child-process output promptly.
    // Keep explicit inherited/configured choices; shell wrappers inherit this default.
    if ((t.id == "builtin.python" || t.id == "builtin.shell" || t.id == "builtin.command") &&
        !plan.environment.contains("PYTHONUNBUFFERED"))
        plan.environment.insert("PYTHONUNBUFFERED", "1");
    for (auto it = c.environment.begin(); it != c.environment.end(); ++it) {
        if (it.key().isEmpty() || it.key().contains('=') || !clean(it.key()) || !it.value().isString() ||
            !clean(it.value().toString()))
            return fail("环境变量无效。");
        plan.environment.insert(it.key(), it.value().toString());
    }
    auto runtime = [&](const QString &value) {
        if (QDir::isAbsolutePath(value))
            return QFileInfo(value).isExecutable() ? value : QString{};
        if (value.contains('/')) {
            auto path = projectPath(root, value);
            return QFileInfo(path).isExecutable() ? path : QString{};
        }
        return QStandardPaths::findExecutable(
            value, plan.environment.value("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts));
    };
    auto option = [&](QString key, QString initial = QString{}) {
        return c.options.value(key).toString(initial);
    };
    if (t.external) {
        QString error;
        auto r = invoke(t,
                        {{"apiVersion", 1},
                         {"action", "resolve"},
                         {"mode", debugging ? "debug" : "run"},
                         {"root", root},
                         {"config", encode(c)}},
                        token, error);
        if (!error.isEmpty())
            return fail(error);
        plan.program = r["program"].toString();
        for (auto v : r["arguments"].toArray()) {
            if (!v.isString())
                return fail("扩展 arguments 必须是字符串数组。");
            plan.arguments << v.toString();
        }
        if (r.contains("cwd"))
            plan.cwd = projectPath(root, r["cwd"].toString());
        auto env = r["environment"].toObject();
        for (auto it = env.begin(); it != env.end(); ++it)
            plan.environment.insert(it.key(), it.value().toString());
        if (debugging) {
            auto dap = r["dap"].toObject();
            plan.program = dap["program"].toString();
            plan.arguments = strings(dap["arguments"].toArray());
            plan.debugTransport = dap["transport"].toString("stdio");
            if (plan.debugTransport != "stdio" && plan.debugTransport != "js-debug-tcp")
                return fail("未知 DAP transport。");
            plan.adapterId = dap["adapterId"].toString();
            plan.debugArguments = dap["launch"].toObject();
            if (plan.adapterId.isEmpty() || plan.debugArguments.isEmpty())
                return fail("扩展缺少 DAP 适配器配置。");
        }
    } else if (t.id == "builtin.command") {
        if (c.options["shell"].toBool()) {
            if (!c.arguments.isEmpty())
                return fail("Shell 模式请将参数直接写入 Command，并清空 Arguments。");
#ifdef Q_OS_WIN
            plan.program = "cmd.exe";
            plan.arguments = {"/d", "/s", "/c", option("command")};
#else
            plan.program = qEnvironmentVariable("SHELL", "/bin/sh");
            plan.arguments = {"-lc", option("command")};
#endif
        } else {
            auto parts = QProcess::splitCommand(option("command"));
            if (parts.isEmpty())
                return fail("Command 为空。");
            plan.program = parts.takeFirst();
            plan.arguments = parts + c.arguments;
        }
    } else if (t.id == "builtin.npm") {
        auto file = projectPath(root, option("packageJson", "package.json"));
        QString error;
        auto object = package(file, error);
        if (!error.isEmpty())
            return fail(error);
        auto script = option("script");
        auto scripts = object["scripts"].toObject();
        if (!scripts[script].isString())
            return fail("脚本已不存在或不是字符串：" + script);
        if (script.startsWith('-'))
            return fail("脚本名称不能以 - 开头。");
        QString manager = option("manager", "auto");
        if (manager == "auto") {
            auto declared = object["packageManager"].toString().section('@', 0, 0);
            if (QStringList{"npm", "pnpm", "yarn"}.contains(declared))
                manager = declared;
            else {
                QStringList detected;
                auto dir = QFileInfo(file).absoluteDir();
                for (auto pair : {qMakePair("npm", "package-lock.json"), qMakePair("pnpm", "pnpm-lock.yaml"),
                                  qMakePair("yarn", "yarn.lock")})
                    if (dir.exists(pair.second))
                        detected << pair.first;
                if (detected.size() > 1)
                    return fail("存在多个包管理器锁文件，请明确选择 Package manager。");
                manager = detected.isEmpty() ? "npm" : detected.first();
            }
        }
        if (!QStringList{"npm", "pnpm", "yarn"}.contains(manager))
            return fail("未知包管理器。");
        auto managerPath = option("managerPath");
        if (managerPath.isEmpty())
            managerPath = QStandardPaths::findExecutable(manager);
#ifdef Q_OS_WIN
        if (managerPath.isEmpty())
            managerPath = QStandardPaths::findExecutable(manager + ".cmd");
#endif
        if (managerPath.isEmpty())
            return fail("找不到 " + manager + "，请配置 Package manager executable。");
        managerPath = projectPath(root, managerPath);
        auto canonical = QFileInfo(managerPath).canonicalFilePath();
        if (!canonical.isEmpty())
            managerPath = canonical;
        QString node = option("node");
        if (node.isEmpty())
            node = QStandardPaths::findExecutable("node");
        else if (!QDir::isAbsolutePath(node))
            node = executable(node);
        QString cli = managerPath;
#ifdef Q_OS_WIN
        if (cli.endsWith(".cmd", Qt::CaseInsensitive) || cli.endsWith(".bat", Qt::CaseInsensitive)) {
            auto base = QFileInfo(cli).absoluteDir();
            QString relative = manager == "npm"    ? "node_modules/npm/bin/npm-cli.js"
                               : manager == "pnpm" ? "node_modules/pnpm/bin/pnpm.cjs"
                                                   : "node_modules/yarn/bin/yarn.js";
            cli = base.filePath(relative);
            if (!QFileInfo(cli).isFile())
                return fail("无法定位包管理器 JS 入口，请直接指定其 .js / .cjs 文件。");
        }
#endif
        QFile launcher(cli);
        QByteArray prefix;
        if (launcher.open(QIODevice::ReadOnly))
            prefix = launcher.read(160);
        bool nodeCli = cli.endsWith(".js") || cli.endsWith(".cjs") || cli.endsWith(".mjs") ||
                       (prefix.startsWith("#!") && prefix.split('\n').first().contains("node"));
        plan.arguments = {"run", script};
        if (!c.arguments.isEmpty()) {
            if (manager != "yarn")
                plan.arguments << "--";
            plan.arguments += c.arguments;
        }
        if (nodeCli) {
            if (node.isEmpty())
                return fail("找不到 Node runtime，请在运行配置中指定。");
            plan.program = node;
            plan.arguments.prepend(cli);
        } else {
            plan.program = cli;
        }
        if (!node.isEmpty())
            plan.environment.insert("PATH", QFileInfo(node).absolutePath() + QDir::listSeparator() +
                                                plan.environment.value("PATH"));
        if (c.cwd.isEmpty())
            plan.cwd = QFileInfo(file).absolutePath();
        if (debugging) {
            if (node.isEmpty())
                return fail("找不到 Node runtime，请在运行配置中指定。");
            QString adapter;
            const auto app = QCoreApplication::applicationDirPath();
            for (const auto &base : QStringList{app + "/../Resources", app, app + "/.."}) {
                auto candidate = QDir(base).absoluteFilePath("debug/js-debug/src/dapDebugServer.js");
                if (QFileInfo(candidate).isFile()) {
                    adapter = candidate;
                    break;
                }
            }
            if (adapter.isEmpty())
                return fail("安装包缺少 JavaScript 调试器，请重新安装完整版本。");
            auto debugEnvironment = c.environment;
            debugEnvironment.insert("PATH", plan.environment.value("PATH"));
            plan.adapterId = "pwa-node";
            plan.debugTransport = "js-debug-tcp";
            plan.debugArguments = {
                {"runtimeExecutable", plan.program},
                {"runtimeArgs", QJsonArray::fromStringList(plan.arguments)},
                {"cwd", plan.cwd},
                {"env", debugEnvironment},
                {"console", "internalConsole"},
                {"autoAttachChildProcesses", true},
                {"sourceMaps", true},
                {"resolveSourceMapLocations", QJsonArray{root + "/**", "!**/node_modules/**"}},
                {"skipFiles", QJsonArray{"<node_internals>/**"}},
                {"stopOnEntry", false}};
            plan.program = node;
            plan.arguments = {adapter, "0", "127.0.0.1"};
        }
    } else if (t.id == "builtin.shell") {
        auto file = projectPath(root, option("script"));
        QFile source(file);
        if (!source.open(QIODevice::ReadOnly))
            return fail("Shell 脚本无法读取。");
        auto header = scriptHeader(file, QString::fromUtf8(source.readLine(4097)));
        QStringList command;
        auto interpreter = option("interpreter", "auto");
        if (interpreter != "auto")
            command << interpreter;
        else {
            if (!header.error.isEmpty())
                return fail(header.error);
            if (!header.command.isEmpty()) {
                if (header.type != "builtin.shell")
                    return fail("脚本声明的解释器不是 Shell，请选择对应启动类型或指定 Interpreter。");
                command = header.command;
            } else {
                auto suffix = QFileInfo(file).suffix().toLower();
                command << (QStringList{"bash", "zsh", "dash", "ksh", "fish"}.contains(suffix)
                                ? suffix
                                : QString("sh"));
            }
        }
        auto requested = command.takeFirst();
        plan.program = runtime(requested);
        if (plan.program.isEmpty())
            return fail("找不到 Shell 解释器：" + requested + "；请在运行配置中指定 Interpreter。");
        plan.arguments = command + QStringList{file} + c.arguments;
    } else if (t.id == "builtin.python") {
        auto interpreter = option("interpreter", "auto");
        if (!QDir::isAbsolutePath(interpreter) && interpreter.contains('/'))
            interpreter = projectPath(root, interpreter);
        plan.program = interpreter;
        auto target = option("target");
        bool module = option("targetKind", "script") == "module";
        if (!module) {
            target = projectPath(root, target);
            if (!QFileInfo(target).isFile())
                return fail("Python 脚本不存在。");
        }
        QStringList interpreterArguments;
        if (interpreter == "auto") {
            ScriptHeader header;
            if (!module) {
                QFile file(target);
                if (!file.open(QIODevice::ReadOnly))
                    return fail("Python 脚本无法读取。");
                header = scriptHeader(target, QString::fromUtf8(file.readLine(4097)));
            }
            if (!header.error.isEmpty())
                return fail(header.error);
#ifdef Q_OS_WIN
            auto virtualPython = QDir(root).filePath(".venv/Scripts/python.exe");
#else
            auto virtualPython = QDir(root).filePath(".venv/bin/python");
#endif
            if (QFileInfo(virtualPython).isExecutable())
                interpreter = virtualPython;
            else if (!header.command.isEmpty() && header.type == "builtin.python")
                interpreter = header.command.first();
            else
                interpreter = runtime("python3").isEmpty() ? QString("python") : QString("python3");
            if (header.type == "builtin.python")
                interpreterArguments = header.command.mid(1);
        }
        auto requested = interpreter;
        interpreter = runtime(interpreter);
        if (interpreter.isEmpty())
            return fail("找不到 Python 解释器：" + requested + "；请在运行配置中指定 Interpreter。");
        plan.program = interpreter;
        // Running a file places its own directory, rather than the project root, on sys.path.
        // Preserve user paths and add content/package roots equally for Run and DAP launch.
        QStringList importPaths;
        if (plan.environment.contains("PYTHONPATH"))
            importPaths = plan.environment.value("PYTHONPATH").split(QDir::listSeparator());
        auto addImportRoot = [&](const QString &path) {
            auto absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
            if (!importPaths.contains(absolute))
                importPaths << absolute;
        };
        addImportRoot(root);
        if (!module) {
            QDir package(QFileInfo(target).absolutePath());
            bool packaged = false;
            while (QFileInfo(package.filePath("__init__.py")).isFile()) {
                packaged = true;
                if (!package.cdUp())
                    break;
            }
            if (packaged)
                addImportRoot(package.absolutePath());
        }
        plan.environment.insert("PYTHONPATH", importPaths.join(QDir::listSeparator()));
        if (debugging) {
            plan.arguments = interpreterArguments + QStringList{"-m", "debugpy.adapter"};
            plan.adapterId = "python";
            auto debugEnvironment = c.environment;
            debugEnvironment["PYTHONPATH"] = plan.environment.value("PYTHONPATH");
            plan.debugArguments = {{module ? "module" : "program", target},
                                   {"python", interpreter},
                                   {"args", QJsonArray::fromStringList(c.arguments)},
                                   {"cwd", plan.cwd},
                                   {"env", debugEnvironment},
                                   {"console", "internalConsole"},
                                   {"stopOnEntry", false}};
            if (!interpreterArguments.isEmpty())
                plan.debugArguments["pythonArgs"] = QJsonArray::fromStringList(interpreterArguments);
        } else {
            plan.arguments = interpreterArguments;
            if (module)
                plan.arguments << "-m";
            plan.arguments << target;
            plan.arguments += c.arguments;
        }
    } else if (t.id == "builtin.executable") {
        auto program = projectPath(root, option("program"));
        if (!QFileInfo(program).isFile())
            return fail("可执行文件不存在。");
        plan.program = program;
        plan.arguments = c.arguments;
        if (debugging) {
            plan.program = option("adapter", "lldb-dap");
            plan.arguments.clear();
            plan.adapterId = "lldb";
            plan.debugArguments = {{"program", program},
                                   {"args", QJsonArray::fromStringList(c.arguments)},
                                   {"cwd", plan.cwd},
                                   {"env", c.environment},
                                   {"stopOnEntry", false}};
        }
    }
    if (!QFileInfo(plan.cwd).isDir())
        return fail("Working directory 不存在。");
    if (plan.program.isEmpty() || !clean(plan.program))
        return fail("启动程序无效。");
    if (!QDir::isAbsolutePath(plan.program) && plan.program.contains('/'))
        plan.program = projectPath(root, plan.program);
    if (QDir::isAbsolutePath(plan.program) && !QFileInfo(plan.program).isFile())
        return fail("启动程序不存在：" + plan.program);
    if (!QDir::isAbsolutePath(plan.program) && executable(plan.program).isEmpty())
        return fail("找不到启动程序：" + plan.program);
    for (const auto &key : plan.environment.keys())
        if (key.isEmpty() || key.contains('=') || !clean(key) || !clean(plan.environment.value(key)))
            return fail("启动环境变量无效。");
    for (auto arg : plan.arguments)
        if (!clean(arg))
            return fail("参数不能包含 NUL。");
    return plan;
}
} // namespace launches
