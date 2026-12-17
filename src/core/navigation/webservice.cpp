// SPDX-License-Identifier: GPL-3.0-only
#include "webservice.h"
#include "webaliases.h"
namespace navigation {
namespace {
QStringList moduleRoots(const Server &server, const QString &root) {
    QStringList result;
    QDir project(root);
    for (int depth = 0; depth < 32; ++depth) {
        result << project.filePath("node_modules");
        if (!project.cdUp())
            break;
    }
    auto addService = [&](QString file) {
        file = QFileInfo(file).canonicalFilePath();
        if (file.isEmpty())
            return;
        QDir directory(QFileInfo(file).absolutePath());
        for (int depth = 0; depth < 16; ++depth) {
            if (directory.dirName() == "node_modules") {
                result << directory.absolutePath();
                break;
            }
            if (!directory.cdUp())
                break;
        }
    };
    addService(server.program);
    for (const auto &argument : server.arguments)
        if (QDir::isAbsolutePath(argument))
            addService(argument);
    result << QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                  .filePath("SimpleIDE/language-services/node_modules");
    result.removeDuplicates();
    return result;
}
QString sdkDirectory(QString candidate) {
    if (QFileInfo(candidate).isFile())
        candidate = QFileInfo(candidate).absolutePath();
    if (QFileInfo(QDir(candidate).filePath("lib/tsserver.js")).isFile())
        candidate = QDir(candidate).filePath("lib");
    if (!QFileInfo(QDir(candidate).filePath("tsserver.js")).isFile() ||
        !QFileInfo(QDir(candidate).filePath("typescript.js")).isFile())
        return {};
    return QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());
}
bool vuePlugin(const QString &candidate) {
    QFile manifest(QDir(candidate).filePath("package.json"));
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 1024 * 1024)
        return false;
    return QJsonDocument::fromJson(manifest.readAll()).object()["name"].toString() ==
           "@vue/typescript-plugin";
}
} // namespace
void configureWebService(Server &server, const QString &root) {
    const QString key = "navigation/servers/javascript/";
    QSettings settings;
    const auto modules = moduleRoots(server, root);
    server.restartOnChange = viteConfigurationFiles(root);
    auto aliases = staticViteAliases(root);
    if (!aliases.isEmpty()) {
        // Only inferred projects use these options; real tsconfig/jsconfig files remain authoritative.
        QJsonObject options{{"allowJs", true},
                            {"allowNonTsExtensions", true},
                            {"allowSyntheticDefaultImports", true},
                            {"resolveJsonModule", true},
                            {"module", "esnext"},
                            {"moduleResolution", "bundler"},
                            {"target", "esnext"},
                            {"jsx", "preserve"},
                            {"baseUrl", root},
                            {"paths", aliases}};
        server.setupCommand = {{"command", "typescript.tsserverRequest"},
                               {"arguments", QJsonArray{"compilerOptionsForInferredProjects",
                                                        QJsonObject{{"options", options}}}}};
    }
    auto configuredSdk = settings.value(key + "typescriptSdk").toString().trimmed();
    QString sdk;
    if (!configuredSdk.isEmpty()) {
        sdk = sdkDirectory(configuredSdk);
        if (sdk.isEmpty()) {
            server.configurationError =
                "TypeScript SDK 路径无效，需要包含 tsserver.js 和 typescript.js 的 lib 目录。";
            return;
        }
    } else
        for (const auto &directory : modules) {
            sdk = sdkDirectory(QDir(directory).filePath("typescript/lib"));
            if (!sdk.isEmpty())
                break;
        }
    auto tsserver = server.initialization["tsserver"].toObject();
    if (!sdk.isEmpty() && !tsserver.contains("path"))
        tsserver["path"] = QDir(sdk).filePath("tsserver.js");
    server.initialization["tsserver"] = tsserver;

    auto configuredPlugin = settings.value(key + "vuePlugin").toString().trimmed();
    QString plugin;
    if (!configuredPlugin.isEmpty()) {
        if (!vuePlugin(configuredPlugin)) {
            server.configurationError = "Vue 插件路径无效，请选择 @vue/typescript-plugin 的包目录。";
            return;
        }
        plugin = QFileInfo(configuredPlugin).absoluteFilePath();
    } else
        for (const auto &directory : modules) {
            auto candidate = QDir(directory).filePath("@vue/typescript-plugin");
            if (vuePlugin(candidate)) {
                plugin = candidate;
                break;
            }
        }
    auto plugins = server.initialization["plugins"].toArray();
    bool registered = false;
    for (auto value : plugins)
        registered |= value.toObject()["name"].toString() == "@vue/typescript-plugin";
    if (!registered && !plugin.isEmpty()) {
        plugins << QJsonObject{
            {"name", "@vue/typescript-plugin"}, {"location", plugin}, {"languages", QJsonArray{"vue"}}};
        registered = true;
    }
    server.initialization["plugins"] = plugins;
    if (server.language == "vue" && !registered)
        server.configurationError =
            "Vue 跳转需要 @vue/typescript-plugin，请在“导航 → 语言服务 → JS / TS / Vue”中选择插件目录。";
}
} // namespace navigation
