// SPDX-License-Identifier: GPL-3.0-only
#include "processrunner.h"
#include <stdexcept>
#include <thread>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc > 1) {
        auto mode = QString(argv[1]);
        if (mode == "flood") {
            QFile out;
            if (!out.open(stdout, QIODevice::WriteOnly)) return 1;
            for (int i = 0; i < 2048; ++i) {
                out.write(QByteArray(4096, 'x'));
                out.flush();
            }
            return 0;
        }
        if (mode == "wait") {
            QThread::sleep(5);
            return 0;
        }
        if (mode == "echo") {
            QFile in, out;
            if (!in.open(stdin, QIODevice::ReadOnly)) return 1;
            if (!out.open(stdout, QIODevice::WriteOnly)) return 1;
            out.write(in.readAll());
            return 0;
        }
    }
    try {
        processes::Request request;
        request.program = app.applicationFilePath();
        request.arguments = {"echo"};
        request.input = "中文\n";
        auto echo = processes::run(request);
        check(!echo.code && echo.out == request.input, "stdin roundtrip");
        request.arguments = {"flood"};
        request.input.clear();
        request.stdoutLimit = 16384;
        auto flood = processes::run(request);
        check(flood.failure == processes::Failure::OutputLimit && flood.out.size() <= 16384,
              "output cap is enforced while running");
        request.arguments = {"wait"};
        request.timeoutMs = 100;
        QElapsedTimer timer;
        timer.start();
        auto timeout = processes::run(request);
        check(timeout.failure == processes::Failure::Timeout && timer.elapsed() < 2000, "timeout is bounded");
        request.timeoutMs = 5000;
        auto token = std::make_shared<std::atomic_bool>(false);
        std::thread cancel([token] {
            QThread::msleep(80);
            token->store(true);
        });
        auto canceled = processes::run(request, token);
        cancel.join();
        check(canceled.failure == processes::Failure::Canceled, "running process cancellation");
        request.program = "/does/not/exist";
        check(processes::run(request).failure == processes::Failure::StartFailed, "failed start typed");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
