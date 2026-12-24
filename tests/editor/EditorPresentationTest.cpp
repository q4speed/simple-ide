// SPDX-License-Identifier: GPL-3.0-only
#include "editor/editorpresentation.h"
#include "editor/editor.h"
#include "common/theme.h"
#include "common/appearance.h"
#include <Qsci/qscilexercpp.h>
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
bool await(std::function<bool()> predicate) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < 4000)
        QTest::qWait(10);
    return predicate();
}
int accent(QsciScintilla *view, const QByteArray &word) {
    int pos = view->text().toUtf8().indexOf(word);
    return pos < 0 ? 0
                   : view->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT,
                                         editorpresentation::functionIndicator, pos);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QCoreApplication::setOrganizationName("SimpleIDE.PresentationTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    Editor editor;
    editor.resize(1100, 850);
    editor.show();
    QString text = "#include \"header.h\"\nnamespace demo {\n// commentOnly()\nint sum(int value) {\n    "
                   "const char *text = \"stringOnly()\";\n    return call(value, 42);\n}\n}\n";
    try {
        auto matchesTree = [&] {
            const auto image = editor.code->viewport()->grab().toImage();
            return image.pixelColor(image.rect().center()) == app.palette().color(QPalette::Base);
        };
        editor.load("config.yml", "server:\n  nested:\n    port: 80\nother: true\n", false);
        auto view = editor.code;
        view->SendScintilla(QsciScintilla::SCI_COLOURISE, 0UL, -1L);
        check(!editor.hasPreview() && view->marginWidth(4) > 0, "plain YAML uses source with folding");
        check(view->SendScintilla(QsciScintilla::SCI_GETFOLDLEVEL, 1) & QsciScintilla::SC_FOLDLEVELHEADERFLAG,
              "nested YAML fold header");
        QCoreApplication::processEvents();
        int arrowX = view->marginWidth(4) / 2;
        for (int m = 0; m < 4; ++m) arrowX += view->marginWidth(m);
        const QPoint arrow(arrowX, view->textHeight(1) * 3 / 2);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, arrow);
        check(!view->SendScintilla(QsciScintilla::SCI_GETLINEVISIBLE, 2) &&
              view->SendScintilla(QsciScintilla::SCI_GETLINEVISIBLE, 3), "fold only the nested block");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, arrow);
        check(view->SendScintilla(QsciScintilla::SCI_GETLINEVISIBLE, 2), "click expands YAML again");
        const QString api = R"(openapi: 3.0.3
info:
  title: System settings
  version: 1.0.0
paths:
  '/api/v1/admin/system/login-settings':
    get:
      operationId: getLoginSettings
      responses:
        '200':
          description: Success
    put:
      summary: 保存配置
      requestBody:
        content:
          application/json:
            schema:
              $ref: '#/components/schemas/LoginInput'
components:
  schemas:
    LoginInput:
      type: object
      properties:
        enabled:
          type: boolean
)";
        editor.load("system.yaml", api, false);
        check(editor.hasPreview() && editor.previewMode() == 2, "OpenAPI starts in split mode");
        auto outline = editor.findChild<QTreeWidget *>("openApiOutline");
        check(outline && outline->topLevelItemCount() == 2, "operations and schemas");
        auto ops = outline->topLevelItem(0);
        check(ops->childCount() == 2 && ops->child(0)->text(0).startsWith("GET    /api") &&
              ops->child(1)->text(0).contains("保存配置"), "method, quoted path and summary");
        check(outline->topLevelItem(1)->child(0)->text(0) == "LoginInput", "schema name");
        QCoreApplication::processEvents();
        const auto point = outline->visualItemRect(ops->child(0)).center();
        QTest::mouseClick(outline->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        check(ops->child(0)->childCount() == 4, "click reveals response details");
        QTest::mouseDClick(outline->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        int line, column;
        view->getCursorPosition(&line, &column);
        check(line == 6, "double click locates method");
        view->setText(QString(api).replace("保存配置", "更新配置"));
        check(await([&] { return outline->topLevelItem(0)->child(1)->text(0).contains("更新配置"); }),
              "unsaved changes refresh outline");
        check(outline->topLevelItem(0)->child(0)->isExpanded(), "refresh preserves expanded operation");
        auto put = outline->topLevelItem(0)->child(1);
        put->setExpanded(true);
        auto ref = put->child(put->childCount() - 1);
        check(ref && ref->font(0).pointSize() == appearance::points(), "detail uses editor size");
        outline->scrollToItem(ref);
        QCoreApplication::processEvents();
        QTest::mouseClick(outline->viewport(), Qt::LeftButton, Qt::NoModifier, outline->visualItemRect(ref).center());
        view->getCursorPosition(&line, &column);
        check(line == 20, "detail reference jumps to definition");
        editor.setPreviewMode(0, false);
        view->setCursorPosition(0, 0);
        view->foldLine(18);
        check(!view->SendScintilla(QsciScintilla::SCI_GETLINEVISIBLE, 20), "definition folded");
        const int refPos = view->text().toUtf8().indexOf("#/components");
        check(view->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 23, refPos) == 18,
              "local source reference has link");
        const QPoint linkPoint(view->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0, refPos) + 3,
                               view->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0, refPos) + 5);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, linkPoint);
        view->getCursorPosition(&line, &column);
        check(line == 20 && view->SendScintilla(QsciScintilla::SCI_GETLINEVISIBLE, 20),
              "plain click unfolds and locates target in source mode");
        view->setText(QString(api).replace("#/components", "https://example.org/other.yml#/components"));
        QTest::qWait(250);
        check(!view->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 23,
                                  view->text().toUtf8().indexOf("#/components")), "remote URL stays plain");
        view->setText("# insert\n" + api);
        check(await([&] {
            return view->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 23,
                                       view->text().toUtf8().indexOf("#/components")) == 19;
        }), "source only refreshes shifted definition");
        editor.load("sample.cpp", text, false);
        check(view->marginWidth(4) == 0, "fold gutter removed on file change");
        check(matchesTree(), "syntax editor uses project tree background");
        auto cpp = qobject_cast<QsciLexerCPP *>(editor.code->lexer());
        check(cpp && cpp->color(QsciLexerCPP::Keyword) == QColor("#cf8e6d"), "keyword palette");
        check(cpp->color(QsciLexerCPP::Number) == QColor("#2aacb8"), "number palette");
        check(editor.code->SendScintilla(QsciScintilla::SCI_GETINDENTATIONGUIDES) ==
                  QsciScintilla::SC_IV_LOOKBOTH,
              "logical indentation guides enabled");
        check(await([&] { return accent(editor.code, "call") && accent(editor.code, "sum"); }),
              "visible declarations and calls accented");
        check(!accent(editor.code, "commentOnly") && !accent(editor.code, "stringOnly") &&
                  !accent(editor.code, "return"),
              "comments strings and keywords remain lexer-owned");
        check(editor.code->text() == text && !editor.code->isModified(), "decorations preserve document");
        editor.code->setText(QString(text).replace("call(value, 42)", "call + value"));
        check(await([&] { return !accent(editor.code, "call"); }), "editing removes stale call accents");
        editor.load("sample.cpp", QString(text).replace(QString("call"), QString("newCall")), false);
        editor.setBaseline(text);
        check(await([&] { return editor.hasChanges(); }), "comparison ready");
        editor.navigate(1);
        editor.toggleOriginal();
        auto original = editor.findChild<QsciScintilla *>("originalContent");
        check(original && await([&] { return accent(original, "call"); }),
              "old-code popup uses same call accents");
        editor.findChild<QFrame *>("changeReview")->hide();
        QString large;
        for (int line = 0; line < 250; ++line)
            large += QString("int row%1 = laterCall(%1);\n").arg(line);
        editor.load("scroll.cpp", large, false);
        editor.code->setFirstVisibleLine(180);
        check(await([&] { return accent(editor.code, "laterCall(180)"); }),
              "scroll styles newly visible calls");
        editor.load("plain.txt", "functionLike()", false);
        QTest::qWait(50);
        check(matchesTree(), "plain editor uses project tree background");
        check(!accent(editor.code, "functionLike"), "unsupported languages have no guessed call accents");
        if (argc > 2) {
            QFile file(QString::fromLocal8Bit(argv[1]));
            check(file.open(QIODevice::ReadOnly), "screenshot source");
            editor.load(file.fileName(), QString::fromUtf8(file.readAll()), false);
            editor.code->setCursorPosition(9, 10);
            QTest::qWait(200);
            check(editor.grab().save(QString::fromLocal8Bit(argv[2])), "save presentation screenshot");
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
