// SPDX-License-Identifier: GPL-3.0-only
#include "run/debugsession.h"
#include "launchtypes.h"
#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc < 2)
        return 2;
    QTemporaryDir workspace;
    QString path = workspace.filePath("session.py");
    QFile source(path);
    if (!source.open(QIODevice::WriteOnly))
        return 2;
    source.write("value = 40\nprint(value + 2)\n");
    source.close();
    DebugSession debug;
    bool evaluated = false, ran = false;
    debug.setBreakpoints(path, {2});
    debug.location = [&](QString file, int line) {
        if (file != path) {
            debug.resume(false);
            return;
        }
        if (line == 2)
            debug.evaluate("value + 2");
        else
            debug.resume(false);
    };
    debug.output = [&](QString message) {
        fprintf(stderr, "%s\n", message.toUtf8().constData());
        if (message.trimmed() == "42") {
            if (!evaluated) {
                evaluated = true;
                debug.resume(false);
            } else
                ran = true;
        }
    };
    debug.ended = [&] { app.exit(evaluated && ran ? 0 : 1); };
    QTimer::singleShot(20000, &app, [&] {
        debug.stop();
        app.exit(3);
    });
    if(argc>2){launches::Config c;c.type="builtin.python";c.options={{"interpreter",QString::fromLocal8Bit(argv[1])},{"targetKind","script"},{"target",path}};auto plan=launches::Registry{}.resolve(workspace.path(),c,true);if(!plan.error.isEmpty()){qCritical()<<plan.error;return 5;}debug.startConfigured(plan.program,plan.arguments,plan.cwd,plan.adapterId,plan.debugArguments,plan.environment);}else
    debug.start(QString::fromLocal8Bit(argv[1]), {"-m", "debugpy.adapter"}, workspace.path(), path, "python");
    return app.exec();
}
