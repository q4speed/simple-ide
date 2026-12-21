// SPDX-License-Identifier: GPL-3.0-only
#include "console/console.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
void git(const QString &root, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(root);
    p.start("git", args);
    check(p.waitForFinished(10000) && p.exitCode() == 0, "git fixture");
}
QString selected(QTabWidget *tabs) { return tabs->currentWidget()->property("gitPage").toString(); }
QTabWidget *toolTabs(Console &console) { return console.findChild<QTabWidget *>("consoleTabs"); }
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QCoreApplication::setOrganizationName("SimpleIDE.GitViewStateTest");
    QTemporaryDir config, repo, other;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    try {
        git(repo.path(), {"init", "-q"});
        git(repo.path(), {"config", "user.name", "Fixture"});
        git(repo.path(), {"config", "user.email", "fixture@example.invalid"});
        git(repo.path(), {"commit", "--allow-empty", "-qm", "base"});
        {
            Console console;
            console.resize(1100, 400);
            console.showGit(repo.path());
            auto tabs = toolTabs(console);
            check(tabs && tabs->count() == 2 && tabs->tabText(0) == "Local Changes" &&
                      tabs->tabText(1) == "Log",
                  "Git view always creates both fixed tabs");
            check(selected(tabs) == "changes", "first open selects Local Changes");
            for (int i = 0; i < 2; ++i) {
                check(!tabs->tabBar()->tabButton(i, QTabBar::LeftSide) &&
                          !tabs->tabBar()->tabButton(i, QTabBar::RightSide),
                      "fixed Git tabs have no close controls");
                QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection, Q_ARG(int, i));
                check(tabs->count() == 2, "fixed Git pages ignore close requests");
            }
            tabs->setCurrentIndex(1);
            console.hide();
            console.showGit(repo.path());
            check(selected(tabs) == "log", "reopen restores most recently selected Git tab");
            auto output = new QWidget;
            tabs->addTab(output, "Output");
            tabs->setCurrentWidget(output);
            check(tabs->tabBar()->tabButton(2, QTabBar::RightSide) ||
                      tabs->tabBar()->tabButton(2, QTabBar::LeftSide),
                  "ordinary output tabs remain closable");
        }
        {
            Console console;
            console.resize(1100, 400);
            console.showGit(repo.path());
            auto tabs = toolTabs(console);
            check(selected(tabs) == "log", "last Git tab survives Console recreation and non-Git selection");
            {
                Console explicitChoice;
                explicitChoice.showLocalChanges(repo.path());
            }
            {
                Console restored;
                restored.showGit(repo.path());
                check(selected(toolTabs(restored)) == "changes",
                      "direct first-open Local Changes overrides a previously saved Log tab");
            }

            console.showLocalChanges(repo.path());
            check(selected(tabs) == "changes", "explicit Local Changes command overrides restored tab");
            auto output = new QWidget;
            tabs->addTab(output, "Output");
            tabs->setCurrentWidget(output);
            QMetaObject::invokeMethod(tabs, "tabCloseRequested", Qt::DirectConnection, Q_ARG(int, 2));
            check(tabs->count() == 2, "ordinary close preserves fixed Git tabs");
            console.showLocalChanges(repo.path());
        }
        {
            Console console;
            console.showGit(other.path());
            check(selected(toolTabs(console)) == "changes", "selection isolated per project");
            console.showGit(repo.path());
            check(selected(toolTabs(console)) == "changes",
                  "explicit selection persisted for original project");
        }
        {
            ProjectWindow project(repo.path());
            project.resize(1100, 780);
            project.show();
            QTest::qWait(50);
            QAction *action = nullptr;
            for (auto candidate : project.findChildren<QAction *>())
                if (candidate->property("commandId").toString() == "gitView")
                    action = candidate;
            check(action, "Git view is a configurable command");
            bool direct = false;
            for (auto button : project.findChildren<QToolButton *>())
                if (button->defaultAction() == action)
                    direct = button->menu() == nullptr;
            check(direct, "activity bar opens Git directly without secondary menu");
            QElapsedTimer ready;
            ready.start();
            while (!action->isEnabled() && ready.elapsed() < 15000)
                QTest::qWait(10);
            check(action->isEnabled(), "repository actions ready");
            action->trigger();
            Console *console = nullptr;
            for (auto candidate : project.findChildren<QObject *>())
                if (auto value = dynamic_cast<Console *>(candidate))
                    console = value;
            check(console, "project Console exists");
            check(console->isVisible() && console->gitViewActive(), "Git activity opens view");
            auto tabs = toolTabs(*console);
            tabs->setCurrentIndex(1);
            action->trigger();
            check(!console->isVisible(), "clicking active Git button collapses view");
            action->trigger();
            check(console->isVisible() && selected(tabs) == "log",
                  "activity button restores last Git tab after collapse");
            auto collapse = tabs->findChild<QToolButton *>("collapseToolPanel");
            check(collapse && collapse->isVisible(), "Git panel has collapse control");
            auto logPage = tabs->currentWidget();
            collapse->click();
            check(console->isHidden() && tabs->currentWidget() == logPage, "collapse keeps Git tab");
            console->togglePanel->trigger();
            check(console->isVisible() && tabs->currentWidget() == logPage, "view menu restores Git tab");
            QTest::qWait(250);
            if (argc > 1)
                console->grab().save(QString::fromLocal8Bit(argv[1]));
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
