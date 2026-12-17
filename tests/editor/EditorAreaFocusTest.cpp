// SPDX-License-Identifier: GPL-3.0-only
#include "layout/editorareafocus.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 5000)
        QTest::qWait(10);
    return done();
}
QMap<QString, QVariant> savedLayout() {
    QSettings s;
    QMap<QString, QVariant> result;
    for (auto key : s.allKeys())
        if (key.contains("workspace.columns") || key.contains("workspace.output"))
            result[key] = s.value(key);
    return result;
}
} // namespace
int main(int argc, char **argv) {
    if (argc > 1 && QString(argv[1]) == "--worker") {
        QCoreApplication app(argc, argv);
        QTimer::singleShot(30000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.FocusTest");
    QCoreApplication::setApplicationName("EditorFocus");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    workbench::applyStyle(app);
    QPointer<Console> console;
    try {
        for (auto name : {"first.txt", "second.txt", "preview.md"}) {
            QFile f(root.filePath(name));
            check(f.open(QIODevice::WriteOnly), "fixture");
            f.write("content\n");
        }
        QSettings().setValue("shortcuts/navigation.typeDefinition", QStringList{"Ctrl+Shift+F12"});
        QSettings().setValue("shortcuts/maximizeEditor", QStringList{"Ctrl+Shift+F12"});
        ProjectWindow w(root.path());
        w.resize(1200, 900);
        w.show();
        w.open("first.txt");
        w.open("second.txt");
        auto tabs = static_cast<EditorTabs *>(w.tabs);
        auto area = dynamic_cast<EditorAreaFocus *>(w.findChild<QObject *>("editorAreaFocus"));
        QAction *action = nullptr, *files = nullptr;
        for (auto a : shortcuts::commands(&w)) {
            if (a->property("commandId") == "maximizeEditor")
                action = a;
            if (a->property("commandId") == "toggleFiles")
                files = a;
        }
        QAction* typeDefinition = nullptr;
        for (auto command : shortcuts::commands(&w))
            if (command->property("commandId") == "navigation.typeDefinition") typeDefinition = command;
        check(typeDefinition && typeDefinition->shortcut() == QKeySequence("Ctrl+Alt+F12"),
              "legacy conflicting default must migrate automatically");
        check(action->shortcut() == QKeySequence("Ctrl+Shift+F12"), "maximize keeps original shortcut");
        shortcuts::SettingsEditor settingsEditor(&w);
        for (auto button : settingsEditor.findChildren<QPushButton*>())
            if (button->text() == "恢复默认") button->click();
        check(settingsEditor.validationError().isEmpty(),
              qPrintable("restored defaults must be conflict-free: " + settingsEditor.validationError()));
        check(settingsEditor.save(), "restored defaults must save");
        typeDefinition->setShortcut(QKeySequence("Ctrl+Alt+F11"));
        shortcuts::migrateConflictingDefault(&w, typeDefinition, {QKeySequence("Ctrl+Shift+F12")});
        check(typeDefinition->shortcut() == QKeySequence("Ctrl+Alt+F11"), "custom shortcut preserved");
        check(area && action && action->isEnabled(), "maximize command registered and enabled");
        check(!action->property("defaultShortcuts").toStringList().isEmpty(), "shortcut exposed in settings");
        for (auto widget : w.findChildren<QWidget *>())
            if (auto c = dynamic_cast<Console *>(widget))
                console = c;
        auto process =
            console->launch(root.path(), "worker", QCoreApplication::applicationFilePath(), {"--worker"});
        check(await([&] { return process->state() == QProcess::Running; }), "worker started");
        auto left = w.tree->parentWidget();
        auto h = qobject_cast<QSplitter *>(w.centralWidget());
        auto v = qobject_cast<QSplitter *>(h->widget(1));
        auto dock = w.findChild<QDockWidget *>("systemMessages");
        dock->show();
        QTest::qWait(100);
        h->setSizes({280, 900});
        v->setSizes({320, 240});
        QMetaObject::invokeMethod(h, "splitterMoved", Qt::DirectConnection, Q_ARG(int, 280), Q_ARG(int, 1));
        QMetaObject::invokeMethod(v, "splitterMoved", Qt::DirectConnection, Q_ARG(int, 320), Q_ARG(int, 1));
        QTest::qWait(250);
        auto before = savedLayout();
        auto columns = h->sizes(), rows = v->sizes();
        auto geometry = w.geometry();
        int originalWidth = tabs->width();
        auto doubleClick = [&] {
            QTest::mouseDClick(tabs->tabBar(), Qt::LeftButton, Qt::NoModifier,
                               tabs->tabBar()->tabRect(tabs->currentIndex()).center());
            QTest::qWait(70);
        };
        doubleClick();
        check(area->isMaximized() && action->isChecked(), "double click maximizes editor");
        check(left->isHidden() && console->isHidden() && dock->isHidden(), "tool panels hidden");
        check(w.geometry() == geometry && tabs->width() > originalWidth && tabs->count() == 2,
              "only editor area expands");
        check(process->state() == QProcess::Running, "maximizing preserves process");
        if (argc > 1)
            w.grab().save(QString::fromLocal8Bit(argv[1]));
        doubleClick();
        check(!area->isMaximized() && !action->isChecked(), "double click restores editor");
        check(!left->isHidden() && !console->isHidden() && !dock->isHidden(), "original panels restored");
        check(qAbs(h->sizes()[0] - columns[0]) < 3 && qAbs(v->sizes()[1] - rows[1]) < 3,
              "original splitter sizes restored");
        check(savedLayout() == before, "temporary layout does not overwrite saved splitter preferences");
        left->hide();
        console->hide();
        dock->hide();
        action->trigger();
        QTest::qWait(20);
        action->trigger();
        QTest::qWait(70);
        check(left->isHidden() && console->isHidden() && dock->isHidden(),
              "originally hidden panels stay hidden");
        left->show();
        console->show();
        QTest::qWait(60);
        action->trigger();
        action->trigger();
        action->trigger();
        QTest::qWait(50);
        check(area->isMaximized(), "rapid toggles keep latest state");
        files->trigger();
        QTest::qWait(70);
        check(!area->isMaximized() && !left->isHidden(), "opening Files exits editor-only mode");
        action->trigger();
        console->show();
        QTest::qWait(70);
        check(!area->isMaximized() && !console->isHidden(), "opening console exits editor-only mode");
        action->trigger();
        w.resize(1350, 950);
        QTest::qWait(50);
        action->trigger();
        QTest::qWait(70);
        check(!left->isHidden() && !console->isHidden() && !h->property("layoutStateSuspended").toBool(),
              "restore after resize releases layout suspension");
        w.open("preview.md");
        auto editor = static_cast<Editor *>(tabs->currentWidget());
        editor->setMarkdownMode(2);
        QTest::qWait(60);
        auto inner = editor->findChild<QSplitter *>("layout/editor.markdown");
        check(inner && inner->isVisible(), "Markdown comparison available");
        action->trigger();
        QTest::qWait(50);
        inner->setSizes({700, 300});
        QMetaObject::invokeMethod(inner, "splitterMoved", Qt::DirectConnection, Q_ARG(int, 700),
                                  Q_ARG(int, 1));
        QTest::qWait(220);
        bool savedInner = false;
        for (auto key : QSettings().allKeys())
            if (key.endsWith("/splitter/editor.markdown"))
                savedInner = !QSettings().value(key).toMap().value("sizes").toList().isEmpty();
        check(savedInner, "inner editor drags still persist while maximized");
        action->trigger();
        QTest::qWait(60);
        auto sizes = inner->sizes();
        check(qAbs(double(sizes[0]) / qMax(1, sizes[0] + sizes[1]) - .7) < .05,
              "restore retains intentional inner split adjustment");
        action->trigger();
        while (tabs->count())
            check(tabs->closePage(tabs->widget(0)), "close file");
        QTest::qWait(50);
        check(!area->isMaximized() && !action->isEnabled() && !left->isHidden(),
              "last closed file restores layout");
        check(process->state() == QProcess::Running, "closing file tabs preserves process");
        console->stopAll();
        check(await([&] { return !console->hasRunningSessions(); }), "worker cleanup");
        tabs->tabBarDoubleClicked(-1);
        check(!area->isMaximized(), "empty tab strip cannot maximize");
        // A project may be destroyed while its editor-only layout is still active.
        {
            auto other = std::make_unique<ProjectWindow>(root.path());
            other->show();
            other->open("first.txt");
            QTest::qWait(50);
            other->tabs->tabBarDoubleClicked(0);
            QTest::qWait(50);
            auto otherArea = dynamic_cast<EditorAreaFocus *>(other->findChild<QObject *>("editorAreaFocus"));
            check(otherArea->isMaximized() && !area->isMaximized(), "project layout modes stay independent");
            auto newDock = other->findChild<QDockWidget *>("systemMessages");
            newDock->show();
            QTest::qWait(60);
            check(!otherArea->isMaximized(), "first dock show exits maximized editor");
            other->resizeDocks({newDock}, {300}, Qt::Vertical);
            QTest::qWait(240);
            int savedHeight = 0;
            for (auto key : QSettings().allKeys())
                if (key.endsWith("/dock/messages.height"))
                    savedHeight = QSettings().value(key).toInt();
            check(qAbs(savedHeight - newDock->height()) < 4,
                  "first revealed dock resumes height persistence");
            other->tabs->tabBarDoubleClicked(0);
            QTest::qWait(30);
            other.reset();
            QTest::qWait(30);
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        if (console)
            console->stopAll();
        return 1;
    }
}
