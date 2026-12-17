// SPDX-License-Identifier: GPL-3.0-only
#include "configstore.h"
#include "run/debugsession.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> done, int limit = 6000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < limit)
        QTest::qWait(10);
    return done();
}
void put(QString file, QByteArray bytes) {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    check(f.open(QIODevice::WriteOnly), "write fixture");
    f.write(bytes);
}
launches::Config config(const launches::Entry &entry) {
    launches::Config c;
    c.type = entry.type;
    c.options = entry.options;
    c.id = "test";
    c.name = entry.name;
    return c;
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, settings;
    QCoreApplication::setOrganizationName("SimpleIDE.ScriptTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    workbench::applyStyle(app);
    try {
        launches::Registry registry;
        auto file = root.filePath("server.py");
        QString python = "# if __name__ == '__main__':\ntext = \"\"\"\nif __name__ == '__main__':\n    "
                         "pass\n\"\"\"\ndef nested():\n    if __name__ == '__main__':\n        pass\nif "
                         "(__name__ == \"__main__\"):\n    print('PYTHON_OK')\n";
        put(file, python.toUtf8());
        auto entries = registry.discover(file, python).entries;
        check(entries.size() == 1 && entries[0].line == 8 && entries[0].debug,
              "Python guard ignores comments strings and nested functions");
        const auto local = registry.entryConfig(root.path(), entries.first());
        check(local.options["target"] == "server.py" && local.id.startsWith("entry:") &&
                  registry.matchesEntry(root.path(), local, config(entries.first())),
              "project script is portable and matches its absolute entry");
        auto module = entries.first();
        module.options["targetKind"] = "module";
        module.options["target"] = "wiki_star.server";
        check(registry.entryConfig(root.path(), module).options["target"] == "wiki_star.server",
              "Python module is not a path");
        check(python.mid(entries[0].start, entries[0].end - entries[0].start).startsWith("if ("),
              "guard has precise UTF-16 source location");
        check(registry.discover(file, "print('hello')\n").entries[0].line == 0,
              "Python without guard runs whole file");
        check(registry.discover(file, "if '__main__' == __name__:\n pass\n").entries[0].line == 0,
              "reversed comparison recognized");
        auto cancel = std::make_shared<std::atomic_bool>(true);
        check(registry.discover(file, python, cancel).entries.isEmpty(),
              "cancelled discovery publishes no entry");
        check(registry.recognizes(root.filePath("tool"), "#!/usr/bin/env -S python3 -u\n"),
              "extensionless Python shebang recognized");
        auto packageFile = root.filePath("src/local_package/entry.py");
        put(root.filePath("src/local_package/__init__.py"), "");
        put(root.filePath("src/local_package/helper.py"), "VALUE = 'PACKAGE_OK'\n");
        put(root.filePath("custom-imports/extra_module.py"), "VALUE = 'EXTRA_OK'\n");
        put(packageFile, "from local_package.helper import VALUE\nimport extra_module\nprint(VALUE + "
                         "extra_module.VALUE)\n");
        QDir().mkpath(root.filePath("work"));
        auto conf = config(entries[0]);
        if (argc > 1)
            conf.options["interpreter"] = QString::fromLocal8Bit(argv[1]);
        bool runtimePresent = argc > 1 || !QStandardPaths::findExecutable("python3").isEmpty() ||
                              !QStandardPaths::findExecutable("python").isEmpty();
        if (!runtimePresent)
            conf.options["interpreter"] = QCoreApplication::applicationFilePath();
        auto plan = registry.resolve(root.path(), conf, false);
        check(plan.error.isEmpty(), qPrintable(plan.error));
        check(plan.environment.value("PYTHONUNBUFFERED") ==
                  QProcessEnvironment::systemEnvironment().value("PYTHONUNBUFFERED", "1"),
              "Python output is unbuffered unless inherited environment overrides it");
        auto explicitBuffering = conf;
        explicitBuffering.environment["PYTHONUNBUFFERED"] = "0";
        check(registry.resolve(root.path(), explicitBuffering, false).environment.value("PYTHONUNBUFFERED") ==
                  "0",
              "explicit output buffering preference is respected");
        auto packageConfig = conf;
        packageConfig.options["target"] = packageFile;
        packageConfig.cwd = "work";
        packageConfig.environment["PYTHONPATH"] = root.filePath("custom-imports");
        auto packagePlan = registry.resolve(root.path(), packageConfig, false);
        auto pythonPath = packagePlan.environment.value("PYTHONPATH").split(QDir::listSeparator());
        check(pythonPath.contains(root.path()) && pythonPath.contains(root.filePath("src")) &&
                  pythonPath.first() == root.filePath("custom-imports"),
              "project/package roots added while preserving configured import path priority");
        auto packageDebugPlan = registry.resolve(root.path(), packageConfig, true);
        check(packageDebugPlan.debugArguments["env"].toObject()["PYTHONPATH"].toString() ==
                  packagePlan.environment.value("PYTHONPATH"),
              "Run and Debug use identical effective Python import paths");
        if (runtimePresent) {
            auto packageResult = processes::run(
                {packagePlan.program, packagePlan.arguments, packagePlan.cwd, packagePlan.environment});
            check(!packageResult.code && packageResult.out.contains("PACKAGE_OKEXTRA_OK"),
                  "package entry imports sibling package and user source root from custom working directory");
            auto result = processes::run({plan.program, plan.arguments, plan.cwd, plan.environment});
            check(!result.code && result.out.contains("PYTHON_OK"),
                  "discovered Python entry executes whole script");
        }
#ifndef Q_OS_WIN
        auto shellFile = root.filePath("run with spaces.sh");
        QString shell = "#!/usr/bin/env -S sh -eu\nprintf 'SHELL_OK:%s\\n' \"$1\"\n";
        put(shellFile, shell.toUtf8());
        auto shellEntry = registry.discover(shellFile, shell).entries[0];
        check(shellEntry.line == 0 && !shellEntry.debug && shellEntry.type == "builtin.shell",
              "Shell advertises run-only entry");
        auto sc = config(shellEntry);
        sc.arguments = {"a b; literal"};
        auto sp = registry.resolve(root.path(), sc, false);
        check(sp.error.isEmpty() && sp.arguments[0] == "-eu", qPrintable(sp.error));
        auto sr = processes::run({sp.program, sp.arguments, sp.cwd, sp.environment});
        check(!sr.code && sr.out.contains("SHELL_OK:a b; literal"),
              "Shell respects shebang flags and literal arguments");
        check(!registry.resolve(root.path(), sc, true).error.isEmpty(), "unsupported Shell Debug refused");
        put(shellFile, "#!/missing/shell/bash\necho bad\n");
        check(!registry.resolve(root.path(), sc, false).error.isEmpty(),
              "missing declared shell reports error");
        sc.options["interpreter"] = "/bin/sh";
        check(registry.resolve(root.path(), sc, false).error.isEmpty(),
              "explicit interpreter overrides shebang");
        auto noSuffix = root.filePath("tool");
        check(registry.discover(noSuffix, "#!/bin/zsh\necho hi\n").entries.size() == 1,
              "extensionless Shell entry");
        put(shellFile, shell.toUtf8());
        if (runtimePresent) {
            auto wrapper = root.filePath("server-wrapper.sh");
            put(wrapper,
                "#!/bin/sh\nexec \"$1\" -c 'import time; print(\"STARTUP_READY\"); time.sleep(30)'\n");
            auto serverConfig = sc;
            serverConfig.options["script"] = wrapper;
            serverConfig.arguments = {plan.program};
            auto serverPlan = registry.resolve(root.path(), serverConfig, false);
            check(serverPlan.environment.value("PYTHONUNBUFFERED") ==
                      QProcessEnvironment::systemEnvironment().value("PYTHONUNBUFFERED", "1"),
                  "Shell wrappers inherit Python realtime output default");
            // Control the test environment even on machines with an inherited override.
            serverPlan.environment.insert("PYTHONUNBUFFERED", "1");
            Console console;
            console.start(serverConfig, serverPlan);
            auto output = console.findChild<QPlainTextEdit *>();
            bool liveOutput =
                await([&] { return output && output->toPlainText().contains("STARTUP_READY"); }, 2500);
            bool stillRunning = console.hasRunningSessions();
            console.stopAll();
            bool reaped = await([&] { return !console.hasRunningSessions(); });
            check(liveOutput && stillRunning && reaped,
                  "Shell Python child startup output appears in Run before server exits");
        }
        auto virtualPython = root.filePath(".venv/bin/python");
        QDir().mkpath(QFileInfo(virtualPython).absolutePath());
        check(QFile::link(plan.program.startsWith('/') ? plan.program
                                                       : QStandardPaths::findExecutable(plan.program),
                          virtualPython),
              "virtual environment fixture");
        auto alias = root.filePath("custom-runtime/python-local");
        QDir().mkpath(QFileInfo(alias).absolutePath());
        check(QFile::link(plan.program, alias), "custom runtime alias");
        auto pathConfig = config(entries[0]);
        pathConfig.options["interpreter"] = "python-local";
        pathConfig.environment["PATH"] = QFileInfo(alias).absolutePath();
        check(registry.resolve(root.path(), pathConfig, false).program == alias,
              "configured PATH resolves interpreter");
        auto autoConfig = config(entries[0]);
        auto vp = registry.resolve(root.path(), autoConfig, false);
        check(vp.program == virtualPython, "auto prefers project virtual environment");
#endif
        Editor editor;
        editor.resize(1000, 600);
        editor.show();
        int activations = 0;
        launches::Entry chosen;
        editor.runEntry = [&](auto entry, auto action) {
            check(action == launches::EntryAction::Debug, "Python menu supports Debug");
            chosen = entry;
            ++activations;
        };
        editor.load(file, python, false);
        check(await([&] { return editor.code->property("runEntryCount").toInt() == 1; }),
              "Python gutter marker appears");
        QTimer select;
        QObject::connect(&select, &QTimer::timeout, &app, [&] {
            if (auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
                for (auto action : menu->actions())
                    if (action->text().startsWith("Debug '")) {
                        select.stop();
                        menu->close();
                        action->trigger();
                        return;
                    }
        });
        select.start(10);
        QMetaObject::invokeMethod(editor.code, "marginClicked", Qt::DirectConnection, Q_ARG(int, 3),
                                  Q_ARG(int, 8), Q_ARG(Qt::KeyboardModifiers, Qt::NoModifier));
        check(activations == 1 && chosen.type == "builtin.python",
              "Python gutter dispatches structured debug entry");
        editor.code->insertAt("# moved\n", 0, 0);
        check(editor.code->property("runEntryCount").toInt() == 0, "edit clears stale marker");
        check(await([&] { return editor.code->markersAtLine(9) & (1 << 8); }),
              "marker follows edited guard location");
#ifndef Q_OS_WIN
        editor.load(shellFile, shell, false);
        check(await([&] { return editor.code->property("runEntryCount").toInt() == 1; }),
              "Shell marker appears");
        bool inspected = false;
        QTimer shellMenu;
        QObject::connect(&shellMenu, &QTimer::timeout, &app, [&] {
            if (auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (auto action : menu->actions())
                    check(!action->text().startsWith("Debug '"), "Shell hides unavailable Debug action");
                inspected = true;
                shellMenu.stop();
                menu->close();
            }
        });
        shellMenu.start(10);
        QMetaObject::invokeMethod(editor.code, "marginClicked", Qt::DirectConnection, Q_ARG(int, 3),
                                  Q_ARG(int, 0), Q_ARG(Qt::KeyboardModifiers, Qt::NoModifier));
        check(inspected, "Shell menu verified");
#endif
        if (runtimePresent) {
            QWidget owner;
            RunController controller(&owner);
            controller.setProject(root.path());
            controller.beforeRun = [] { return true; };
            int starts = 0;
            controller.execute = [&](auto, auto) { ++starts; };
            controller.entry(entries[0], launches::EntryAction::Run);
            check(await([&] { return starts == 1; }), "entry run prepares configuration");
            auto stored = launches::Store(root.path()).load();
            check(stored.configs.size() == 1, "entry configuration auto-saved");
            auto saved = stored.configs[0];
            saved.arguments = {"custom"};
            saved.options["interpreter"] = plan.program;
            check(launches::Store(root.path()).saveLocal(stored, {saved}).isEmpty(),
                  "custom interpreter saved");
            RunController restored(&owner);
            restored.setProject(root.path());
            restored.beforeRun = [] { return true; };
            restored.execute = [&](const auto &c, const auto &) {
                check(c.arguments == QStringList{"custom"}, "saved arguments reused");
                ++starts;
            };
            restored.entry(entries[0], launches::EntryAction::Run);
            check(await([&] { return starts == 2; }), "saved entry reused");
            check(launches::Store(root.path()).load().configs.size() == 1,
                  "interpreter edits do not duplicate entry configurations");
        }
        if (argc > 1) {
            auto dc = config(chosen);
            dc.options["interpreter"] = QString::fromLocal8Bit(argv[1]);
            auto dp = registry.resolve(root.path(), dc, true);
            check(dp.error.isEmpty(), qPrintable(dp.error));
            DebugSession debug;
            QString output;
            bool ended = false, paused = false;
            debug.setBreakpoints(file, {10});
            debug.location = [&](QString path, int) {
                if (path == file) {
                    paused = true;
                    debug.resume(false);
                }
            };
            debug.output = [&](QString text) { output += text; };
            debug.ended = [&] { ended = true; };
            debug.startConfigured(dp.program, dp.arguments, dp.cwd, dp.adapterId, dp.debugArguments,
                                  dp.environment);
            check(await([&] { return ended; }, 18000) && paused && output.contains("PYTHON_OK"),
                  "Python gutter entry plan reaches real debugpy breakpoint and output");
            DebugSession packageDebug;
            QString packageOutput;
            bool packageEnded = false, packagePaused = false;
            packageDebug.setBreakpoints(packageFile, {3});
            packageDebug.location = [&](QString path, int) {
                if (path == packageFile) {
                    packagePaused = true;
                    packageDebug.resume(false);
                }
            };
            packageDebug.output = [&](QString text) { packageOutput += text; };
            packageDebug.ended = [&] { packageEnded = true; };
            packageDebug.startConfigured(packageDebugPlan.program, packageDebugPlan.arguments,
                                         packageDebugPlan.cwd, packageDebugPlan.adapterId,
                                         packageDebugPlan.debugArguments, packageDebugPlan.environment);
            check(await([&] { return packageEnded; }, 18000) && packagePaused &&
                      packageOutput.contains("PACKAGE_OKEXTRA_OK"),
                  "real debugger imports package from the same paths as Run and hits entry breakpoint");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
