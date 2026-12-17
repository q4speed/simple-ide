// SPDX-License-Identifier: GPL-3.0-only
#include "editor/editor.h"
#include "languageregistry.h"
#include "editor/syntaxlexer.h"
#include "common/theme.h"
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
    while (!predicate() && timer.elapsed() < 5000)
        QTest::qWait(10);
    return predicate();
}
QByteArray read(QString path) {
    QFile file(path);
    check(file.open(QIODevice::ReadOnly), "read fixture");
    return file.readAll();
}
void put(QString path, QByteArray data) {
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "write fixture");
    file.write(data);
}
int styleAt(const QByteArray &source, const QByteArray &styles, QByteArray word) {
    int pos = source.indexOf(word);
    check(pos >= 0 && pos < styles.size(), "style sample exists");
    return (unsigned char)styles[pos];
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings, custom;
    QCoreApplication::setOrganizationName("SimpleIDE.VueTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    try {
        check(argc > 1, "package path supplied");
        auto package = QString::fromLocal8Bit(argv[1]);
        auto source = read(QDir(package).filePath("Example.vue"));
        languages::Registry registry;
        auto builtin = registry.match("Component.vue");
        check(builtin.id == "vue" && builtin.grammar && builtin.grammar->error.isEmpty(),
              "builtin Vue resource available");
        auto cancel = std::make_shared<std::atomic_bool>(false);
        auto parsed = syntax::parse(builtin.grammar, source, {}, 0, source.size(), cancel);
        check(parsed.document && parsed.styles.size() == source.size() &&
                  parsed.document->diagnostic.isEmpty(),
              "Vue parses without degradation");
        auto expect = [&](QByteArray word, int style) {
            check(styleAt(source, parsed.styles, word) == style,
                  qPrintable("style: " + QString::fromUtf8(word)));
        };
        expect("<template", 6);
        expect("v-if", 10);
        expect("@click", 10);
        expect("toUpperCase", 7);
        expect("const title", 1);
        expect("'vue'", 2);
        expect("ref(0)", 7);
        expect("0)", 4);
        expect("12px", 4);
        expect("padding", 8);
        expect("$accent", 10);
        expect("</style", 6);
        expect("<script> 不", 3);
        expect("lang=", 8);
        QByteArray tricky(
            "<script>\nconst sample = '<style>fake</style>';\n/* <template> ignored "
            "*/\n</script>\n<style>\na { color: red; }\n</style>\n<template>{{ count + 123 }}</template>\n");
        auto nested = syntax::parse(builtin.grammar, tricky, {}, 0, tricky.size(), cancel);
        check(styleAt(tricky, nested.styles, "<style>fake") == 2 &&
                  styleAt(tricky, nested.styles, "<template> ignored") == 3 &&
                  styleAt(tricky, nested.styles, "123") == 4,
              "strings comments and following block boundaries remain isolated");
        auto changed = source;
        changed.replace("const title", "let title");
        auto updated = syntax::parse(builtin.grammar, changed, parsed.document, 0, changed.size(), cancel);
        check(styleAt(changed, updated.styles, "let title") == 1 &&
                  updated.document->parsedLines < parsed.document->parsedLines,
              "embedded language edits reuse unchanged line states");
        for (const auto &name : QDir(package).entryList({"*.json"}, QDir::Files))
            put(custom.filePath(name), read(QDir(package).filePath(name)));
        check(registry.reload({custom.path()}).isEmpty() &&
                  registry.match("Component.vue").id == "simple.vue",
              "external Vue language package overrides builtin using same grammar");
        auto validGeneration = registry.generation();
        auto manifest = QJsonDocument::fromJson(read(custom.filePath("language.json"))).object();
        auto spec = manifest["syntax"].toObject();
        spec["embeddedGrammars"] = QJsonObject{{"source.js", "../outside.json"}};
        manifest["syntax"] = spec;
        put(custom.filePath("language.json"), QJsonDocument(manifest).toJson());
        check(!registry.reload({custom.path()}, true).isEmpty() && registry.generation() == validGeneration &&
                  registry.match("Component.vue").id == "simple.vue",
              "invalid embedded path keeps previous valid registry");
        QJsonObject root{{"patterns", QJsonArray{QJsonObject{{"include", "source.missing"}}}}};
        check(!syntax::compile(root)->error.isEmpty(), "undeclared external grammar fails explicitly");
        QHash<QString, QJsonObject> cycles{
            {"a", QJsonObject{{"patterns", QJsonArray{QJsonObject{{"include", "b"}}}}}},
            {"b", QJsonObject{{"patterns", QJsonArray{QJsonObject{{"include", "a"}}}}}}};
        check(!syntax::compile(QJsonObject{{"patterns", QJsonArray{QJsonObject{{"include", "a"}}}}}, cycles)
                   ->error.isEmpty(),
              "cyclic embedded includes rejected");
        Editor editor;
        editor.resize(1050, 900);
        editor.show();
        editor.load("Example.vue", QString::fromUtf8(source), false);
        auto lexer = dynamic_cast<SyntaxLexer *>(editor.code->lexer());
        int pos = source.indexOf("toUpperCase");
        check(lexer && await([&] {
                  return lexer->idle() && editor.code->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, pos) == 7;
              }),
              "Vue async styles reach editor");
        editor.setBaseline(QString::fromUtf8(source).replace("const count", "let count"));
        check(await([&] { return editor.hasChanges(); }), "Vue diff ready");
        editor.navigate(1);
        editor.toggleOriginal();
        auto original = editor.findChild<QsciScintilla *>("originalContent");
        check(original && await([&] {
                  return original->text().contains("let count") &&
                         original->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, 0) == 1;
              }),
              "old Vue block retains syntax styles");
        editor.findChild<QFrame *>("changeReview")->hide();
        editor.code->setText("<template>{{ true }}</template>");
        check(await([&] {
                  return lexer->idle() && editor.code->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, 13) == 1;
              }),
              "new Vue revision replaces old style result");
        if (argc > 2) {
            editor.load("Example.vue", QString::fromUtf8(source), false);
            QTest::qWait(250);
            check(editor.grab().save(QString::fromLocal8Bit(argv[2])), "save Vue screenshot");
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
