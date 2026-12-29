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
        editor.setPreviewMode(1);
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
        editor.resize(2120, 1000);
        QTest::qWait(80);
        auto root = doc->rootFrame()->frameFormat();
        check(root.leftMargin() == markdownstyle::sidePadding && root.rightMargin() == root.leftMargin(),
              "wide preview uses the full viewport with small side margins");
        QSettings().setValue("appearance/fontPoints", 18);
        appearance::applyUiFont();
        editor.applyFont();
        QTest::qWait(80);
        check(at(doc, "inline_code").fontPointSize() == 20, "preview sizing follows existing font setting");
        check(preview->toPlainText() == plain && editor.code->text() == source && !editor.code->isModified(),
              "resize and font changes preserve content");
        editor.resize(600, 900);
        auto bar = preview->horizontalScrollBar();
        auto scroll = [&](QPoint pixels, QPoint angle, Qt::KeyboardModifiers modifiers) {
            QWheelEvent wheel({}, {}, pixels, angle, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QApplication::sendEvent(preview->viewport(), &wheel);
        };
        editor.load("long.md", "~~~cpp\n" + QString("token ").repeated(100) + "\n~~~\n", false);
        QTest::qWait(80);
        check(doc->rootFrame()->frameFormat().leftMargin() == markdownstyle::narrowSidePadding,
              "compact margin in narrow preview");
        check(bar->maximum() > 100, "wide code block preserves long lines");
        scroll({-40, 0}, {}, Qt::NoModifier);
        check(bar->value() == 40, "horizontal trackpad scroll");
        scroll({}, {0, -120}, Qt::ShiftModifier);
        check(bar->value() > 40, "shift wheel scroll");
        QString row = "|" + QString(" Column |").repeated(32) + "\n";
        editor.load("wide.md", row + "|" + QString(" --- |").repeated(32) + "\n" + row, false);
        QTest::qWait(80);
        check(bar->maximum() > 0, "wide table scrolls horizontally");
        editor.load("body.md", QString("word ").repeated(100), false);
        QTest::qWait(80);
        check(bar->maximum() == 0, "regular text still wraps after overflowing content");
        const QString json = "{\n  \"languageServer\": {\n    \"languageId\": \"中文😀\",\n    \"arguments\": [\"--stdio\"],\n    \"enabled\": true\n  }\n}";
        editor.load("code.md", "## Example\n\n~~~json\n" + json + "\n~~~\n\nAfter\n\n~~~cpp\nint answer = 42;\n~~~", false);
        QTest::qWait(100);
        auto snapshot = preview->viewport()->grab();
        auto image = snapshot.toImage();
        const auto y = doc->documentLayout()->blockBoundingRect(find(doc, "{")).bottom();
        check(image.pixelColor(qRound(25 * snapshot.devicePixelRatio()), qRound(y * snapshot.devicePixelRatio())) ==
                  QColor(theme::markdown::codeBackground), "code background spans line gaps");
        check(at(doc, "languageServer").foreground().color() == QColor("#6aab73"), "JSON keys highlighted");
        check(at(doc, "--stdio").foreground().color() == QColor("#6aab73"), "Unicode offsets preserve strings");
        auto copy = preview->findChild<QToolButton *>("copyMarkdownCode");
        check(copy && copy->isVisible(), "copy button visible");
        copy->click();
        check(QApplication::clipboard()->text() == json, "copy just the original code");
        editor.load("adjacent.md", "~~~json\n{\n\n}\n~~~\n\n~~~cpp\nint val = 5;\n~~~\n\n~~~cpp\nint v = 6;\n~~~", false);
        QTest::qWait(100);
        auto buttons = preview->findChildren<QToolButton *>("copyMarkdownCode");
        check(buttons.size() == 3, "adjacent fences have individual controls");
        buttons[0]->click();
        check(QApplication::clipboard()->text() == "{\n\n}", "blank lines stay in the code block");
        buttons[2]->click();
        check(QApplication::clipboard()->text() == "int v = 6;", "adjacent code blocks copy separately");
        QSettings().setValue("appearance/fontPoints", 12);
        appearance::applyUiFont();
        editor.applyFont();
        editor.resize(550, 570);
        editor.load("languages.md", R"md(## CSS

```css
.card {
  padding: 12px 16px;
  color: #e0e5ec;
  background: rgba(46, 49, 54, 0.95);
  border-radius: 6px;
}
```

## YAML

```yaml
server:
  name: "本地开发"
  port: 8080
  enabled: true
  tags: [preview, desktop]
```)md", false);
        QTest::qWait(100);
        auto color = [&](const QString &token) { return at(doc, token).foreground().color(); };
        check(at(doc, "padding").fontFixedPitch(), "CSS uses monospace");
        check(color("card") == QColor("#d5b778") && color("rgba") == QColor("#d5b778"),
              "CSS class and function");
        check(color("12") == QColor("#2aacb8") && color("px") == QColor("#6aab73") &&
                  color("#e0e5ec") == QColor("#56a8f5") && color("0.95") == QColor("#2aacb8"),
              "CSS numbers, units, hex colors and decimals");
        check(color("server") == QColor("#cf8e6d") && color("name") == QColor("#cf8e6d") &&
                  color("本地开发") == QColor("#6aab73"), "YAML keys and quoted strings");
        check(color("true") == QColor(theme::markdown::text) && color("8080") == QColor(theme::markdown::text),
              "YAML plain scalars");
        const QString breaks = "| 类别 | 说明 |\n| --- | --- |\n| `TAG`<br>*(活体)* | 文字<BR >换行 |\n\n"
                               "## 后续标题\n\n- **列表正文**和[链接](guide.md)\n- `<br>`\n\n~~~html\nA<br>B\n~~~\n";
        editor.load("breaks.md", breaks, false);
        QTest::qWait(80);
        check(find(doc, "后续标题").blockFormat().headingLevel() == 2 &&
                  find(doc, "列表正文和链接").textList() && at(doc, "链接").isAnchor(),
              "breaks in tables preserve following headings, list text and links");
        check(preview->toPlainText().contains("TAG\n(活体)") && preview->toPlainText().contains("文字\n换行"),
              "table breaks render on separate lines");
        check(find(doc, "<br>").isValid() && find(doc, "A<br>B").isValid() && editor.code->text() == breaks,
              "literal tags in inline and fenced code and source stay intact");
        if (argc > 1) {
            QSettings().setValue("appearance/fontPoints", 15);
            appearance::applyUiFont();
            editor.applyFont();
            QFile architecture(
                QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../../ARCHITECTURE.md"));
            check(architecture.open(QIODevice::ReadOnly), "architecture fixture");
            editor.load("ARCHITECTURE.md", QString::fromUtf8(architecture.readAll()), false);
            editor.setPreviewMode(1);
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
