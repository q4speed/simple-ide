// SPDX-License-Identifier: GPL-3.0-only
#include "navigation/codenavigation.h"
#include "editor/editor.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
void put(QString path, QString text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "write UI fixture");
    file.write(text.toUtf8());
}
bool await(std::function<bool()> fn) {
    QElapsedTimer timer;
    timer.start();
    while (!fn() && timer.elapsed() < 20000)
        QTest::qWait(10);
    return fn();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc < 5)
        return 2;
    QCoreApplication::setOrganizationName("SimpleIDE.WebNavigationUiTest");
    QTemporaryDir preferences, workspace;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    QSettings settings;
    const QString key = "navigation/servers/javascript/";
    settings.setValue(key + "program", QString::fromLocal8Bit(argv[1]));
    settings.setValue(key + "arguments", QStringList{QString::fromLocal8Bit(argv[2]), "--stdio"});
    settings.setValue(key + "typescriptSdk", QString::fromLocal8Bit(argv[3]));
    settings.setValue(key + "vuePlugin", QString::fromLocal8Bit(argv[4]));
    languages::reload();
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QString root = QFileInfo(workspace.path()).canonicalFilePath();
    put(root + "/tsconfig.json", "{\"compilerOptions\":{\"baseUrl\":\".\",\"paths\":{\"@/*\":[\"src/"
                                 "*\"]}},\"include\":[\"src/**/*\"]}");
    put(root + "/src/helper.ts", "export function target(){return 42;}\n");
    QString source = "<script setup lang=\"ts\">\nimport { target } from '@/helper';\ntarget();\n</script>\n";
    put(root + "/src/App.vue", source);
    try {
        ProjectWindow project(root);
        project.resize(1100, 700);
        project.show();
        project.open("src/helper.ts");
        auto helper = static_cast<Editor *>(project.tabs->currentWidget());
        helper->code->setText("\n\nexport function target(){return 42;}\n");
        helper->code->setModified(true);
        project.open("src/App.vue");
        auto vue = static_cast<Editor *>(project.tabs->currentWidget());
        check(vue != helper, "Vue editor opened independently");
        auto nav = dynamic_cast<CodeNavigation *>(
            project.findChild<QObject *>("codeNavigation", Qt::FindDirectChildrenOnly));
        check(nav, "navigation controller attached");
        QStringList feedback;
        nav->feedback = [&](auto text) { feedback << text; };
        vue->code->setCursorPosition(2, 1);
        nav->go(vue);
        check(await([&] { return project.tabs->currentWidget() == helper; }),
              "Vue click opens existing TypeScript draft tab");
        int line = 0, column = 0;
        helper->code->getCursorPosition(&line, &column);
        check(line == 2 && helper->code->isModified(),
              "target location reflects unsaved TypeScript buffer without saving it");
        int active = 0;
        for (auto object : nav->findChildren<QObject *>(QString(), Qt::FindDirectChildrenOnly))
            if (auto client = dynamic_cast<navigation::Client *>(object); client && client->running())
                ++active;
        check(active == 1, "Vue and TS share one language service session");
        nav->back(helper);
        check(project.tabs->currentWidget() == vue, "back restores Vue source tab");
        check(feedback.isEmpty(), "successful web navigation emits no routine messages");
        QTimer::singleShot(150, &app, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (auto tabs = dialog->findChild<QTabWidget *>())
                tabs->setCurrentIndex(2);
            if (argc > 5)
                dialog->grab().save(QString::fromLocal8Bit(argv[5]));
            check(dialog->findChild<QLineEdit *>("typescriptSdk") &&
                      dialog->findChild<QLineEdit *>("vuePlugin"),
                  "web settings use common service UI");
            dialog->reject();
        });
        nav->configure();
        nav->stop();
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
