// SPDX-License-Identifier: GPL-3.0-only
#include "run/debugsession.h"
#include "launchtypes.h"
#include <cstdio>
#ifdef Q_OS_UNIX
#include <cerrno>
#include <signal.h>
#endif
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc < 3)
        return 2;
    QTemporaryDir workspace(QDir::tempPath() + "/simple ide debug XXXXXX");
    auto put = [&](QString name, QByteArray bytes) {
        QFile f(workspace.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
    };
    const bool stop = argc > 3;
    if (!put(
            "package.json",
            R"({"scripts":{"predev":"node -e \"console.log('PRE_OK')\"","dev":"node parent.cjs","postdev":"node -e \"console.log('POST_OK')\""}})") ||
        !put("parent.cjs",
             "require('child_process').spawnSync(process.execPath, ['child.cjs'], {stdio:'inherit'});\n") ||
        !put("child.cjs",
             stop ? QByteArray("require('fs').writeFileSync('child.pid',String(process.pid));\nconsole.log('"
                               "READY_TO_STOP');\nsetInterval(()=>{},100);\n")
                  : QByteArray("let value = 40;\nvalue += 2;\nconsole.log('RESULT:' + value);\n")))
        return 2;
    launches::Config c;
    c.type = "builtin.npm";
    c.options = {{"packageJson", "package.json"},
                 {"script", "dev"},
                 {"manager", "npm"},
                 {"managerPath", QString::fromLocal8Bit(argv[2])},
                 {"node", QString::fromLocal8Bit(argv[1])}};
#ifdef Q_OS_UNIX
    // A GUI launch or an explicitly chosen Node version may not be on inherited PATH.
    c.environment = {{"PATH", "/usr/bin:/bin"}};
#endif
    auto plan = launches::Registry{}.resolve(workspace.path(), c, true);
    if (!plan.error.isEmpty()) {
        qCritical() << plan.error;
        return 4;
    }
    DebugSession debug;
    bool evaluated = false, stepped = false, result = false, pre = false, post = false, stopped = false;
    const auto path = workspace.filePath("child.cjs");
    if (!stop)
        debug.setBreakpoints(path, {2});
    debug.location = [&](QString file, int line) {
        if (QFileInfo(file).canonicalFilePath() != QFileInfo(path).canonicalFilePath()) {
            debug.resume(false);
            return;
        }
        if (line == 2 && !evaluated)
            debug.evaluate("value + 2");
        else if (line == 3 && evaluated) {
            stepped = true;
            debug.resume(false);
        } else
            debug.resume(false);
    };
    debug.output = [&](QString text) {
        fprintf(stderr, "%s\n", text.toUtf8().constData());
        pre |= text.contains("PRE_OK");
        post |= text.contains("POST_OK");
        result |= text.contains("RESULT:42");
        if (text.trimmed() == "42" && !evaluated) {
            evaluated = true;
            debug.resume(true);
        }
        if (stop && text.contains("READY_TO_STOP") && !stopped) {
            stopped = true;
            debug.stop();
        }
    };
    debug.ended = [&] {
        if (!stop) {
            app.exit(evaluated && stepped && result && pre && post ? 0 : 1);
            return;
        }
        QTimer::singleShot(200, &app, [&] {
            bool gone = true;
#ifdef Q_OS_UNIX
            QFile pidFile(workspace.filePath("child.pid"));
            if (!pidFile.open(QIODevice::ReadOnly)) {
                app.exit(6);
                return;
            }
            const auto pid = pidFile.readAll().toLongLong();
            gone = pid > 0 && ::kill(pid, 0) < 0 && errno == ESRCH;
#endif
            app.exit(stopped && gone ? 0 : 1);
        });
    };
    QTimer::singleShot(30000, &app, [&] {
        debug.stop();
        app.exit(3);
    });
    debug.startConfigured(plan.program, plan.arguments, plan.cwd, plan.adapterId, plan.debugArguments,
                          plan.environment, plan.debugTransport);
    return app.exec();
}
