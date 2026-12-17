// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include "layout/layoutstate.h"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE");
    QCoreApplication::setApplicationName("Simple IDE");
    QGuiApplication::setApplicationDisplayName("Simple IDE");
    QCoreApplication::setApplicationVersion(IDE_VERSION);
    QApplication::setWindowIcon(QIcon(":/app/icons/simple-ide.png"));
#ifdef Q_OS_LINUX
    QGuiApplication::setDesktopFileName("org.simpleide.desktop");
#endif
    workbench::applyStyle(app);
    appearance::applyUiFont();
    QString root = ProjectHost::startupProject(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString{});
    if (root.isEmpty() || !QFileInfo(root).isDir())
        root = QFileDialog::getExistingDirectory(nullptr, "选择项目文件夹");
    if (root.isEmpty())
        return 0;
    ProjectHost *shell = nullptr;
    ProjectHost host([&](const QString &path, QWidget *parent) {
        auto page = new ProjectWindow(path, parent);
        page->openProjectRequested = [&](const QString &target) { shell->openProject(target); };
        page->closeProjectRequested = [&, path] { shell->closeProject(shell->projectPaths().indexOf(path)); };
        return ProjectHost::Page{
            page, page->menuBar(), [page] { return page->confirmProjectClose(); },
            [page] { page->stopProject(); },
            [page](bool active, const QStringList &paths) { page->setSessionActive(active, paths); },
            [page] { return page->prepareApplicationExit(); }, [page] { return page->hasRunningTasks(); }, [page] { return page->closeStillValid(); }};
    });
    layoutstate::window(&host,"application");
    shell = &host;
    host.restore(root);
    host.show();
    return app.exec();
}
