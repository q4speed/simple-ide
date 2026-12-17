// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#endif
qint64 peakMemory() {
#ifdef Q_OS_UNIX
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef Q_OS_MACOS
    return usage.ru_maxrss;
#else
    return usage.ru_maxrss * 1024;
#endif
#else
    return -1;
#endif
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("SimpleIDE.Benchmark");
    QTemporaryDir settings, root;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    workbench::applyStyle(app);
    appearance::applyUiFont();
    int count = argc > 1 ? QString(argv[1]).toInt() : 1000;
    for (int i = 0; i < count; ++i) {
        QFile file(root.filePath(QString("file-%1.cpp").arg(i, 5, 10, QChar('0'))));
        if (!file.open(QIODevice::WriteOnly) || file.write("int x = 1;\n") < 0)
            return 2;
    }
    if (argc > 2 && QString(argv[2]) == "index") {
        QTemporaryDir storage;
        Workspace workspace(root.path(), storage.path());
        for (int i = 0; i < 6; ++i) {
            workspace.scan();
            QTextStream(stdout) << "scan " << i << " peak=" << peakMemory() << Qt::endl;
        }
        return 0;
    }
    QElapsedTimer elapsed;
    elapsed.start();
    ProjectWindow window(root.path());
    window.show();
    QVector<qint64> deltas;
    QTimer heartbeat;
    heartbeat.setInterval(20);
    qint64 last = elapsed.elapsed();
    QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] {
        auto now = elapsed.elapsed();
        deltas << now - last;
        last = now;
    });
    heartbeat.start();
    QTimer change;
    int edits = 0;
    change.setInterval(800);
    QObject::connect(&change, &QTimer::timeout, &app, [&] {
        if (++edits <= 5) {
            QFile file(root.filePath("new-" + QString::number(edits) + ".cpp"));
            if (file.open(QIODevice::WriteOnly))
                file.write("int changed = 1;\n");
        }
    });
    change.start();
    QTimer::singleShot(8000, &window, [&] {
        std::sort(deltas.begin(), deltas.end());
        int nodes = 0;
        for (QTreeWidgetItemIterator it(window.tree); *it; ++it)
            ++nodes;
        QTextStream(stdout)
            << QJsonDocument(
                   QJsonObject{
                       {"files", count},
                       {"visible_model_nodes", nodes},
                       {"heartbeat_samples", deltas.size()},
                       {"max_heartbeat_ms", deltas.isEmpty() ? 0 : deltas.last()},
                       {"p95_heartbeat_ms",
                        deltas.isEmpty() ? 0 : deltas[qMin(deltas.size() - 1, int(deltas.size() * .95))]},
                       {"peak_rss_bytes", peakMemory()}})
                   .toJson(QJsonDocument::Compact)
            << Qt::endl;
        window.stopProject();
        app.exit(0);
    });
    return app.exec();
}
