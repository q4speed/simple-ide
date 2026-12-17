// SPDX-License-Identifier: GPL-3.0-only
#include "processrunner.h"
#include "processgroup.h"
namespace processes {
Result run(const Request &request, Cancellation cancel) {
    Result result;
    auto stopped = [&] { return cancel && cancel->load(); };
    if (stopped())
        return {-2, {}, "操作已取消", Failure::Canceled};
    QProcess process;
    Group group;
    group.configure(process);
    QString setupError;
    QObject::connect(&process, &QProcess::started, &process, [&] { setupError = group.started(process); });
    process.setWorkingDirectory(request.directory);
    process.setProcessEnvironment(request.environment.isEmpty() ? QProcessEnvironment::systemEnvironment()
                                                                : request.environment);
    process.start(request.program, request.arguments);
    if (!process.waitForStarted(2000))
        return {-1, {}, process.errorString().toUtf8(), Failure::StartFailed};
    if (!setupError.isEmpty()) {
        group.force(process);
        process.waitForFinished(200);
        return {-1, {}, setupError.toUtf8(), Failure::StartFailed};
    }
    if (!request.input.isEmpty())
        process.write(request.input);
    process.closeWriteChannel();
    QElapsedTimer elapsed;
    elapsed.start();
    auto drain = [&] {
        auto out = process.readAllStandardOutput(), err = process.readAllStandardError();
        auto append = [&](QByteArray &target, const QByteArray &bytes, qsizetype limit) {
            if (target.size() + bytes.size() > limit) {
                target += bytes.left(qMax<qsizetype>(0, limit - target.size()));
                result.failure = Failure::OutputLimit;
            } else
                target += bytes;
        };
        append(result.out, out, request.stdoutLimit);
        append(result.err, err, request.stderrLimit);
    };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, [&] {
        drain();
        if (result.failure == Failure::OutputLimit)
            group.force(process);
    });
    QObject::connect(&process, &QProcess::readyReadStandardError, &process, [&] {
        drain();
        if (result.failure == Failure::OutputLimit)
            group.force(process);
    });
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(25);
        drain();
        if (result.failure == Failure::OutputLimit)
            break;
        if (stopped()) {
            result.failure = Failure::Canceled;
            break;
        }
        if (request.timeoutMs > 0 && elapsed.elapsed() >= request.timeoutMs) {
            result.failure = Failure::Timeout;
            break;
        }
    }
    drain();
    if (result.failure != Failure::None) {
        group.force(process);
        process.waitForFinished(200);
        result.code = -1;
        result.err += result.failure == Failure::Canceled  ? "\n操作已取消"
                      : result.failure == Failure::Timeout ? "\n操作超时"
                                                           : "\n进程输出超过上限";
        return result;
    }
    result.code = process.exitStatus() == QProcess::CrashExit ? -1 : process.exitCode();
    if (process.exitStatus() == QProcess::CrashExit) {
        result.failure = Failure::Crashed;
        if (result.err.isEmpty())
            result.err = process.errorString().toUtf8();
    }
    if (!group.alive())
        group.forget();
    return result;
}
} // namespace processes
