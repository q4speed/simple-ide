// SPDX-License-Identifier: GPL-3.0-only
#include "console/logview.h"
#include "common/theme.h"
#include <QtTest>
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
