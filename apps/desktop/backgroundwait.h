// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
#include <QtConcurrent>
#include <QtWidgets>
#include <optional>
namespace background {
// A modal interaction boundary keeps commands serialized while worker I/O leaves painting responsive.
// The worker must capture values only. The stack stays alive until it completes, including cancellation.
template <class Work>
auto wait(QWidget *parent, const QString &title, Work work, bool showProgress = true,
          processes::Cancellation cancel = std::make_shared<std::atomic_bool>(false)) {
    using Result = decltype(work(processes::Cancellation{}));
    QProgressDialog progress(title, "取消", 0, 0, parent);
    progress.setObjectName("backgroundWork");
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(showProgress ? 150 : std::numeric_limits<int>::max());
    progress.setAutoClose(false);
    if (showProgress)
        progress.setValue(0);
    QObject::connect(&progress, &QProgressDialog::canceled, &progress, [cancel] { cancel->store(true); });
    QFutureWatcher<Result> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([work, cancel] { return work(cancel); }));
    if (!watcher.isFinished())
        loop.exec();
    progress.hide();
    return watcher.result();
}
// Read results are disposable even when the underlying I/O cannot be interrupted.
template <class Work> auto read(QWidget *parent, const QString &title, Work work) {
    using Result = decltype(work());
    auto token = std::make_shared<std::atomic_bool>(false);
    auto result = wait(parent, title, [work](auto) { return work(); }, true, token);
    if (token->load())
        return std::optional<Result>{};
    return std::optional<Result>{std::move(result)};
}
} // namespace background
