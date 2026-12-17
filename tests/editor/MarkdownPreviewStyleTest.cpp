// SPDX-License-Identifier: GPL-3.0-only
#include "common/appearance.h"
#include "editor/editor.h"
#include "editor/markdownpreview.h"
#include "editor/markdownstyle.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
QTextBlock find(QTextDocument *doc, const QString &text) {
    for (auto b = doc->begin(); b.isValid(); b = b.next())
        if (b.text() == text)
            return b;
    throw std::runtime_error("missing rendered block");
}
QTextTable *table(QTextFrame *frame) {
    for (auto child : frame->childFrames()) {
        if (auto t = qobject_cast<QTextTable *>(child))
            return t;
        if (auto t = table(child))
            return t;
    }
    return nullptr;
}
QTextCharFormat at(QTextDocument *doc, const QString &text) {
    auto cursor = doc->find(text);
    check(!cursor.isNull(), "rendered fragment exists");
    return cursor.charFormat();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QCoreApplication::setOrganizationName("SimpleIDE.MarkdownStyleTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    appearance::applyUiFont();
    try {
        QString source = "# Title\n\nNormal paragraph with **strong** and `inline_code` and [a "
                         "link](https://example.invalid). 中文内容。\n\n## Section\n\n| Path | Description "
                         "|\n| --- | --- |\n| `src/launch` | 表格单元格，包含说明。 |\n| "
                         "`src/a/very-long-path-to-the-component/file.cpp` | Long content wraps naturally. "
                         "|\n\n```cpp\nint answer = 42;\n// second code line\n```\n\n> A quote\n\n- Item "
                         "one\n- Item two\n";
        Editor editor;
        editor.resize(1000, 900);
        editor.show();
        editor.load("preview.md", source, false);
        editor.setMarkdownMode(1);
        QTest::qWait(100);
        auto preview = editor.findChild<QTextBrowser *>("markdownPreview");
        auto doc = preview->document();
        auto plain = preview->toPlainText();
        check(editor.code->text() == source && !editor.code->isModified(),
              "formatting never changes source or dirty state");
        auto body = find(doc, "Normal paragraph with strong and inline_code and a link. 中文内容。");
        check(body.blockFormat().lineHeight() >= QFontMetricsF(markdownstyle::bodyFont()).height()*1.2, "body uses reading line height");
        check(body.blockFormat().bottomMargin() >= 10, "paragraphs have breathing space");
        auto title = at(doc, "Title");
        check(title.fontPointSize() >= 30, "title hierarchy applied natively");
        auto code = at(doc, "inline_code");
        check(code.background().color() == QColor(theme::raised), "inline code has a subtle background");
        check(at(doc, "strong").fontWeight() >= QFont::Bold, "Markdown emphasis preserved");
        check(at(doc, "a link").isAnchor() && at(doc, "a link").foreground().color() == QColor(theme::accent),
              "links retain semantic target and theme color");
        auto grid = table(doc->rootFrame());
        check(grid, "table parsed");
        check(grid->format().borderBrush().color() == QColor(theme::markdown::border),
              "table border uses low-contrast token");
        auto cell = grid->cellAt(1, 0);
        auto format = cell.format().toTableCellFormat();
        check(format.leftPadding() >= 12 && format.topPadding() >= 8,
              "table cell padding exists in actual native format");
        auto firstRect = doc->documentLayout()->blockBoundingRect(cell.firstCursorPosition().block());
        auto secondRect =
            doc->documentLayout()->blockBoundingRect(grid->cellAt(2, 0).firstCursorPosition().block());
        check(secondRect.top() - firstRect.top() >= 36, "rendered table rows are comfortably spaced");
        check(at(doc, "src/launch").fontFixedPitch(), "code in table retains monospaced semantics");
        editor.resize(600, 900);
        QTest::qWait(80);
        check(preview->horizontalScrollBar()->maximum() == 0, "narrow preview wraps table contents");
        editor.resize(1600, 1000);
        QTest::qWait(80);
        auto root = doc->rootFrame()->frameFormat();
        check(preview->viewport()->width() - root.leftMargin() - root.rightMargin() <= 1441,
              "wide previews have a bounded reading measure");
        QSettings().setValue("appearance/fontPoints", 18);
        appearance::applyUiFont();
        editor.applyFont();
        QTest::qWait(80);
        check(at(doc, "inline_code").fontPointSize() == 20, "preview sizing follows existing font setting");
        check(preview->toPlainText() == plain && editor.code->text() == source && !editor.code->isModified(),
              "resize and font changes preserve content");
        if (argc > 1) {
            QSettings().setValue("appearance/fontPoints", 15);
            appearance::applyUiFont();
            editor.applyFont();
            QFile architecture(
                QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../../ARCHITECTURE.md"));
            check(architecture.open(QIODevice::ReadOnly), "architecture fixture");
            editor.load("ARCHITECTURE.md", QString::fromUtf8(architecture.readAll()), false);
            editor.setMarkdownMode(1);
            editor.resize(1576, 1145);
            QTest::qWait(150);
            editor.grab().save(QString::fromLocal8Bit(argv[1]));
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
