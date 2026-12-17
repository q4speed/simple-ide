// SPDX-License-Identifier: GPL-3.0-only
#include "console/console.h"
#include <stdexcept>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root;
    Console console;
#ifdef Q_OS_WIN
    console.launch(root.path(), "fixture", "cmd", {"/c", "echo ready"});
#else
    console.launch(root.path(), "fixture", "/bin/sh", {"-c", "pwd; printf 'sample-run-result\\n'"});
#endif
    auto timer = new QTimer(&app);
    QObject::connect(timer, &QTimer::timeout, &app, [&] {
        for (auto log : console.findChildren<QPlainTextEdit *>()) {
            auto output = log->toPlainText();
            if (output.contains("[进程结束 · 0]")) {
#ifdef Q_OS_WIN
                app.exit(output.contains("ready") ? 0 : 1);
#else
                app.exit(output.contains(root.path())&&output.contains("\nsample-run-result\n")?0:1);
#endif
            }
        }
    });
    timer->start(30);
    QTimer::singleShot(5000, &app, [&] { app.exit(2); });
    return app.exec();
}
