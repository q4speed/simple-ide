// SPDX-License-Identifier: GPL-3.0-only
#include "console/console.h"
#include "project/projectwindow_p.h"
#include "terminal/terminalshells.h"
#include "terminal/terminalview.h"
#include <QtTest>
#include <stdexcept>
namespace {
#ifdef Q_OS_MACOS
constexpr auto interruptModifier = Qt::MetaModifier;
#else
constexpr auto interruptModifier = Qt::ControlModifier;
#endif
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
bool await(std::function<bool()> done, int limit = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < limit)
        QTest::qWait(10);
    return done();
}
class TimerCounter : public QObject {
  public:
    int count = 0;
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Timer)
            ++count;
        return false;
    }
};
void command(TerminalView *view, const QString &text) {
    view->setFocus();
    QTest::keyClicks(view, text);
    QTest::keyClick(view, Qt::Key_Return);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.TerminalTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    workbench::applyStyle(app);
    appearance::applyUiFont();
    Console console;
    console.resize(1000, 450);
    console.show();
    try {
#ifdef Q_OS_MACOS
        if (app.arguments().contains("--clipboard")) {
            TerminalView view;
            view.resize(800, 300);
            view.show();
            view.activateWindow();
            view.setFocus();
            check(await([&] { return view.hasFocus(); }), "terminal focused");
            view.receive("copy 中文");
            auto area = view.viewport();
            QTest::mousePress(area, Qt::LeftButton, Qt::NoModifier, QPoint(11, 12));
            QTest::mouseMove(area, QPoint(200, 12));
            QTest::mouseRelease(area, Qt::LeftButton, Qt::NoModifier, QPoint(200, 12));
            const QString expected = "copy 中文";
            check(view.selectedText() == expected, "mouse selection");
            QSignalSpy sent(&view, &TerminalView::inputGenerated);
            QTest::keyPress(&view, Qt::Key_Control);
            check(view.hasFocus() && view.selectedText() == expected, "Command preserves focus and selection");
            QTest::keyRelease(&view, Qt::Key_Control);
            QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
            check(sent.isEmpty() && QApplication::clipboard()->text() == expected, "Command+C copies without SIGINT");
            QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
            check(sent.size() == 1 && sent.last()[0].toByteArray() == expected.toUtf8() && view.hasFocus(),
                  "Command+V pastes UTF-8 once");
            QTest::keyClick(&view, Qt::Key_C, interruptModifier);
            check(sent.size() == 2 && sent.last()[0].toByteArray() == QByteArray(1, char(3)), "physical Control+C");
            QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
            check(sent.size() == 2 && QApplication::clipboard()->text() == expected, "empty copy preserves clipboard");
            return 0;
        }
#endif
        auto shells = terminals::shells();
        check(!shells.isEmpty(), "available shell");
#ifndef Q_OS_WIN
        for (auto shell : shells)
            if (shell.name == "sh")
                QSettings().setValue("terminal/defaultShell", shell.program);
#endif
        {
            TerminalView parser;
            parser.resize(800, 300);
            parser.show();
            parser.receive("old\rsun");
            check(parser.screenText().trimmed() == "sun", "carriage return overwrites screen");
            parser.receive("\x1b"
                           "cabc\bZ");
            check(parser.screenText().trimmed() == "abZ", "backspace moves screen cursor");
            parser.receive("\x1b"
                           "cMAIN\x1b[?1049hALT");
            check(parser.screenText().trimmed() == "ALT", "alternate screen");
            parser.receive("\x1b[?1049l");
            check(parser.screenText().trimmed() == "MAIN", "main screen restored");
            parser.receive("\x1b"
                           "c");
            parser.receive(QString::fromUtf8("中文终端").toUtf8());
            check(parser.screenText().trimmed() == QString::fromUtf8("中文终端"), "wide UTF-8 cells");
            QSignalSpy sent(&parser, &TerminalView::inputGenerated);
            QTest::keyClick(&parser, Qt::Key_C, interruptModifier);
            check(!sent.isEmpty() && sent.last()[0].toByteArray() == QByteArray(1, char(3)),
                  "Ctrl+C generates terminal interrupt byte");
            QTest::keyClick(&parser, Qt::Key_Up);
            check(sent.last()[0].toByteArray() == QByteArray("\x1b[A"), "arrow key protocol");
        }
        {
            TerminalView plain, segmented;
            plain.resize(1000, 180);
            segmented.resize(1000, 180);
            plain.show();
            segmented.show();
            const QString prompt = "wiki-star % cd/opt/long/path-without-extra-spaces";
            plain.receive(prompt.toUtf8());
            QByteArray styled;
            for (int i = 0; i < prompt.size(); ++i) {
                styled += i % 2 ? "\x1b[39m" : "\x1b[38;2;224;229;236m";
                styled += prompt.mid(i, 1).toUtf8();
            }
            segmented.receive(styled);
            QTest::qWait(30);
            auto plainImage = plain.viewport()->grab().toImage();
            auto segmentedImage = segmented.viewport()->grab().toImage();
            if (argc > 1) {
                plainImage.save(QString::fromLocal8Bit(argv[1]) + ".plain.png");
                segmentedImage.save(QString::fromLocal8Bit(argv[1]) + ".segmented.png");
            }
            check(plainImage == segmentedImage,
                  "text and cursor positions must not depend on ANSI run boundaries");
            // Mouse selection uses the same fractional grid as drawing, including a genuine space.
            const auto width = QFontMetricsF(plain.font()).horizontalAdvance('M');
            const auto height = qCeil(QFontMetricsF(plain.font()).height());
            QInputMethodQueryEvent query(Qt::ImCursorRectangle);
            QCoreApplication::sendEvent(&plain, &query);
            check(qAbs(query.value(Qt::ImCursorRectangle).toRectF().x() - (10 + prompt.size() * width)) < .01,
                  "cursor must follow the fractional grid without cumulative rounding");
            QTest::mousePress(plain.viewport(), Qt::LeftButton, Qt::NoModifier,
                              QPoint(qRound(10 + 12.2 * width), 10 + height / 2));
            QTest::mouseMove(plain.viewport(), QPoint(qRound(10 + 13.2 * width), 10 + height / 2));
            QTest::mouseRelease(plain.viewport(), Qt::LeftButton, Qt::NoModifier,
                                QPoint(qRound(10 + 13.2 * width), 10 + height / 2));
            check(plain.selectedText() == "cd", "selection must align with terminal character cells");
            if (argc > 1)
                segmented.grab().save(QString::fromLocal8Bit(argv[1]) + ".grid.png");
            QInputMethodQueryEvent beforeSpace(Qt::ImCursorRectangle);
            QCoreApplication::sendEvent(&segmented, &beforeSpace);
            segmented.receive(" ");
            QInputMethodQueryEvent afterSpace(Qt::ImCursorRectangle);
            QCoreApplication::sendEvent(&segmented, &afterSpace);
            check(qAbs(afterSpace.value(Qt::ImCursorRectangle).toRectF().x() -
                       beforeSpace.value(Qt::ImCursorRectangle).toRectF().x() - width) < .01,
                  "a real space must advance the cursor by exactly one cell");
            segmented.receive("/opt");
            check(segmented.screenText().trimmed().endsWith("spaces /opt"), "actual spaces must be retained");
            if (argc > 1) {
                TerminalView busy;
                busy.resize(1200, 500);
                busy.show();
                const QByteArray row("wiki-star % cd /opt/project; printf 'wide UTF-8 text and colour output'; 0123456789");
                for (int i = 0; i < 20; ++i) busy.receive(row + "\r\n");
                busy.viewport()->grab();
                QElapsedTimer render;
                render.start();
                for (int i = 0; i < 100; ++i) busy.viewport()->grab();
                qInfo() << "TERMINAL_GRID_PAINT average_us=" << render.nsecsElapsed() / 100000;
            }
        }
        console.terminal(root.path());
        auto tabs = console.findChild<QTabWidget *>();
        check(tabs->count() == 1, "one local session");
        auto page = tabs->currentWidget();
        auto terminal = page->findChild<TerminalView *>();
        check(terminal && !page->findChild<QLineEdit *>("terminalInput"),
              "real terminal replaces command input box");
        check(await([&] { return terminal->session()->process()->state() == QProcess::Running; }),
              "shell started");
        QTest::qWait(100);
#ifdef Q_OS_WIN
        command(terminal, "echo READY:%CD%");
        check(await([&] {
                  return terminal->screenText().contains(
                      "READY:" + QDir::toNativeSeparators(QFileInfo(root.path()).canonicalFilePath()));
              }),
              "working directory");
#else
        command(terminal, "test -t 0 && test -t 1 && printf 'PTY:%s\\n' alive");
        check(await([&] { return terminal->screenText().contains("PTY:alive"); }),
              "real controlling terminal on stdin/stdout");
        command(terminal, "sleep 30; printf 'SLEEP:%s\\n' completed");
        QTest::qWait(100);
        QTest::keyClick(terminal, Qt::Key_C, interruptModifier);
        command(terminal, "printf 'PING:%s\\n' pong");
        check(await([&] { return terminal->screenText().contains("PING:pong"); }, 2500),
              "Ctrl+C interrupts foreground command and preserves shell");
        console.resize(1100, 500);
        QTest::qWait(50);
        terminal->session()->resize(48, 132);
        command(terminal, "printf 'SIZE:'; stty size");
        check(await([&] { return terminal->screenText().contains("SIZE:48 132"); }),
              "PTY receives resized rows and columns");
#endif
        auto collapse = console.findChild<QToolButton *>("collapseToolPanel");
        check(collapse && collapse->isVisible(), "terminal shows collapse control");
        collapse->click();
        check(console.isHidden() && console.hasRunningSessions(), "collapse preserves terminal process");
        console.terminal(root.path());
        check(console.isVisible() && tabs->count() == 1 && tabs->currentWidget() == page, "activity reuses active terminal");
        auto plus = console.findChild<QToolButton *>("terminalNew");
        plus->click();
        check(tabs->count() == 2, "plus creates session");
        auto selector = console.findChild<QToolButton *>("terminalShells");
        selector->menu()->popup(console.mapToGlobal(QPoint(80, 30)));
        QTest::qWait(20);
        check(selector->menu()->actions().size() == shells.size(), "actual shell choices");
        auto selected = selector->menu()->actions().first();
        for (auto a : selector->menu()->actions())
            if (a->data().toString() == terminals::preferred().program)
                selected = a;
        selector->menu()->close();
        selected->trigger();
        check(tabs->count() == 3, "selected shell creates separate session");
        if (argc > 1) {
            QTest::qWait(200);
            console.grab().save(QString::fromLocal8Bit(argv[1]));
        }
        int count = tabs->count();
        QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection,
                                  Q_ARG(int, tabs->currentIndex()));
        check(tabs->count() == count - 1, "single-click session close");
        for (int i = tabs->count(); i < 10; ++i)
            plus->click();
        check(await([&] {
                  for (auto v : console.findChildren<TerminalView *>())
                      if (!v->session()->running())
                          return false;
                  return true;
              }),
              "ten shells running");
        QTest::qWait(400);
        TimerCounter counter;
        app.installEventFilter(&counter);
        QEventLoop idle;
        QTimer::singleShot(2000, &idle, &QEventLoop::quit);
        idle.exec();
        app.removeEventFilter(&counter);
        qInfo() << "IDLE_TERMINAL_BENCH sessions=10 duration_ms=2000 timer_events=" << counter.count;
        check(counter.count < 40, "idle shells have no continuous polling");
#ifdef Q_OS_UNIX
        // Foreground/background jobs may use process groups different from the shell.
        command(terminal,
                "set -m; (trap '' TERM; while :; do printf x >> terminal-heartbeat; sleep 0.05; done) &");
        check(await([&] { return QFileInfo(root.filePath("terminal-heartbeat")).size() > 2; }),
              "background job produces heartbeat");
#endif
        console.stopAll();
        check(await([&] { return !console.hasRunningSessions(); }), "all shell groups reaped");
#ifdef Q_OS_UNIX
        auto stoppedSize = QFileInfo(root.filePath("terminal-heartbeat")).size();
        QTest::qWait(150);
        check(QFileInfo(root.filePath("terminal-heartbeat")).size() == stoppedSize,
              "stop reaps terminal job-control groups");
#endif
        ProjectWindow window(root.path());
        window.show();
        check(await([&] { return window.tree->topLevelItemCount() > 0; }), "project tree");
        std::unique_ptr<QMenu> menu(window.createProjectMenu(""));
        for (auto a : menu->actions()) {
            check(!a->text().contains("展开") && !a->text().contains("收起"),
                  "no expansion actions in tree menu");
            check(a->property("commandId") != "terminal", "terminal not in tree menu");
        }
        QAction *action = nullptr;
        for (auto a : shortcuts::commands(&window))
            if (a->property("commandId") == "terminal")
                action = a;
        bool installed = false;
        for (auto bar : window.findChildren<QToolBar *>())
            if (bar->property("role") == "activity")
                installed = bar->actions().contains(action);
        check(action && installed, "activity bar terminal");
        action->trigger();
        Console *integrated = nullptr;
        for (auto widget : window.findChildren<QWidget *>())
            if (auto c = dynamic_cast<Console *>(widget))
                integrated = c;
        check(integrated && await([&] { return integrated->hasRunningSessions(); }),
              "integrated terminal running");
        if (argc > 1) {
            QTest::qWait(150);
            window.grab().save(QString::fromLocal8Bit(argv[1]) + ".window.png");
        }
        integrated->stopAll();
        check(await([&] { return !integrated->hasRunningSessions(); }), "integrated cleanup");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        console.stopAll();
        return 1;
    }
}
