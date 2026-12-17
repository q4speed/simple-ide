// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "../support/Modal.h"
#include "console/console.h"
#include "editor/editor.h"
#include "git/gitui.h"
#include "project/projectwindow_p.h"
#include "run/runconfigurationdialog.h"
#include "run/runcontroller.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> test) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!test() && elapsed.elapsed() < 6000)
        QTest::qWait(20);
    return test();
}
void put(QString path, QByteArray bytes) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 1 && QString(argv[1]) == "--stay") {
        QThread::sleep(10);
        return 0;
    }
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("SimpleIDE.LaunchUiTest");
    QTemporaryDir root, settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    try {
        auto path = root.filePath("package.json");
        QByteArray source =
            "{\n  \"scripts\": {\n    \"dev\": \"echo DEV\",\n    \"build\": \"echo BUILD\"\n  }\n}\n";
        put(path, source);
        Editor editor;
        editor.resize(900, 500);
        int runs = 0;
        bool debugExpected = false;
        QString actionToChoose = "Run 'dev'";
        launches::Entry chosen;
        editor.runEntry = [&](auto entry, auto action) {
            check(action == (debugExpected ? launches::EntryAction::Debug : launches::EntryAction::Run), "gutter action");
            chosen = entry;
            ++runs;
        };
        editor.load(path, QString::fromUtf8(source), false);
        editor.show();
        check(await([&] { return editor.code->property("runEntryCount").toInt() == 2; }),
              "two source launch markers discovered");
        check(editor.code->marginWidth(3) > 0 && editor.code->marginWidth(1) > 0,
              "run and diff use separate margins");
        QTimer choose;
        QObject::connect(&choose, &QTimer::timeout, &app, [&] {
            if (auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
                for (auto action : menu->actions())
                    if (action->text() == actionToChoose) {
                        check(action->isEnabled(), "gutter action enabled");
                        if (debugExpected && argc > 1) menu->grab().save(QString::fromLocal8Bit(argv[1]) + ".debug-menu.png");
                        choose.stop();
                        menu->close();
                        action->trigger();
                        return;
                    }
        });
        choose.start(10);
        QMetaObject::invokeMethod(editor.code, "marginClicked", Qt::DirectConnection, Q_ARG(int, 3),
                                  Q_ARG(int, 2), Q_ARG(Qt::KeyboardModifiers, Qt::NoModifier));
        check(runs == 1 && chosen.name == "dev" && chosen.options["packageJson"] == path,
              "gutter dispatches structured script configuration");
        debugExpected = true;
        actionToChoose = "Debug 'dev'";
        choose.start(10);
        QMetaObject::invokeMethod(editor.code, "marginClicked", Qt::DirectConnection, Q_ARG(int, 3),
                                  Q_ARG(int, 2), Q_ARG(Qt::KeyboardModifiers, Qt::NoModifier));
        check(runs == 2 && chosen.debug, "gutter dispatches enabled npm Debug");
        editor.code->setText("{broken");
        check(editor.code->property("runEntryCount").toInt() == 0,
              "editing immediately clears stale launch locations");
        QTest::qWait(400);
        check(editor.code->property("runEntryCount").toInt() == 0, "malformed JSON has no stale markers");
        editor.code->setText("\n" + QString::fromUtf8(source));
        check(await([&] { return editor.code->property("runEntryCount").toInt() == 2; }),
              "entry positions refresh after edits");
        editor.code->setModified(false);
        launches::Config config;
        config.id = "fixture";
        config.name = "dev";
        config.type = "builtin.npm";
        config.options = {{"packageJson", "package.json"}, {"script", "dev"}};
        whenModal("runConfigurations", [&] {
            auto dialog = QApplication::activeModalWidget();
            auto name = dialog->findChild<QLineEdit *>("runName");
            check(name, "configuration form");
            name->setText("frontend dev");
            check(dialog->findChild<QComboBox *>("runField_script") &&
                      dialog->findChild<QLineEdit *>("runField_node"),
                  "npm specific fields");
            dialog->findChild<QPlainTextEdit *>("runEnvironment")->setPlainText("EXAMPLE=value with spaces");
            if (argc > 1)
                dialog->grab().save(QString::fromLocal8Bit(argv[1]) + ".config.png");
            dialog->findChild<QPushButton *>("dialogPrimary")->click();
        });
        auto saved = editRunConfigurations(&editor, root.path(), launches::Registry{}, {}, config);
        check(saved.saved, "configuration saved");
        auto stored = launches::Store(root.path()).load();
        check(stored.configs.size() == 1 && stored.configs.first().name == "frontend dev" &&
                  stored.configs.first().environment["EXAMPLE"] == "value with spaces",
              "typed fields and common fields persist");
        RunController controller(&editor);
        controller.setProject(root.path());
        auto selector = qobject_cast<QComboBox *>(controller.selector());
        selector->setCurrentIndex(selector->findData("fixture"));
        check(controller.canRun() && controller.canDebug(), "npm debug capability is available");
        controller.setCurrentFile(root.filePath("file.py"));
        selector->setCurrentIndex(0);
        check(controller.canDebug(), "Python current-file supports configured DAP");
        selector->setCurrentIndex(selector->findData("fixture"));
        int prepared = 0, requests = 0;
        controller.execute = [&](const auto &, const auto &) { ++prepared; };
        controller.beforeRun = [&] {
            if (++requests == 1)
                return true;
            QTest::qWait(120);
            return false;
        };
        controller.run();
        controller.run();
        QTest::qWait(120);
        check(prepared == 0, "new canceled intent also invalidates an older pending preparation");
        Console console;
        console.show();
        launches::Config processConfig;
        processConfig.id = "stay";
        processConfig.name = "Test process";
        processConfig.type = "builtin.executable";
        launches::Plan plan;
        plan.program = app.applicationFilePath();
        plan.arguments = {"--stay"};
        plan.cwd = root.path();
        plan.environment = QProcessEnvironment::systemEnvironment();
        console.start(processConfig, plan);
        auto tabs = console.findChild<QTabWidget *>();
        check(await([&] { return console.hasRunningSessions(); }), "configured process runs");
        console.start(processConfig, plan);
        check(tabs->count() == 1, "duplicate instance is not started");
        check(console.canRestartConfiguration("current-file:changed"),
              "restart remains available after changing file");
        console.restartConfiguration("current-file:changed");
        check(await([&] { return tabs->count() == 1 && console.hasRunningSessions(); }),
              "restart waits for old process and starts a new session");
        check(console.canStopConfiguration("current-file:changed"),
              "stop remains available after changing current file");
        console.stopConfiguration("current-file:changed");
        check(await([&] { return !console.hasRunningSessions(); }), "configured processes stop");
        console.restartCurrent();
        console.stopAll();
        QTest::qWait(200);
        check(tabs->count() == 1 && !console.hasRunningSessions(), "stop cancels a pending restart");
        if (!QStandardPaths::findExecutable("npm").isEmpty() &&
            !QStandardPaths::findExecutable("node").isEmpty()) {
            ProjectWindow project(root.path());
            project.show();
            project.open("package.json");
            auto active = static_cast<Editor *>(project.tabs->currentWidget());
            check(await([&] { return active->code->property("runEntryCount").toInt() == 2; }),
                  "project editor discovers launch entries");
            auto changed = QString::fromUtf8(source).replace("echo DEV", "echo DEV_SAVED");
            active->code->setText(changed);
            auto entry = launches::npmEntries(path, changed).entries.first();
            whenModal("dialogPrompt", [] {
                auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
                box->button(QMessageBox::Cancel)->click();
            });
            active->runEntry(entry, launches::EntryAction::Run);
            QTest::qWait(100);
            Console *target = nullptr;
            for (auto widget : project.findChildren<QWidget *>())
                if (auto c = dynamic_cast<Console *>(widget))
                    target = c;
            check(target && !target->hasRunningSessions(), "cancel save-before-run does not start a program");
            whenModal("dialogPrompt", [] {
                auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
                box->button(QMessageBox::Yes)->click();
            });
            active->runEntry(entry, launches::EntryAction::Run);
            check(await([&] {
                      for (auto log : target->findChildren<QPlainTextEdit *>())
                          if (log->toPlainText().contains("DEV_SAVED"))
                              return true;
                      return false;
                  }),
                  "gutter configuration runs saved script through project console");
            check(!active->code->isModified(), "save-before-run commits the document first");
            if (argc > 1)
                project.grab().save(QString::fromLocal8Bit(argv[1]) + ".project.png");
            project.stopProject();
            project.hide();
        }
        if (argc > 1)
            editor.grab().save(QString::fromLocal8Bit(argv[1]));
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
