// SPDX-License-Identifier: GPL-3.0-only
#include "syntaxgrammar.h"
#include "editor/editor.h"
#include "editor/syntaxlexer.h"
#include <QtTest>
#include <stdexcept>
void check(bool value, const char *text) {
    if (!value)
        throw std::runtime_error(text);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    try {
        QJsonObject grammar{
            {"patterns",
             QJsonArray{QJsonObject{{"include", "#words"}},
                        QJsonObject{{"name", "comment.block"}, {"begin", "/\\*"}, {"end", "\\*/"}}}},
            {"repository",
             QJsonObject{{"words", QJsonObject{{"name", "keyword.control"}, {"match", "\\bword\\b"}}}}}};
        auto program = syntax::compile(grammar);
        check(program->error.isEmpty(), "repository compile");
        auto token = std::make_shared<std::atomic_bool>(false);
        auto body = QByteArray("word\n").repeated(10000);
        auto result = syntax::parse(program, body, {}, 0, body.size(), token);
        check(result.document && result.styles[0] == 1 && result.document->parsedLines >= 10000,
              "repository styles applied");
        auto changed = body;
        changed[changed.size() - 2] = 'X';
        auto incremental =
            syntax::parse(program, changed, result.document, changed.size() - 2, changed.size(), token);
        check(incremental.document->parsedLines <= 2, "last-line edit reuses preceding line states");
        auto block = syntax::parse(program, "/* comment\nbody\n*/ word\n", {}, 0, 24, token);
        check(block.document->lines[1].styles[0] == 3 && block.document->lines[2].styles.back() == 0,
              "multiline region state");
        auto unknown =
            syntax::compile(QJsonObject{{"patterns", QJsonArray{QJsonObject{{"include", "#missing"}}}}});
        check(!unknown->error.isEmpty(), "unresolved reference diagnosed");
        auto canceled = std::make_shared<std::atomic_bool>(true);
        check(syntax::parse(program, body, {}, 0, 10, canceled).canceled, "canceled parse discarded");
        Editor editor;
        editor.load("example.txt", "word\n", false);
        auto lexer = new SyntaxLexer(program, editor.code);
        editor.code->setLexer(lexer);
        editor.show();
        editor.code->SendScintilla(QsciScintilla::SCI_COLOURISE, 0, -1);
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 3000 && editor.code->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, 0) != 1)
            QTest::qWait(10);
        check(editor.code->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, 0) == 1,
              "asynchronous styles reach Scintilla");
        editor.code->setText("plain\n");
        editor.code->SendScintilla(QsciScintilla::SCI_COLOURISE, 0, -1);
        wait.restart();
        while (wait.elapsed() < 3000 && !lexer->idle())
            QTest::qWait(10);
        check(editor.code->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, 0) == 0,
              "stale parse cannot recolor new content");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
