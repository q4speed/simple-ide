// SPDX-License-Identifier: GPL-3.0-only
#include "editor/editorpresentation.h"
#include "editor/editor.h"
#include "common/theme.h"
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
        editor.load("sample.cpp", text, false);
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
