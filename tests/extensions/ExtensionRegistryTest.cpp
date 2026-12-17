// SPDX-License-Identifier: GPL-3.0-only
#include "languageregistry.h"
#include "pluginregistry.h"
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void put(QString path, QByteArray bytes) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir, second;
        auto manifest = QByteArray(
            R"({"apiVersion":1,"id":"test.lang","name":"Test","filenames":["Buildfile"],"extensions":[".special"],"syntax":{"kind":"lexilla","lexer":"python","keywordSets":{"0":["custom"]}}})");
        put(dir.filePath("language.json"), manifest);
        languages::Registry languages;
        check(languages.reload({dir.path()}).isEmpty(), "load language");
        check(languages.match("/project/Buildfile").id == "test.lang", "filename recognition");
        check(languages.match("one.special").keywords.value(0).contains("custom"), "keyword sets");
        auto generation = languages.generation();
        put(dir.filePath("language.json"), "bad");
        check(!languages.reload({dir.path()}, true).isEmpty() && languages.generation() == generation &&
                  languages.match("one.special").id == "test.lang",
              "failed reload retains valid registry");
        auto plugin = QByteArray(
            R"({"apiVersion":1,"id":"test.plugin","runtime":"python3","entry":"entry.py","commands":[{"id":"run","title":"Run"}]})");
        put(dir.filePath("entry.py"), "pass");
        put(dir.filePath("plugin.json"), plugin);
        plugins::Registry plugins;
        check(plugins.reload({dir.path()}).isEmpty() && plugins.commands().size() == 1, "load plugin");
        put(second.filePath("entry.py"), "pass");
        put(second.filePath("plugin.json"), plugin.replace("\"run\"", "\"other\""));
        check(!plugins.reload({dir.path(), second.path()}, true).isEmpty() && plugins.commands().size() == 1,
              "duplicate package ID rejected transactionally");
        check(!plugins::response({0, "not json", {}}).error.isEmpty(), "invalid response");
        check(!plugins::response({7, {}, {}}).error.isEmpty(), "silent nonzero exit remains failure");
        auto bytes = QJsonDocument(QJsonObject{{"message", QString(5000, 'x')}}).toJson();
        check(!plugins::response({0, bytes, {}}).error.isEmpty(), "message cap");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
