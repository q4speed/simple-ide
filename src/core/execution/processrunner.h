// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <atomic>
#include <memory>
namespace processes {
using Cancellation = std::shared_ptr<std::atomic_bool>;
enum class Failure { None, Canceled, Timeout, OutputLimit, StartFailed, Crashed };
struct Result {
    int code = 0;
    QByteArray out, err;
    Failure failure = Failure::None;
    QString text() const { return QString::fromUtf8(out).trimmed(); }
};
struct Request {
    QString program;
    QStringList arguments;
    QString directory;
    QProcessEnvironment environment;
    QByteArray input;
    int timeoutMs = 8000;
    qsizetype stdoutLimit = 32 * 1024 * 1024, stderrLimit = 1024 * 1024;
};
Result run(const Request &, Cancellation cancel = {});
} // namespace processes
