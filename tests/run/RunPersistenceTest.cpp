// SPDX-License-Identifier: GPL-3.0-only
#include "configstore.h"
#include "run/runcontroller.h"
#include <QtTest>
#include <stdexcept>
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> test) {
    QElapsedTimer timer;
    timer.start();
    while (!test() && timer.elapsed() < 6000)
        QTest::qWait(20);
    return test();
}
void put(QString path, QByteArray text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(text) == text.size(), "fixture file");
}
QByteArray read(QString path) {
    QFile f(path);
    check(f.open(QIODevice::ReadOnly), "read fixture");
    return f.readAll();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc == 5 && QString::fromLocal8Bit(argv[1]) == "--verify") {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("SimpleIDE.RunPersistenceTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromLocal8Bit(argv[4]));
        QWidget owner;
        RunController controller(&owner);
        controller.setProject(QString::fromLocal8Bit(argv[2]));
        return controller.selectedId() == QString::fromLocal8Bit(argv[3]) && controller.canRun() ? 0 : 8;
    }
    QTemporaryDir a, b, c, settings;
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("SimpleIDE.RunPersistenceTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    const bool npm = argc > 2;
    if (npm)
        qputenv("PATH", QFile::encodeName(QFileInfo(QString::fromLocal8Bit(argv[1])).absolutePath()) +
                            QDir::listSeparator().toLatin1() + qgetenv("PATH"));
    const QByteArray package = R"({"scripts":{"dev":"echo DEV","build":"echo BUILD"}})";
    for (const auto &root : QStringList{a.path(), b.path(), c.path()})
        put(root + "/package.json", package);
    auto entry = [&](QString root, QString name = "dev") {
        if (npm)
            for (const auto &e :
                 launches::npmEntries(root + "/package.json", QString::fromUtf8(package)).entries)
                if (e.name == name)
                    return e;
        launches::Entry e;
        e.file = root + "/package.json";
        e.id = name;
        e.name = name;
        e.type = "builtin.command";
        e.options = {{"command", "\"" + app.applicationFilePath() + "\" " + name}};
        return e;
    };
    auto selector = [](RunController &controller) {
        return qobject_cast<QComboBox *>(controller.selector());
    };
    auto action = npm ? launches::EntryAction::Debug : launches::EntryAction::Run;
    try {
        {
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(a.path());
            auto path = a.filePath("tool");
            QString line = "#!/usr/bin/env python3";
            controller.setCurrentFile(path, line);
            auto entry = launches::scriptEntries(path, line + "\nprint(1)").entries.first();
            auto config = launches::currentFileConfig(path, line);
            check(controller.canRun() && controller.canDebug() && config.options == entry.options &&
                      config.type == entry.type,
                  "shebang agrees across entry points");
            controller.setCurrentFile(path, "#!/bin/sh");
            check(controller.canRun() && !controller.canDebug(), "changed first line refreshes capabilities");
        }
#ifndef Q_OS_WIN
        {
            QTemporaryDir dir;
            QWidget owner;
            auto oldPath = dir.filePath("old/run.sh"), newPath = dir.filePath("new/run.sh");
            QString text = "#!/bin/sh\necho OK";
            put(oldPath, text.toUtf8());
            RunController controller(&owner);
            controller.setProject(dir.path());
            int started = 0;
            controller.execute = [&](auto, auto) { ++started; };
            controller.entry(launches::scriptEntries(oldPath, text).entries.first(),
                             launches::EntryAction::Run);
            check(await([&] { return started == 1; }), "save script on first launch");
            auto id = controller.selectedId();
            check(QDir(dir.path()).rename("old", "new"), "rename script directory");
            controller.renamed(dir.filePath("old"), dir.filePath("new"));
            RunController restored(&owner);
            restored.setProject(dir.path());
            restored.execute = [&](auto config, auto plan) {
                check(config.id == id && plan.arguments.contains(newPath), "reuse renamed script");
                ++started;
            };
            restored.run();
            check(await([&] { return started == 2; }), "renamed launch after restart");
            restored.entry(launches::scriptEntries(newPath, text).entries.first(),
                           launches::EntryAction::Run);
            check(await([&] { return started == 3; }) &&
                      launches::Store(dir.path()).load().configs.size() == 1,
                  "renamed gutter reuses configuration");
        }
#endif
        QString savedId;
        {
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(a.path());
            int executed = 0;
            controller.execute = [&](auto, auto plan) {
                check(plan.debug == npm, "debug mode preserved");
                ++executed;
            };
            controller.entry(entry(a.path()), action);
            check(await([&] { return executed == 1; }), "launch preparation completes");
            savedId = controller.selectedId();
            check(selector(controller)->currentData().toString() == savedId &&
                      !selector(controller)->currentText().contains("temporary"),
                  "used entry becomes persistent named configuration");
            check(launches::Store(a.path()).load().configs.size() == 1, "auto configuration stored locally");
            check(!QFile::exists(launches::Store(a.path()).projectFile()),
                  "launch never creates project configuration file");
        }
        QSettings().sync();
        QProcess cold;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        cold.setProcessEnvironment(env);
        cold.start(app.applicationFilePath(), {"--verify", a.path(), savedId, settings.path()});
        check(cold.waitForFinished(8000) && cold.exitCode() == 0,
              "a separate application process restores saved configuration and selected id");
        {
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(a.path());
            check(controller.selectedId() == savedId && controller.canRun() &&
                      (!npm || controller.canDebug()),
                  "new controller restores configuration and selection without opening source");
            auto store = launches::Store(a.path());
            auto state = store.load();
            auto configs = state.configs;
            configs[0].name = "custom dev";
            configs[0].environment = {{"PERSIST_ME", "kept"}};
            configs[0].arguments = {"--custom"};
            check(store.saveLocal(state, configs).isEmpty(), "persist customized runtime parameters");
            controller.refreshProviders();
            int executed = 0;
            controller.execute = [&](auto config, auto) {
                check(config.name == "custom dev" && config.environment["PERSIST_ME"] == "kept" &&
                          config.arguments == QStringList{"--custom"},
                      "gutter reuses customized saved parameters");
                ++executed;
            };
            controller.entry(entry(a.path()), action);
            check(await([&] { return executed == 1; }), "repeat source run");
            check(store.load().configs.size() == 1, "repeat run does not duplicate configuration");
            controller.setProject(b.path());
            check(selector(controller)->currentData() == "@file", "project switch clears previous selection");
            controller.execute = [&](auto, auto) { ++executed; };
            controller.entry(entry(b.path()), action);
            check(await([&] { return executed == 2; }), "second project config launches");
            auto secondId = controller.selectedId();
            check(secondId != savedId, "entry identities isolated by project");
            controller.setProject(a.path());
            check(controller.selectedId() == savedId, "switch back restores first project selection");
            // Explicitly choosing dynamic Current File must override the remembered profile.
            selector(controller)->setCurrentIndex(0);
            QMetaObject::invokeMethod(selector(controller), "activated", Q_ARG(int, 0));
            controller.setProject(b.path());
            check(controller.selectedId() == secondId, "second selection retained");
            controller.setProject(a.path());
            check(selector(controller)->currentData() == "@file", "Current File selection is remembered too");
            controller.setCurrentFile(app.applicationFilePath());
            controller.run(false);
            check(await([&] { return executed == 3; }), "Current File run launches");
            check(controller.selectedId().startsWith("current-file:"),
                  "Current File run retains concrete runnable config");
        }
        {
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(c.path());
            controller.beforeRun = [] { return false; };
            controller.entry(entry(c.path()), action);
            QTest::qWait(50);
            check(launches::Store(c.path()).load().configs.isEmpty(),
                  "cancel before run never persists an unwanted configuration");
        }
        {
            auto store = launches::Store(a.path());
            auto state = store.load();
            auto variant = state.configs.first();
            variant.id = "preferred-variant";
            variant.name = "Preferred dev";
            auto configs = state.configs;
            configs << variant;
            check(store.saveLocal(state, configs).isEmpty(), "save second parameter variant");
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(a.path());
            auto combo = selector(controller);
            const int row = combo->findData(variant.id);
            check(row >= 0, "variant visible");
            combo->setCurrentIndex(row);
            QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, row));
            int executed = 0;
            controller.execute = [&](auto config, auto) {
                check(config.id == variant.id,
                      "selected variant takes priority over another profile for same script");
                ++executed;
            };
            controller.entry(entry(a.path()), action);
            check(await([&] { return executed == 1; }), "preferred variant used by gutter");
        }
        {
            launches::Config shared;
            shared.id = "shared";
            shared.name = "Shared";
            shared.type = "builtin.command";
            shared.options = {{"command", "echo shared"}};
            auto file = launches::Store(a.path()).projectFile();
            auto bytes = QByteArray(" \n") +
                         QJsonDocument(QJsonObject{{"version", 1},
                                                   {"metadata", "preserve"},
                                                   {"configurations", QJsonArray{launches::encode(shared)}}})
                             .toJson();
            put(file, bytes);
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(a.path());
            int executed = 0;
            controller.execute = [&](auto, auto) { ++executed; };
            controller.entry(entry(a.path(), "build"), action);
            check(await([&] { return executed == 1; }),
                  "new generated configuration launches alongside shared profiles");
            check(read(file) == bytes, "auto persistence leaves shared project config bytes untouched");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
