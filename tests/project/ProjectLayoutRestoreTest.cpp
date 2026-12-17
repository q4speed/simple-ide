// SPDX-License-Identifier: GPL-3.0-only
#include "layout/layoutstate.h"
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
QString columnsKey(const QString &root) {
    return "layout/v1/" +
           QString::fromLatin1(
               QCryptographicHash::hash(QDir(root).absolutePath().toUtf8(), QCryptographicHash::Sha256)
                   .toHex()) +
           "/splitter/workspace.columns";
}
void drag(QSplitter *split, int width) {
    split->setSizes({width, split->width() - split->handleWidth() - width});
    QMetaObject::invokeMethod(split, "splitterMoved", Qt::DirectConnection, Q_ARG(int, width), Q_ARG(int, 1));
    QTest::qWait(50);
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QCoreApplication::setOrganizationName("SimpleIDE.ProjectLayoutTest");
    QCoreApplication::setApplicationName("ProjectLayout");
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir config, root;
    bool probe = argc > 3 && QString(argv[1]) == "--probe";
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       probe ? QString::fromLocal8Bit(argv[2]) : config.path());
    workbench::applyStyle(app);
    try {
        auto path = probe ? QString::fromLocal8Bit(argv[3]) : root.path();
        path = recentprojects::normalized(path);
        auto factory = [](const QString &p, QWidget *parent) {
            auto w = new ProjectWindow(p, parent);
            return ProjectHost::Page{
                w, w->menuBar(), [] { return true; }, [w] { w->stopProject(); },
                [w](bool active, const QStringList &paths) { w->setSessionActive(active, paths); }};
        };
        if (!probe) {
            QFile f(QDir(path).filePath("readme.md"));
            check(f.open(QIODevice::WriteOnly), "fixture");
            f.write("# Reading\n\nText\n");
            f.close();
            // Existing v1 stores actual dragged pixel sizes, even though it previously restored their ratio.
            QSettings().setValue(columnsKey(path), QVariantMap{{"orientation", int(Qt::Horizontal)},
                                                               {"sizes", QVariantList{301, 2203}}});
        }
        {
            ProjectHost host(factory);
            if (!probe)
                host.resize(1190, 820);
            layoutstate::window(&host, "application");
            host.restore(path);
            host.show();
            auto page = static_cast<ProjectWindow *>(host.currentProject());
            auto split = qobject_cast<QSplitter *>(page->centralWidget());
            check(await([&] { return page->tree->topLevelItemCount() > 0; }), "hosted project tree loaded");
            QTest::qWait(100);
            check(page->tabs->count() == 0, "reopened project starts with an empty editor");
            if (probe) {
                check(qAbs(split->sizes()[0] - 320) < 3, "cold process preserves dragged sidebar pixels");
                check(qAbs(host.width() - 700) < 5 && qAbs(host.height() - 620) < 5,
                      "cold process restores main window size");
                return 0;
            }
            check(qAbs(split->sizes()[0] - 301) < 3, "legacy 301px sidebar must not shrink to its old ratio");
            host.resize(700, 620);
            QTest::qWait(70);
            check(qAbs(split->sizes()[0] - 301) < 3, "narrower window keeps tool width");
            host.resize(1300, 780);
            QTest::qWait(70);
            check(qAbs(split->sizes()[0] - 301) < 3, "larger window keeps tool width");
            drag(split, 320);
            check(qAbs(split->sizes()[0] - 320) < 3, "new user drag accepted");
            page->open("readme.md");
            QTest::qWait(50);
            check(qAbs(split->sizes()[0] - 320) < 3, "opening Markdown cannot change sidebar width");
            page->tabs->tabBarDoubleClicked(0);
            QTest::qWait(40);
            host.resize(1000, 720);
            page->tabs->tabBarDoubleClicked(0);
            QTest::qWait(90);
            check(qAbs(split->sizes()[0] - 320) < 3, "maximize restore after resizing retains tool pixels");
            // Close in the temporary editor-only mode: its hidden split must not replace normal preferences.
            page->tabs->tabBarDoubleClicked(0);
            QTest::qWait(30);
            host.resize(700, 620);
            host.move(40, 40);
            QTest::qWait(250);
            check(host.close(), "host closes");
        }
        QProcess cold;
        cold.start(QCoreApplication::applicationFilePath(), {"--probe", config.path(), path});
        check(cold.waitForFinished(12000), "cold restart completes");
        if (cold.exitCode())
            qCritical() << cold.readAllStandardError();
        check(cold.exitStatus() == QProcess::NormalExit && cold.exitCode() == 0,
              "host startup restores layout across processes");
        // Three-pane tool layouts keep both tool columns while the central content expands.
        {
            QSplitter split;
            split.resize(1400, 400);
            for (int i = 0; i < 3; ++i)
                split.addWidget(new QWidget);
            QSettings().setValue(
                "layout/v1/global/splitter/tools",
                QVariantMap{{"orientation", int(Qt::Horizontal)}, {"sizes", QVariantList{180, 700, 360}}});
            layoutstate::splitter(
                &split, "tools", [](const QSplitter &) { return QList<int>{180, 700, 360}; }, {}, 1);
            split.show();
            QTest::qWait(70);
            check(split.sizes()[0] == 180 && split.sizes()[2] == 360, "both tool columns retain pixels");
            split.resize(800, 400);
            QTest::qWait(70);
            check(split.sizes()[0] == 180 && split.sizes()[2] == 360, "middle content absorbs window resize");
            split.resize(400, 400);
            QTest::qWait(70);
            split.resize(1400, 400);
            QTest::qWait(70);
            check(split.sizes()[0] == 180 && split.sizes()[2] == 360,
                  "temporary small geometry cannot overwrite desired tool widths");
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
