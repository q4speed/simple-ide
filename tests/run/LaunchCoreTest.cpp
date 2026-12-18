// SPDX-License-Identifier: GPL-3.0-only
#include "configstore.h"
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void put(QString file, QByteArray bytes) {
    QFile f(file);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
}
QJsonObject readInput() {
    QFile in;
    check(in.open(stdin, QIODevice::ReadOnly), "open provider input");
    return QJsonDocument::fromJson(in.readAll()).object();
}
void output(QJsonObject value) {
    QTextStream(stdout) << QJsonDocument(value).toJson(QJsonDocument::Compact) << Qt::endl;
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc > 1 && QString(argv[1]).endsWith("provider.entry")) {
        auto q = readInput();
        auto action = q["action"].toString();
        if (action == "choices")
            output({{"choices", QJsonArray{"alpha", "beta"}}});
        else if (action == "discover")
            output({{"entries", QJsonArray{QJsonObject{{"id", "test"},
                                                       {"name", "Task"},
                                                       {"start", 0},
                                                       {"end", 1},
                                                       {"options", QJsonObject{}}}}}});
        else
            output({{"program", app.applicationFilePath()},
                    {"arguments", QJsonArray{"--echo", "plugin"}},
                    {"cwd", q["root"]}});
        return 0;
    }
    if (argc > 1 && QString(argv[1]) == "--echo") {
        output({{"args", QJsonArray::fromStringList(app.arguments().mid(2))},
                {"cwd", QDir::currentPath()},
                {"env", qEnvironmentVariable("IDE_LAUNCH_TEST")}});
        return 0;
    }
    try {
        QTemporaryDir root, storage, extension;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, storage.path());
        QCoreApplication::setOrganizationName("SimpleIDE.LaunchCoreTest");
        auto source = QString::fromUtf8("{\n\"name\":\"中文 scripts: "
                                        "dev\",\n\"nested\":{\"scripts\":{\"false\":\"no\"}},\n\"scripts\":{"
                                        "\n\"dev\":\"echo test\",\n\"build\":\"echo build\"}\n}");
        auto discovery = launches::npmEntries(root.filePath("package.json"), source);
        check(discovery.error.isEmpty() && discovery.entries.size() == 2,
              "only root scripts properties are entries");
        check(discovery.entries[0].name == "dev" && discovery.entries[0].line == 4 &&
                  source.mid(discovery.entries[0].start,
                             discovery.entries[0].end - discovery.entries[0].start) == "\"dev\"",
              "source offsets and zero-based line");
        check(launches::npmEntries("package.json", "{\"scripts\":{").entries.isEmpty(),
              "incomplete source has no markers");
        check(
            launches::npmEntries("package.json", "{\"scripts\":{\"x\":\"a\",\"x\":\"b\"}}").entries.isEmpty(),
            "duplicate keys are not ambiguous launch points");
        const auto escaped = launches::npmEntries("package.json",
            R"json({"scripts":{"de\u0076":"echo \"ok\"","build":"echo \\\\"}})json");
        check(escaped.entries.size() == 2 && escaped.entries.first().name == "dev" &&
              escaped.entries.last().name == "build", "decode keys and skip escaped script bodies");
        check(launches::npmEntries("other.json", source).entries.isEmpty(),
              "no recognition by content alone");
        launches::Registry registry;
        launches::Config command;
        command.id = "command";
        command.name = "Fixture";
        command.type = "builtin.command";
        command.options = {{"command", '"' + app.applicationFilePath() + "\" --echo"}};
        command.arguments = {"a b", "$literal", "semi;colon", "中文"};
        command.environment = {{"IDE_LAUNCH_TEST", "value with spaces"}};
        auto plan = registry.resolve(root.path(), command, false);
        check(plan.error.isEmpty(), qPrintable(plan.error));
        auto result = processes::run({plan.program, plan.arguments, plan.cwd, plan.environment});
        auto echo = QJsonDocument::fromJson(result.out).object();
        check(!result.code && echo["args"].toArray() == QJsonArray::fromStringList(command.arguments) &&
                  QFileInfo(echo["cwd"].toString()).canonicalFilePath() ==
                      QFileInfo(root.path()).canonicalFilePath() &&
                  echo["env"] == "value with spaces",
              "direct command preserves args cwd env without shell expansion");
        check(!registry.resolve(root.path(), command, true).error.isEmpty(), "unsupported debug refused");
        launches::Store store(root.path(), storage.path() + "/config");
        auto initial = store.load();
        check(initial.configs.isEmpty() && initial.error.isEmpty(), "empty store");
        check(store.save(initial, {command}).isEmpty(), "local config saved");
        check(!QFileInfo::exists(store.projectFile()), "local-only config does not create project file");
        auto loaded = store.load();
        check(loaded.configs.size() == 1 && loaded.configs.first().arguments == command.arguments,
              "config roundtrip");
        auto shared = command;
        shared.id = "shared";
        shared.name = "Shared";
        shared.shared = true;
        check(store.save(loaded, {command, shared}).isEmpty() && QFileInfo::exists(store.projectFile()),
              "explicit shared config");
        auto stale = store.load();
        put(store.projectFile(), "{\"version\":999,\"configurations\":[]}");
        check(!store.save(stale, {command}).isEmpty(), "external config edit not overwritten");
        check(!store.load().error.isEmpty(), "future format not rewritten");
        put(extension.filePath("provider.entry"), "fixture");
        QJsonObject manifest{
            {"apiVersion", 1},
            {"id", "fixture.launch"},
            {"name", "Fixture provider"},
            {"runtime", app.applicationFilePath()},
            {"entry", "provider.entry"},
            {"filenames", QJsonArray{"*.task"}},
            {"fields", QJsonArray{QJsonObject{{"key", "value"}, {"label", "Value"}, {"kind", "choice"}}}}};
        put(extension.filePath("launch.json"), QJsonDocument(manifest).toJson());
        launches::Registry external({extension.path()});
        check(external.errors().isEmpty() && external.types().size() == registry.types().size()+1,
              "external run type loaded without Qt ABI");
        auto plugin = command;
        plugin.type = "fixture.launch";
        auto pluginPlan = external.resolve(root.path(), plugin, false);
        check(pluginPlan.error.isEmpty() && pluginPlan.arguments == QStringList{"--echo", "plugin"},
              "external resolve returns launch plan");
        QString choiceError;
        check(external.choices(plugin, root.path(), "value", choiceError) == QStringList{"alpha", "beta"} &&
                  choiceError.isEmpty(),
              "dynamic choices");
        check(external.discover("example.task", "x").entries.size() == 1, "external discovery");
        auto node = QStandardPaths::findExecutable("node"), npm = QStandardPaths::findExecutable("npm");
        if (!node.isEmpty() && !npm.isEmpty()) {
            QDir().mkpath(root.filePath("web folder"));
            auto package = root.filePath("web folder/package.json");
            put(package,
                R"json({"scripts":{"predev":"node -e \"process.stdout.write('PRE_OK:')\"","dev":"node -e \"console.log('DEV_OK:'+process.env.IDE_LAUNCH_TEST)\"","postdev":"node -e \"console.log('POST_OK')\""}})json");
            launches::Config npmConfig;
            npmConfig.id = "npm";
            npmConfig.name = "dev";
            npmConfig.type = "builtin.npm";
            npmConfig.options = {{"packageJson", "web folder/package.json"},
                                 {"script", "dev"},
                                 {"manager", "npm"},
                                 {"managerPath", npm},
                                 {"node", node}};
            npmConfig.environment = {{"IDE_LAUNCH_TEST", "env_ok"}};
            auto npmPlan = registry.resolve(root.path(), npmConfig, false);
            check(npmPlan.error.isEmpty() && npmPlan.cwd == root.filePath("web folder"),
                  qPrintable(npmPlan.error));
            auto npmRun = processes::run(
                {npmPlan.program, npmPlan.arguments, npmPlan.cwd, npmPlan.environment, {}, 15000});
            check(!npmRun.code && npmRun.out.contains("PRE_OK") && npmRun.out.contains("DEV_OK:env_ok") &&
                      npmRun.out.contains("POST_OK"),
                  "npm uses actual scripts and lifecycle hooks");
            put(root.filePath("web folder/yarn.lock"), "");
            put(root.filePath("web folder/package-lock.json"), "{}");
            npmConfig.options["manager"] = "auto";
            check(!registry.resolve(root.path(), npmConfig, false).error.isEmpty(),
                  "ambiguous managers require explicit choice");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
