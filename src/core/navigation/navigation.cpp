// SPDX-License-Identifier: GPL-3.0-only
#include "navigation.h"
#include "languageregistry.h"
#include "webservice.h"
namespace navigation {
QList<Profile> builtinProfiles() {
    return {{"cpp", "C / C++", "cpp", "clangd", {"--background-index", "--clang-tidy=false", "-j=2"}, {}, {}},
            {"python", "Python", "python", "pyright-langserver", {"--stdio"}, {}, {}},
            {"javascript",
             "JS / TS / Vue",
             "javascript",
             "typescript-language-server",
             {"--stdio"},
             {{"disableAutomaticTypingAcquisition", true},
              {"maxTsServerMemory", 1024},
              {"tsserver", QJsonObject{{"useSyntaxServer", "never"}, {"logVerbosity", "off"}}}},
             {}}};
}
static Profile declaredProfile(const languages::Definition &definition) {
    auto object = definition.languageServer;
    Profile result{definition.id,
                   definition.name,
                   object["languageId"].toString(definition.id),
                   object["program"].toString(),
                   {},
                   object["initializationOptions"].toObject(),
                   object["settings"].toObject()};
    for (auto value : object["arguments"].toArray())
        result.arguments << value.toString();
    if (result.program.startsWith("./"))
        result.program = QDir(definition.source).filePath(result.program.mid(2));
    return result;
}

QList<ServerSettings> serverSettings(const QString &root) {
    QList<ServerSettings> result;
    for (const auto &profile : builtinProfiles()) {
        ServerSettings server{profile, {}, {}};
        const auto key = "navigation/servers/" + profile.id + "/";
        if (profile.id == "cpp")
            server.help = "C/C++ 的准确性依赖编译配置。优先读取项目或 build 目录中的 "
                          "compile_commands.json；其他位置可用 --compile-commands-dir 参数指定。";
        else if (profile.id == "python")
            server.fields = {{interpreterKey(root), "项目 Python 解释器",
                              "自动使用项目 .venv；也可填写其他解释器的路径", "pythonInterpreter"}};
        else if (profile.id == "javascript") {
            server.fields = {{key + "typescriptSdk", "TypeScript SDK",
                              "自动查找项目或服务目录中的 typescript/lib", "typescriptSdk"},
                             {key + "vuePlugin", "Vue 插件", "自动查找 @vue/typescript-plugin", "vuePlugin"}};
            server.help = "JS、TS 和 Vue 共用服务。路径别名读取 tsconfig.json / jsconfig.json；"
                          "Vue 需要官方 @vue/typescript-plugin。";
        }
        result.append(server);
    }
    for (const auto &definition : languages::registry().definitions())
        if (!definition.languageServer.isEmpty())
            result.append(ServerSettings{declaredProfile(definition), {}, {}});
    return result;
}

Profile profile(QString path) {
    auto definition = languages::registry().match(path);
    if (definition.id.isEmpty())
        return {};
    if (!definition.languageServer.isEmpty())
        return declaredProfile(definition);
    auto extension = QFileInfo(path).suffix().toLower();
    for (const auto &result : builtinProfiles())
        if (definition.id == result.id || (definition.id == "vue" && result.id == "javascript")) {
            if (result.id == "cpp" &&
                !QStringList{"c", "h", "cpp", "cc", "cxx", "hpp", "hh", "hxx"}.contains(extension))
                return {};
            auto copy = result;
            if (extension == "c")
                copy.language = "c";
            if (result.id == "javascript") {
                if (definition.id == "vue")
                    copy.language = "vue";
                else if (QStringList{"ts", "mts", "cts"}.contains(extension))
                    copy.language = "typescript";
                else if (extension == "tsx")
                    copy.language = "typescriptreact";
                else if (extension == "jsx")
                    copy.language = "javascriptreact";
            }
            return copy;
        }
    return {};
}
QString interpreterKey(const QString &root) {
    return "navigation/projects/" +
           QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex()) +
           "/pythonInterpreter";
}
Server server(const Profile &profile, const QString &root) {
    QSettings settings;
    auto key = "navigation/servers/" + profile.id + "/";
    if (!settings.value(key + "enabled", true).toBool())
        return {};
    Server server{profile.id,
                  profile.language,
                  settings.value(key + "program", profile.program).toString(),
                  settings.value(key + "arguments", profile.arguments).toStringList(),
                  profile.initialization,
                  profile.settings};
    if (!QDir::isAbsolutePath(server.program))
        server.program = QStandardPaths::findExecutable(server.program);
    if (server.id == "cpp") {
        server.dependencyChangeOptions = {{"forceRebuild", true}, {"wantDiagnostics", true}};
        server.waitForRefreshDiagnostics = true;
        auto build = QDir(root).filePath("build");
        bool specified = false;
        for (const auto &arg : server.arguments)
            if (arg.startsWith("--compile-commands-dir"))
                specified = true;
        if (!specified && QFileInfo(QDir(build).filePath("compile_commands.json")).isFile())
            server.arguments << "--compile-commands-dir=" + build;
    }
    if (server.id == "python") {
#ifdef Q_OS_WIN
        auto interpreter = QDir(root).filePath(".venv/Scripts/python.exe");
#else
        auto interpreter = QDir(root).filePath(".venv/bin/python");
#endif
        auto configuredInterpreter = settings.value(interpreterKey(root)).toString().trimmed();
        if (!configuredInterpreter.isEmpty())
            interpreter = QDir::isAbsolutePath(configuredInterpreter)
                              ? configuredInterpreter
                              : QDir(root).filePath(configuredInterpreter);
        QJsonObject python = server.settings["python"].toObject();
        if (QFileInfo(interpreter).isFile() && !python.contains("pythonPath"))
            python["pythonPath"] = interpreter;
        auto analysis = python["analysis"].toObject();
        if (!analysis.contains("diagnosticMode"))
            analysis["diagnosticMode"] = "openFilesOnly";
        if (!analysis.contains("extraPaths")) {
            QJsonArray paths{root};
            if (QFileInfo(QDir(root).filePath("src")).isDir())
                paths << QDir(root).filePath("src");
            analysis["extraPaths"] = paths;
        }
        python["analysis"] = analysis;
        server.settings["python"] = python;
    }
    if (server.id == "javascript")
        configureWebService(server, root);
    for (auto &argument : server.arguments)
        argument.replace("${projectRoot}", root);
    return server;
}
LocalLink localLink(QString file, QString line, int column, QString root) {
    LocalLink result;
    QString value;
    int start = -1, end = -1;
    auto suffix = QFileInfo(file).suffix().toLower();
    auto choose = [&](QRegularExpression expression, int group) {
        auto matches = expression.globalMatch(line);
        while (matches.hasNext()) {
            auto match = matches.next();
            if (column >= match.capturedStart(group) && column < match.capturedEnd(group)) {
                value = match.captured(group);
                start = match.capturedStart(group);
                end = match.capturedEnd(group);
                return true;
            }
        }
        return false;
    };
    if (QStringList{"md", "markdown", "mdown"}.contains(suffix))
        choose(QRegularExpression(R"(!?\[[^\]]*\]\(([^\s)]+)\))"), 1);
    else if (QStringList{"c", "h", "cpp", "hpp", "cc", "hh", "cxx", "hxx"}.contains(suffix))
        choose(QRegularExpression(R"(^\s*#\s*include\s*["<]([^">]+)[">])"), 1);
    else if (QStringList{"html", "htm", "vue", "xml"}.contains(suffix))
        choose(QRegularExpression(R"re(\b(?:src|href)\s*=\s*["']([^"']+)["'])re"), 1);
    if (value.isEmpty())
        return result;
    QUrl url(value);
    if (!url.scheme().isEmpty() || value.startsWith("//"))
        return result;
    value = QUrl::fromPercentEncoding(value.section('#', 0, 0).toUtf8());
    if (value.isEmpty())
        value = QFileInfo(file).fileName();
    QStringList candidates{QDir(QFileInfo(file).absolutePath()).filePath(value), QDir(root).filePath(value)};
    for (auto candidate : candidates) {
        candidate = QDir::cleanPath(candidate);
        if (QFileInfo(candidate).isFile()) {
            bool duplicate = false;
            for (auto target : result.targets)
                if (target.path == candidate)
                    duplicate = true;
            if (!duplicate)
                result.targets << Location{candidate, 0, 0};
        }
    }
    if (!result.targets.isEmpty()) {
        result.start = start;
        result.end = end;
    }
    return result;
}
} // namespace navigation
