// SPDX-License-Identifier: GPL-3.0-only
#include "project/projecthost.h"
#include <QtTest>
#include <stdexcept>
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir root, settings;
    QCoreApplication::setOrganizationName("SimpleIDE.ProjectRestoreTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    auto a = root.filePath("a"), b = root.filePath("b");
    QDir().mkpath(a);
    QDir().mkpath(b);
    a = QFileInfo(a).canonicalFilePath();
    b = QFileInfo(b).canonicalFilePath();
    int created = 0;
    auto factory = [&](QString path, QWidget *parent) {
        ++created;
        auto view = new QWidget(parent);
        view->setWindowTitle(path);
        // Simulate legacy page code updating workspace while the shell restores pages.
        QSettings().setValue("workspace", path);
        return ProjectHost::Page{view, nullptr, [] { return true; }, [] {}, {}};
    };
    try {
        QSettings().setValue("projects/open", QStringList{a, b});
        QSettings().setValue("projects/active", b);
        QSettings().setValue("workspace", a);
        check(ProjectHost::startupProject() == b, "last selected project overrides legacy workspace");
        {
            ProjectHost host(factory);
            host.restore();
            check(host.projectPaths() == QStringList{a, b} && host.currentProject()->windowTitle() == b &&
                      created == 1,
                  "restore selected second tab without eagerly loading other projects");
            host.openProject(a);
            host.projectTabs()->moveTab(0, 1);
            check(host.projectPaths() == QStringList{b, a},
                  "project order moves independently from active path");
            check(host.close(), "close restored session");
            check(QSettings().value("projects/active") == a,
                  "exit guards preserve original selected project");
        }
        QSettings().setValue("workspace", b);
        created = 0;
        {
            ProjectHost host(factory);
            host.restore();
            check(host.projectPaths() == QStringList{b, a} && host.projectTabs()->currentIndex() == 1 &&
                      host.currentProject()->windowTitle() == a && created == 1,
                  "restart restores last viewed tab and order");
            host.close();
        }
        {
            ProjectHost host(factory);
            host.restore(b);
            check(host.currentProject()->windowTitle() == b && host.projectPaths() == QStringList{b, a},
                  "explicit project request wins without reordering tabs");
            host.close();
        }
        QSettings().setValue("projects/active", root.filePath("missing"));
        QSettings().setValue("workspace", root.filePath("missing"));
        check(ProjectHost::startupProject() == b, "deleted last project falls back to a valid open project");
        QSettings().remove("projects/active");
        QSettings().setValue("workspace", a);
        check(ProjectHost::startupProject() == a, "legacy last workspace migrates without losing selection");
        check(ProjectHost::startupProject(root.filePath("missing")).isEmpty(),
              "invalid explicit request is not silently replaced");
        QSettings().clear();
        check(ProjectHost::startupProject().isEmpty(),
              "first startup never treats empty path as current working directory");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
