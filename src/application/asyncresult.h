// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtConcurrent>

namespace tasks {
// Independent reads. The owner controls delivery, not cancellation or ordering.
template <class Work, class Done> void read(QObject *owner, Work work, Done done) {
    using Result = decltype(work());
    auto watcher = new QFutureWatcher<Result>(owner);
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner,
                     [watcher, done = std::move(done)]() mutable {
                         auto deliver = std::move(done);
                         watcher->deleteLater();
                         deliver(watcher->future().takeResult());
                     });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}
} // namespace tasks
