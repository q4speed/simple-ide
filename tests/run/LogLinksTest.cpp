// SPDX-License-Identifier: GPL-3.0-only
#include "console/logview.h"
#include "common/theme.h"
#include <QtTest>
#include <QMenu>
#include <QClipboard>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setPalette(theme::palette());
    LogView view;
    view.setReadOnly(true);
    view.setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view.resize(950, 320);
    view.show();
    QString source = "vite dev server running at:\n> Local: http://localhost:4000/\n"
                     "More: (https://example.com/a_(b)?q=one&x=two#part).\n"
                     "IPv6: http://[::1]:4000/path\n"
                     "Ignore: file:///etc/passwd javascript:alert(1)\nsource.cpp:12\n";
    view.setPlainText(source);
    int opens = 0, files = 0;
    QUrl opened;
    view.linkActivated = [&](QUrl url) {
        ++opens;
        opened = url;
    };
    view.lineClicked = [&](QString) { ++files; };
    auto point = [&](QString needle, int offset = 4) {
        QTextCursor cursor(view.document());
        cursor.setPosition(view.toPlainText().indexOf(needle) + offset);
        return view.cursorRect(cursor).center();
    };
    QTest::qWait(30);
    auto local = point("http://localhost");
    QTest::mouseMove(view.viewport(), local);
    check(view.viewport()->cursor().shape() == Qt::PointingHandCursor, "link hover cursor");
    check(view.toolTip().contains("localhost:4000"), "link hover address");
    QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, local);
    check(opens == 1 && opened == QUrl("http://localhost:4000/"), "click localhost URL");
    QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, point("https://example"));
    check(opens == 2 && opened == QUrl("https://example.com/a_(b)?q=one&x=two#part"),
          "retain balanced path, query and fragment; exclude punctuation");
    QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, point("http://[::1]"));
    check(opens == 3 && opened == QUrl("http://[::1]:4000/path"), "IPv6 address");
    QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, point("file:///"));
    check(opens == 3, "non-web schemes remain plain text");
    QTest::mousePress(view.viewport(), Qt::LeftButton, Qt::NoModifier, local);
    QTest::mouseMove(view.viewport(), local + QPoint(90, 0), 20);
    QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, local + QPoint(90, 0));
    check(opens == 3, "dragging log text never opens URL");
    QTest::mouseDClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, point("source.cpp"));
    check(files == 1, "source-line double click remains available");
    auto checkJson = [](LogView &log, bool select) {
        const QString payload = select ? "{\n  \"金额\": 18446744073709551619\n}" : "[1,2]";
        log.setPlainText(payload + "\nother output");
        auto cursor = log.textCursor();
        cursor.setPosition(0);
        if (select) cursor.setPosition(payload.size(), QTextCursor::KeepAnchor);
        log.setTextCursor(cursor);
        QString opened;
        log.openJson = [&](QString text) { opened = text; };
        log.show();
        const auto pos = log.cursorRect().center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, log.viewport()->mapToGlobal(pos));
        QApplication::sendEvent(log.viewport(), &event);
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        auto action = menu ? menu->findChild<QAction *>("openLogJson") : nullptr;
        check(action && action->isEnabled(), "JSON log menu");
        log.appendPlainText("new output");
        action->trigger();
        menu->close();
        check(opened == payload && log.toPlainText().endsWith("new output"), "stable log snapshot");
    };
    ProcessLogView run;
    LogView debug;
    debug.setReadOnly(true);
    checkJson(run, true);
    checkJson(debug, false);
    LogView output;
    output.setReadOnly(true);
    output.resize(600, 110);
    output.show();
    output.appendDebug("INFO startup\nWARN quota\nERROR database\n    at query(db.js:1)\n  File \"a.py\", line 7");
    auto original = output.toPlainText();
    auto visible = [&](int i) { return output.document()->findBlockByNumber(i).isVisible(); };
    output.setFilter(0, {}, true);
    check(visible(2) && !visible(3) && !visible(4), "collapse frames only");
    output.setFilter(0, "QUERY", true);
    check(!visible(0) && visible(3), "filter reveals folded matches");
    output.setFilter(2, {}, false);
    check(!visible(0) && visible(1) && !visible(2), "warning level");
    output.setFilter(1, "data", false);
    output.appendDebug("ERROR login\nERROR data\nDEBUG skip");
    check(visible(2) && !visible(5) && visible(6) && !visible(7), "filter live output");
    output.selectAll();
    output.copy();
    check(QApplication::clipboard()->text().trimmed() == "ERROR database\nERROR data",
          "filtered copy skips hidden output");
    output.findVisible("data", false);
    check(output.textCursor().blockNumber() == 2, "search wraps to visible output");
    output.setFilter(0, {}, false);
    check(visible(0) && visible(5) && output.toPlainText().startsWith(original), "restore original output");
    output.appendDebug(QString("row\n").repeated(50));
    QTest::qWait(20);
    output.setPaused(true);
    auto scroll = output.verticalScrollBar();
    int before = scroll->value();
    output.appendDebug(QString("more\n").repeated(30));
    check(scroll->value() == before && scroll->maximum() > before, "pause follows no new rows");
    output.setPaused(false);
    check(scroll->value() == scroll->maximum(), "resume latest output");
    ProcessLogView input;
    input.appendOutput("INFO ok\nERROR bad\n");
    input.setFilter(1, {}, false);
    input.setPaused(true);
    QTest::keyClicks(&input, "draft");
    input.appendOutput("WARN quota\n");
    check(input.toPlainText().endsWith("WARN quota\ndraft") && input.document()->lastBlock().isVisible() &&
          !input.document()->begin().isVisible(), "live input survives filtering");
    // Real run output may split a URL across flushes; highlighting follows the edited block.
    QTextCursor tail(view.document());
    tail.movePosition(QTextCursor::End);
    tail.insertText("Split: https://local");
    tail.insertText("host:4444/test\n");
    QTest::qWait(30);
    QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, point("https://localhost"));
    check(opens == 4 && opened == QUrl("https://localhost:4444/test"), "URL split across output chunks");
    auto block = view.document()->findBlock(view.toPlainText().indexOf("http://localhost"));
    bool highlighted = false;
    for (const auto &format : block.layout()->formats())
        highlighted |=
            format.format.fontUnderline() && format.format.foreground().color() == QColor(theme::accent);
    check(highlighted, "links use shared accent and underline");
    check(view.toPlainText().startsWith(source), "log formatting never changes original text");
    if (argc > 1)
        view.grab().save(QString::fromLocal8Bit(argv[1]));
    return 0;
}
