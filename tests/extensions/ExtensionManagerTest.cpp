// SPDX-License-Identifier: GPL-3.0-only
#include "settings/extensionmanager.h"
#include "editor/editor.h"
#include "extensionstate.h"
#include "languageregistry.h"
#include "launchtypes.h"
#include "pluginregistry.h"
#include "common/theme.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
void put(QString path, QByteArray bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    check(f.open(QIODevice::WriteOnly), "fixture write");
    f.write(bytes);
}
extensionmanager::Entry find(QString kind, QString identity) {
    for (const auto &entry : extensionmanager::entries())
        if (entry.kind == kind && entry.identity() == identity)
            return entry;
    throw std::runtime_error(("extension missing: " + kind + ":" + identity).toStdString());
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE.ExtensionManagerTest");
    QCoreApplication::setApplicationVersion("0.1.55");
    QTemporaryDir settings, root;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    try {
        using namespace extensionmanager;
        reload();
        auto builtin = find("builtinLanguages", "vue");
        check(builtin.builtin && builtin.enabled, "builtin inventory");
        auto language = QDir(QFileInfo(root.path()).canonicalFilePath()).filePath("custom-vue");
        put(language + "/language.json",
            R"({"apiVersion":1,"id":"custom.vue","name":"Custom Vue","version":"2.1","extensions":[".vue"],"syntax":{"kind":"lexilla","lexer":"html"}})");
        check(installDirectory(language).isEmpty(), "install local language");
        auto custom = find("languages", language);
        check(custom.version == "2.1" && custom.effective.contains(".vue") &&
                  find("builtinLanguages", "vue").effective.isEmpty(),
              "version and effective override");
        check(setEnabled(builtin, false).isEmpty() && languages::registry().match("a.vue").id == "custom.vue",
              "builtin disable preserves external override");
        check(setEnabled(custom, false).isEmpty() && languages::registry().match("a.vue").id.isEmpty(),
              "both disabled fall back to plain text");
        check(!extensionstate::enabled("languages", language) &&
                  QSettings().value(extensionstate::key("languages")).toStringList().contains(language),
              "disabled preference persisted");
        check(setEnabled(builtin, true).isEmpty() && languages::registry().match("a.vue").id == "vue",
              "builtin can be restored");
        extensionmanager::remove(custom);
        check(QFileInfo::exists(language + "/language.json"), "remove preserves source files");
        auto plugin = QDir(QFileInfo(root.path()).canonicalFilePath()).filePath("command");
        put(plugin + "/entry.py", "pass");
        put(plugin + "/plugin.json",
            R"({"apiVersion":1,"id":"test.command","name":"Command","version":"1.0","runtime":"python3","entry":"entry.py","commands":[{"id":"count","title":"Count"}]})");
        check(installDirectory(plugin).isEmpty() && plugins::registry().commands().size() == 1,
              "plugin installed without execution");
        auto bad = QDir(QFileInfo(root.path()).canonicalFilePath()).filePath("broken");
        put(bad + "/plugin.json", "invalid");
        auto configured = QSettings().value("plugins").toStringList();
        configured << bad;
        QSettings().setValue("plugins", configured);
        reload();
        check(plugins::registry().commands().size() == 1, "bad reload keeps previous valid commands");
        auto command = find("plugins", plugin);
        check(setEnabled(command, false).isEmpty() && plugins::registry().commands().isEmpty(),
              "disable wins despite another broken package");
        check(!setEnabled(command, true).isEmpty() && !extensionstate::enabled("plugins", plugin),
              "failed enable retains disabled state");
        extensionmanager::remove(find("plugins", bad));
        check(setEnabled(command, true).isEmpty() && plugins::registry().commands().size() == 1,
              "enable after error corrected");
        auto launcher = QDir(QFileInfo(root.path()).canonicalFilePath()).filePath("launcher");
        put(launcher + "/provider.py", "pass");
        put(launcher + "/launch.json",
            R"({"apiVersion":1,"id":"test.launch","name":"Runner","runtime":"python3","entry":"provider.py","filenames":["*.test-run"]})");
        check(installDirectory(launcher).isEmpty(), "launch extension installed");
        auto launch = find("launchProviders", launcher);
        launches::Registry previous(extensionstate::directories("launchProviders"));
        check(!previous.type("test.launch").id.isEmpty(), "launch type available");
        check(setEnabled(launch, false).isEmpty(), "launch extension disabled");
        previous.retainDirectories(extensionstate::directories("launchProviders"));
        check(previous.type("test.launch").id.isEmpty(), "disabled launch type cannot survive fallback");
        auto invalid = QDir(QFileInfo(root.path()).canonicalFilePath()).filePath("invalid-language");
        put(invalid + "/language.json", "invalid");
        check(!installDirectory(invalid).isEmpty(), "invalid install reports error");
        auto failed = find("languages", invalid);
        check(!failed.enabled && !failed.error.isEmpty(), "invalid package remains visible and disabled");
        extensionmanager::remove(failed);
        extensionmanager::remove(command);
        extensionmanager::remove(launch);
        Dialog dialog;
        dialog.show();
        auto list = dialog.findChild<QTreeWidget *>("extensionList");
        check(list, "manager list");
        QTreeWidgetItem *vue = nullptr;
        for (int i = 0; i < list->topLevelItemCount(); ++i)
            if (list->topLevelItem(i)->text(0) == "Vue")
                vue = list->topLevelItem(i);
        check(vue, "Vue row");
        list->setCurrentItem(vue);
        check(!dialog.findChild<QPushButton *>("extensionRemove")->isEnabled(), "builtin remove disabled");
        Editor editor;
        editor.load("example.vue", "<template>{{ true }}</template>", false);
        check(editor.code->lexer(), "Vue enabled initially");
        dialog.findChild<QPushButton *>("extensionToggle")->click();
        editor.refreshLanguages();
        check(!editor.code->lexer(), "manager toggle actually disables highlighting");
        dialog.findChild<QPushButton *>("extensionToggle")->click();
        editor.refreshLanguages();
        check(editor.code->lexer(), "manager restores highlighting");
        dialog.findChild<QPushButton *>("extensionReload")->click();
        check(dialog.findChild<QLabel *>("extensionDetails")->text().contains("0.1.55"),
              "version shown in details");
        QTest::qWait(80);
        if (argc > 1)
            check(dialog.grab().save(QString::fromLocal8Bit(argv[1])), "save manager screenshot");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
