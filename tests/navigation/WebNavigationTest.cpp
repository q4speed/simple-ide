// SPDX-License-Identifier: GPL-3.0-only
#include "languageregistry.h"
#include "navigation.h"
#include "webaliases.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
void put(const QString &path, const QString &text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "write fixture");
    file.write(text.toUtf8());
}
bool await(std::function<bool()> fn, int limit = 20000) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!fn() && elapsed.elapsed() < limit)
        QTest::qWait(10);
    return fn();
}
void configuration(const QString &root) {
    const QHash<QString, QString> languagesByFile{
        {"main.js", "javascript"},       {"main.cjs", "javascript"},      {"main.mjs", "javascript"},
        {"main.jsx", "javascriptreact"}, {"main.ts", "typescript"},       {"main.mts", "typescript"},
        {"main.cts", "typescript"},      {"main.tsx", "typescriptreact"}, {"App.vue", "vue"}};
    for (auto it = languagesByFile.begin(); it != languagesByFile.end(); ++it) {
        auto profile = navigation::profile(it.key());
        check(profile.id == "javascript" && profile.language == it.value(),
              "web extensions share service with correct language IDs");
    }
    auto sdk = root + "/node_modules/typescript/lib";
    auto plugin = root + "/node_modules/@vue/typescript-plugin";
    put(sdk + "/tsserver.js", "// fixture");
    put(sdk + "/typescript.js", "// fixture");
    put(plugin + "/package.json", "{\"name\":\"@vue/typescript-plugin\"}");
    auto server = navigation::server(navigation::profile("App.vue"), root + "/nested");
    check(server.configurationError.isEmpty() &&
              server.initialization["tsserver"].toObject()["path"].toString() == sdk + "/tsserver.js" &&
              server.initialization["plugins"].toArray().first().toObject()["location"].toString() == plugin,
          "SDK and plugin discovered from ancestor project dependencies");
    check(server.initialization["disableAutomaticTypingAcquisition"].toBool() &&
              server.initialization["tsserver"].toObject()["useSyntaxServer"].toString() == "never",
          "shared navigation service avoids extra syntax server and automatic package installs");
    QSettings settings;
    settings.setValue("navigation/servers/javascript/typescriptSdk", root + "/invalid-sdk");
    check(!navigation::server(navigation::profile("main.ts"), root).configurationError.isEmpty(),
          "invalid explicit SDK reports configuration error");
    settings.remove("navigation/servers/javascript/typescriptSdk");
    settings.setValue("navigation/servers/javascript/vuePlugin", root + "/invalid-plugin");
    check(!navigation::server(navigation::profile("App.vue"), root).configurationError.isEmpty(),
          "invalid explicit Vue plugin reports configuration error");
    settings.remove("navigation");
    QDir().mkpath(root + "/src");
    put(root + "/vite.config.js", "throw new Error('never execute');\nexport default {resolve:{alias:{\n// "
                                  "'@old': path.resolve('./src'),\n'@': path.resolve('./src'), 'dynamic': "
                                  "makeAlias(), '@lib': resolve(__dirname, 'src')\n}}};");
    auto aliases = navigation::staticViteAliases(root);
    check(aliases["@/*"].toArray().first().toString() == root + "/src/*" && aliases.contains("@lib/*") &&
              !aliases.contains("@old/*") && !aliases.contains("dynamic/*"),
          "Vite literal aliases parsed without execution or guessing dynamic values");
    auto viteServer = navigation::server(navigation::profile("main.js"), root);
    check(!viteServer.setupCommand.isEmpty(),
          "Vite aliases configure inferred projects through an initialization barrier");
    navigation::Client policy(viteServer, root);
    check(policy.restartRequired({{root + "/vite.config.js", 2}}) &&
              !policy.restartRequired({{root + "/src/helper.js", 2}}),
          "configuration restart policy is distinct from ordinary edits");
}
void real(const QString &root, const QString &node, const QString &cli, const QString &sdk,
          const QString &plugin, bool inferred = false) {
    QSettings settings;
    settings.setValue("navigation/servers/javascript/program", node);
    settings.setValue("navigation/servers/javascript/arguments", QStringList{cli, "--stdio"});
    settings.setValue("navigation/servers/javascript/typescriptSdk", sdk);
    settings.setValue("navigation/servers/javascript/vuePlugin", plugin);
    QString modules = QFileInfo(QDir(sdk).absoluteFilePath("../..")).absoluteFilePath();
    auto config = QJsonObject{
        {"compilerOptions", QJsonObject{{"allowJs", true},
                                        {"checkJs", true},
                                        {"module", "ESNext"},
                                        {"target", "ESNext"},
                                        {"moduleResolution", "Bundler"},
                                        {"jsx", "preserve"},
                                        {"baseUrl", "."},
                                        {"paths", QJsonObject{{"@/*", QJsonArray{"src/*"}},
                                                              {"vue", QJsonArray{modules + "/vue"}}}}}},
        {"include", QJsonArray{"src/**/*"}}};
    if (!inferred)
        put(root + "/tsconfig.json", QJsonDocument(config).toJson());
    else {
        put(root + "/vite.config.js",
            "import path from 'path'; export default {resolve:{alias:{'@':path.resolve('./src')}}};");
        QJsonObject vue{{"name", "vue"}, {"version", "3.5.26"}, {"types", "index.d.ts"}};
        put(root + "/node_modules/vue/package.json", QJsonDocument(vue).toJson());
        put(root + "/node_modules/vue/index.d.ts", "export * from '" + QDir::cleanPath(modules + "/vue/dist/vue") + "';\n");
    }
    QHash<QString, QString> text{
        {"src/helper.ts",
         "export interface Person { name: string }\nexport function greet(name: string) { return name; }\n"},
        {"src/lib.js", "export function double(value) { return value * 2; }\n"},
        {"src/main.js", "import { double } from './lib.js';\nconst s='中文😀'; console.log(double(2));\n"},
        {"src/main.ts", "import { greet, type Person } from '@/helper';\nconst person: Person = { name: 'Hi' "
                        "};\ngreet(person.name);\n"},
        {"src/View.tsx",
         "import { greet } from '@/helper';\ngreet('Hello');\nexport const View = () => <div/>;\n"},
        {"src/Child.vue", "<script setup lang=\"ts\">\ndefineProps<{msg: "
                          "string}>();\n</script>\n<template><span>{{msg}}</span></template>\n"},
        {"src/App.vue", "<script setup lang=\"ts\">\nimport { greet, type Person } from '@/helper';\nimport "
                        "Child from './Child.vue';\nconst person: Person = { name: 'Hi' "
                        "};\ngreet(person.name);\n</script>\n<template><Child :msg=\"greet(person.name)\" "
                        "/>{{person.name}}</template>\n"},
        {"src/Options.vue",
         "<script>\nexport default { methods: { sayHello() { return 'hi'; } } "
         "};\n</script>\n<template><button @click=\"sayHello\">Hello</button></template>\n"},
        {"src/import-vue.js", "import Child from './Child.vue';\nconsole.log(Child);\n"},
        {"javascript/jsconfig.json", "{\"compilerOptions\":{\"baseUrl\":\".\",\"paths\":{\"@js/*\":[\"src/"
                                     "*\"]}},\"include\":[\"src/**/*\"]}"},
        {"javascript/src/util/index.js", "export function helper() { return 42; }\n"},
        {"javascript/src/use.js", "import { helper } from '@js/util';\nhelper();\n"},
        {"common/helper.cjs", "exports.value = function value() { return 1; };\n"},
        {"common/main.cjs", "const lib = require('./helper.cjs');\nlib.value();\n"}};
    for (auto it = text.begin(); it != text.end(); ++it)
        put(root + "/" + it.key(), it.value());
    auto resolved = navigation::server(navigation::profile("App.vue"), root);
    check(resolved.configurationError.isEmpty(), "valid web service configuration");
    navigation::Client client(resolved, root);
    auto open = [&](QString name) {
        client.update(root + "/" + name, text[name], navigation::profile(name).language);
    };
    open("src/main.js");
    open("src/main.ts");
    open("src/View.tsx");
    open("src/App.vue");
    open("src/Child.vue");
    open("src/Options.vue");
    open("src/import-vue.js");
    open("javascript/src/use.js");
    open("common/main.cjs");
    auto query = [&](QString name, int line, QString symbol, QString target, int targetLine,
                     bool type = false) {
        bool done = false;
        navigation::Reply reply;
        int column = text[name].split('\n')[line].indexOf(symbol);
        check(column >= 0, "query symbol fixture");
        QElapsedTimer elapsed;
        elapsed.start();
        client.query(root + "/" + name, line, column + 1, type, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }), "web definition completes");
        if (!reply.error.isEmpty())
            qWarning() << reply.error;
        bool matched = false;
        for (const auto &location : reply.locations)
            matched |= QFileInfo(location.path).canonicalFilePath() ==
                           QFileInfo(root + "/" + target).canonicalFilePath() &&
                       location.line == targetLine;
        if (!matched) {
            qWarning() << name << line << symbol << "expected" << target << targetLine << "error"
                       << reply.error;
            for (const auto &location : reply.locations)
                qWarning() << location.path << location.line << location.column;
        }
        check(reply.error.isEmpty() && matched, "web definition maps to expected original source");
        qInfo() << name << symbol << elapsed.elapsed() << "ms";
    };
    query("src/main.js", 1, "double", "src/lib.js", 0);
    query("src/main.ts", 2, "greet", "src/helper.ts", 1);
    query("src/main.ts", 2, "person", "src/helper.ts", 0, true);
    query("src/View.tsx", 1, "greet", "src/helper.ts", 1);
    query("src/App.vue", 4, "greet", "src/helper.ts", 1);
    query("src/App.vue", 6, "greet", "src/helper.ts", 1);
    query("src/App.vue", 6, "Child", "src/Child.vue", 0);
    query("src/App.vue", 6, "person", "src/helper.ts", 0, true);
    query("src/App.vue", 2, "Child.vue", "src/Child.vue", 0);
    query("src/Options.vue", 3, "sayHello", "src/Options.vue", 1);
    query("src/import-vue.js", 1, "Child", "src/Child.vue", 0);
    query("javascript/src/use.js", 1, "helper", "javascript/src/util/index.js", 0);
    query("common/main.cjs", 1, "value", "common/helper.cjs", 0);
    // Mixed language drafts are one analysis session, including Vue template source maps.
    text["src/helper.ts"] = "\n\n" + text["src/helper.ts"];
    open("src/helper.ts");
    query("src/App.vue", 6, "greet", "src/helper.ts", 3);
    text["src/App.vue"].replace("greet(person.name)", "greet('draft')");
    open("src/App.vue");
    query("src/App.vue", 6, "greet", "src/helper.ts", 3);
    // An AI writing a closed dependency must invalidate its old definition line.
    client.closeDocument(root + "/src/helper.ts");
    text["src/helper.ts"] = "\n" + text["src/helper.ts"];
    put(root + "/src/helper.ts", text["src/helper.ts"]);
    client.filesChanged({{root + "/src/helper.ts", 2}});
    query("src/App.vue", 6, "greet", "src/helper.ts", 4);
    // Cancel an older lookup and resubmit current content without using its callback.
    bool stale = false;
    client.query(root + "/src/main.js", 1, 32, false, [&](auto) { stale = true; });
    client.cancel();
    query("src/main.js", 1, "double", "src/lib.js", 0);
    check(!stale, "canceled web result ignored");
    client.stop();
    check(await([&] { return !client.running(); }), "web language service reaped");
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE.WebNavigationTest");
    QTemporaryDir settings, workspace;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    languages::reload();
    try {
        configuration(workspace.path());
        if (argc == 5) {
            QTemporaryDir project;
            real(QFileInfo(project.path()).canonicalFilePath(), QString::fromLocal8Bit(argv[1]),
                 QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]),
                 QString::fromLocal8Bit(argv[4]));
            QTemporaryDir inferred;
            real(QFileInfo(inferred.path()).canonicalFilePath(), QString::fromLocal8Bit(argv[1]),
                 QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]),
                 QString::fromLocal8Bit(argv[4]), true);
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
