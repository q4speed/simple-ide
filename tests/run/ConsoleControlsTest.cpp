// SPDX-License-Identifier: GPL-3.0-only
#include "console/console.h"
#include "console/logview.h"
#include "processsupervisor.h"
#include "common/theme.h"
#include <QtTest>
#include <iostream>
#include <stdexcept>
#ifdef Q_OS_UNIX
#include <cerrno>
#include <signal.h>
#endif
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> test) {
    QElapsedTimer t;
    t.start();
    while (!test() && t.elapsed() < 12000)
        QTest::qWait(20);
    return test();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 1 && QString(argv[1]) == "--echo") {
        std::cout << "INPUT_READY\n" << std::flush;
        std::string line;
        while (std::getline(std::cin, line)) {
            std::cout << "ECHO:" << line << "\n" << std::flush;
            if (line == "done")
                break;
        }
        return 0;
    }
    if (argc > 1 && QString(argv[1]) == "--stay") {
        QTimer::singleShot(20000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    QTemporaryDir root;
    Console console;
    console.resize(950, 400);
    console.show();
    auto tabs = console.findChild<QTabWidget *>();
    auto button = [&](const char *id) {
        auto b = tabs->currentWidget()->findChild<QToolButton *>(id);
        check(b, id);
        return b;
    };
    try {
        launches::Config first;
        first.id = "first";
        first.name = "First process";
        first.type = "builtin.command";
        first.multiple = true;
        launches::Plan plan;
        plan.program = app.applicationFilePath();
        plan.arguments = {"--stay"};
        plan.cwd = root.path();
        plan.environment = QProcessEnvironment::systemEnvironment();
        console.start(first, plan);
        check(await([&] { return button("sessionStop")->isEnabled(); }), "run stop enabled");
        auto firstPage = tabs->currentWidget();
        auto collapse = console.findChild<QToolButton *>("collapseToolPanel");
        check(collapse && collapse->isVisible(), "run panel has collapse control");
        collapse->click();
        check(console.isHidden() && console.canStop(), "collapse leaves process running");
        console.togglePanel->trigger();
        check(console.isVisible() && tabs->currentWidget() == firstPage, "restore running tab");
        auto level = firstPage->findChild<QComboBox *>("sessionLevel");
        check(level && level->count() == 3 && button("sessionFold")->isCheckable() &&
              button("sessionFilter")->isCheckable() && button("sessionPauseScroll")->isCheckable(),
              "session log controls");
        check(button("sessionStop")->text().isEmpty() && !button("sessionStop")->toolTip().isEmpty(),
              "icon and tooltip");
        auto keyword = firstPage->findChild<QLineEdit *>("sessionSearch");
        auto noMatches = firstPage->findChild<QLabel *>("sessionNoMatches");
        keyword->setText("no-match-keyword");
        button("sessionFilter")->click();
        check(noMatches && !noMatches->isHidden(), "empty filter status");
        keyword->clear();
        check(noMatches->isHidden(), "clear filter recovers rows");
        button("sessionFilter")->click();
        launches::Config second = first;
        second.id = first.id;
        second.name = "Second process";
        console.start(second, plan);
        check(await([&] { return console.canStop(); }), "second process running");
        auto secondPage = tabs->currentWidget();
        QPointer<QPlainTextEdit> secondLog = secondPage->findChild<QPlainTextEdit *>();
        secondLog->appendPlainText("SECOND_SESSION_SENTINEL");
        tabs->setCurrentWidget(firstPage);
        button("sessionStop")->click();
        check(!button("sessionStop")->isEnabled(), "stop disables while stopping");
        check(await([&] { return !console.canStop() && console.hasRunningSessions(); }),
              "stop affects only selected session");
        check(button("sessionRestart")->isEnabled(), "ended session can restart");
        button("sessionRestart")->click();
        check(await([&] {
                  return tabs->count() == 2 && tabs->currentWidget() == firstPage &&
                         button("sessionStop")->isEnabled();
              }),
              "toolbar restarts stopped session");
        console.restartConfiguration(first.id);
        check(await([&] { return !firstPage->property("restartPending").toBool() && console.canStop(); }),
              "profile restart finishes on selected instance");
        check(tabs->count() == 2 && tabs->currentWidget() == firstPage && secondLog &&
                  secondLog->toPlainText().contains("SECOND_SESSION_SENTINEL"),
              "profile restart preserves selected page and leaves other instance alone");
        auto log = tabs->currentWidget()->findChild<QPlainTextEdit *>();
        check(log, "run log");
        log->appendPlainText("clear fixture");
        button("sessionClear")->click();
        check(log->toPlainText().isEmpty() && console.canStop(), "clear preserves running process");
        console.stopAll();
        check(await([&] { return !console.hasRunningSessions(); }), "run processes reaped");
        {
            Console inlineConsole;
            inlineConsole.resize(950, 400);
            inlineConsole.launch(root.path(), "Interactive script", app.applicationFilePath(), {"--echo"});
            auto output = dynamic_cast<ProcessLogView *>(inlineConsole.findChild<QPlainTextEdit *>());
            check(output, "inline process view");
            auto toolbar = inlineConsole.findChild<QWidget *>("sessionToolbar");
            auto search = inlineConsole.findChild<QLineEdit *>("sessionSearch");
            check(search && search->parentWidget() == toolbar, "search belongs to toolbar");
            check(inlineConsole.findChildren<QLineEdit *>().size() == 1, "no separate stdin field");
            check(!inlineConsole.findChild<QLabel *>("sessionStatus"), "no running status label");
            check(await([&] { return output->toPlainText().contains("INPUT_READY"); }),
                  "stdin fixture ready");
            output->moveCursor(QTextCursor::End);
            QTest::keyClicks(output, "draft");
            output->appendOutput("ASYNC_OUTPUT\n");
            check(output->toPlainText().endsWith("ASYNC_OUTPUT\ndraft"), "output preserves unsent input");
            QTest::keyClick(output, Qt::Key_Return);
            check(await([&] { return output->toPlainText().contains("ECHO:draft"); }),
                  "inline enter sends stdin");
            auto before = output->toPlainText();
            output->selectAll();
            QTest::keyClick(output, Qt::Key_Backspace);
            check(output->toPlainText() == before, "output cannot be deleted through selection");
            output->insertPlainText("");
            QTest::keyClicks(output, "next");
            check(output->toPlainText().endsWith("next"), "typing after output selection goes to tail");
            QInputMethodEvent ime;
            ime.setCommitString(QString::fromUtf8("中文"));
            QApplication::sendEvent(output, &ime);
            check(output->toPlainText().endsWith(QString::fromUtf8("next中文")), "inline IME commit");
            output->clearOutput();
            QTest::keyClick(output, Qt::Key_Backspace, Qt::ControlModifier);
            QTest::keyClicks(output, "done");
            if (qEnvironmentVariableIsSet("SIMPLE_IDE_INLINE_SCREENSHOT"))
                inlineConsole.grab().save(qEnvironmentVariable("SIMPLE_IDE_INLINE_SCREENSHOT"));
            QTest::keyClick(output, Qt::Key_Return);
            check(await([&] { return !inlineConsole.hasRunningSessions(); }), "inline process finishes");
            check(output->isReadOnly(), "ended process rejects stdin");
        }
        if (argc > 2) {
            auto put = [&](QString path, QByteArray text) {
                QFile file(root.filePath(path));
                check(file.open(QIODevice::WriteOnly), "fixture file");
                file.write(text);
            };
            put("package.json", R"({"scripts":{"dev":"node debug.cjs"}})");
            put("debug.cjs",
                "let value = 40;\nvalue += 2;\nrequire('fs').writeFileSync('debug.pid',String(process.pid)); "
                "console.log('RESULT:'+value);\nsetInterval(()=>{},100);\n");
            auto path = root.filePath("debug.cjs");
            launches::Config config;
            config.id = "debug";
            config.name = "dev";
            config.type = "builtin.npm";
            config.options = {{"packageJson", "package.json"},
                              {"script", "dev"},
                              {"manager", "npm"},
                              {"node", QString::fromLocal8Bit(argv[1])},
                              {"managerPath", QString::fromLocal8Bit(argv[2])}};
            auto debugPlan = launches::Registry{}.resolve(root.path(), config, true);
            check(debugPlan.error.isEmpty(), qPrintable(debugPlan.error));
            console.toggleBreakpoint(path, 2);
            int line = 0;
            console.openLocation = [&](QString file, int where) {
                if (QFileInfo(file).canonicalFilePath() == QFileInfo(path).canonicalFilePath())
                    line = where;
            };
            console.start(config, debugPlan);
            check(!button("sessionContinue")->isEnabled(), "continue disabled before pause");
            check(await([&] { return line == 2 && button("sessionContinue")->isEnabled(); }),
                  "breakpoint enables continue");
            check(button("sessionStepOver")->isEnabled(), "paused step enabled");
            button("sessionStepOver")->click();
            check(await([&] { return line == 3 && button("sessionStepOver")->isEnabled(); }),
                  "step toolbar advances real debugger");
            if (argc > 3)
                console.grab().save(QString::fromLocal8Bit(argv[3]));
            button("sessionContinue")->click();
            check(await([&] { return !button("sessionContinue")->isEnabled(); }),
                  "continue disabled while running");
            log = tabs->currentWidget()->findChild<QPlainTextEdit *>();
            check(await([&] { return log->toPlainText().contains("RESULT:42"); }),
                  "continue runs real program");
            QFile pidFile(root.filePath("debug.pid"));
            check(pidFile.open(QIODevice::ReadOnly), "read old debuggee pid");
            const auto oldPid = pidFile.readAll().toLongLong();
            pidFile.close();
            auto debugPage = tabs->currentWidget();
            const int tabCount = tabs->count();
            log->appendPlainText("OLD_DEBUG_SENTINEL");
            line = 0;
            button("sessionRestart")->click();
            console.restartCurrent();
            check(button("sessionStop")->isEnabled() && !button("sessionRestart")->isEnabled(),
                  "pending restart can be stopped and duplicate restart is disabled");
            check(await([&] { return line == 2 && button("sessionContinue")->isEnabled(); }),
                  "restarted debug hits preserved breakpoint");
            check(tabs->count() == tabCount && tabs->currentWidget() == debugPage,
                  "debug restart retains same page and tab position");
#ifdef Q_OS_UNIX
            check(oldPid > 0 && ::kill(oldPid, 0) < 0 && errno == ESRCH,
                  "old debuggee exits before replacement reaches breakpoint");
#endif
            log = debugPage->findChild<QPlainTextEdit *>();
            check(!log->toPlainText().contains("OLD_DEBUG_SENTINEL"),
                  "restarted session starts fresh output in same tab");
            button("sessionContinue")->click();
            check(await([&] { return log->toPlainText().contains("RESULT:42"); }),
                  "restarted debug controls are rebound");
            console.restartCurrent();
            button("sessionStop")->click();
            check(await([&] { return !console.hasRunningSessions(); }),
                  "debug stop reaps adapter and debuggee");
            check(!button("sessionContinue")->isEnabled() && !button("sessionStepOver")->isEnabled(),
                  "ended debug controls disabled");
            QTest::qWait(200);
            check(tabs->count() == tabCount && !console.hasRunningSessions(), "stop cancels queued restart");
            console.restartCurrent();
            QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection,
                                      Q_ARG(int, tabs->currentIndex()));
            QTest::qWait(200);
            check(tabs->count() == tabCount - 1 && !console.hasRunningSessions(),
                  "closing tab cancels queued restart without reopening it");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        console.stopAll();
        return 1;
    }
}
