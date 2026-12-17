// SPDX-License-Identifier: GPL-3.0-only
#include "processsupervisor.h"
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc > 2 && QString(argv[1]) == "--child") {
#ifdef Q_OS_UNIX
        signal(SIGTERM, SIG_IGN);
#endif
        QFile heartbeat(QString::fromLocal8Bit(argv[2]));
        if (!heartbeat.open(QIODevice::WriteOnly))
            return 9;
        for (;;) {
            heartbeat.write("x");
            heartbeat.flush();
            QThread::msleep(30);
        }
    }
    if (argc > 2 && QString(argv[1]) == "--parent") {
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--child", QString::fromLocal8Bit(argv[2])});
        if (!child.waitForStarted(3000))
            return 8;
        for (;;)
            QThread::msleep(50);
    }
    if (argc > 2 && QString(argv[1]) == "--exit-active") {
        auto owner = new QObject(&app);
        auto process = processes::create(owner);
        auto path = QString::fromLocal8Bit(argv[2]);
        process->start(QCoreApplication::applicationFilePath(), {"--parent", path});
        if (!process->waitForStarted(3000))
            return 10;
        QElapsedTimer timer;
        timer.start();
        while (QFileInfo(path).size() < 2 && timer.elapsed() < 3000) {
            app.processEvents();
            QThread::msleep(10);
        }
        return QFileInfo(path).size() >= 2 ? 0 : 11;
    }
    QTemporaryDir exitFixture;
    QProcess closing;
    auto heartbeat = exitFixture.filePath("exit-heartbeat");
    closing.start(QCoreApplication::applicationFilePath(), {"--exit-active", heartbeat});
    if (!closing.waitForFinished(6000) || closing.exitStatus() != QProcess::NormalExit ||
        closing.exitCode() != 0) {
        qCritical() << closing.readAllStandardError();
        return 12;
    }
    auto afterExit = QFileInfo(heartbeat).size();
    QThread::msleep(150);
    if (QFileInfo(heartbeat).size() != afterExit)
        return 13;
    QTemporaryDir temp;
    auto path = temp.filePath("heartbeat");
    auto owner = new QObject;
    auto process = processes::create(owner);
    process->start(QCoreApplication::applicationFilePath(), {"--parent", path});
    bool stopped = false;
    QTimer ready;
    ready.setInterval(25);
    QObject::connect(&ready, &QTimer::timeout, &app, [&] {
        if (QFileInfo(path).size() < 2)
            return;
        ready.stop();
        processes::stop(process, 150, true);
        delete owner;
        QTimer::singleShot(550, &app, [&] {
            auto size = QFileInfo(path).size();
            QTimer::singleShot(250, &app, [&, size] {
                stopped = QFileInfo(path).size() == size;
                processes::shutdown();
                app.exit(stopped ? 0 : 1);
            });
        });
    });
    ready.start();
    QTimer::singleShot(7000, &app, [&] {
        processes::shutdown();
        app.exit(2);
    });
    return app.exec();
}
