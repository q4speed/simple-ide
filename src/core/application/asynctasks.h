// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
#include <QtConcurrent>
class AsyncTasks final : public QObject {
    QList<processes::Cancellation> jobs;
    static QThreadPool &pool() {
        static QThreadPool value;
        static bool configured = false;
        if (!configured) {
            configured = true;
            value.setMaxThreadCount(2);
        }
        return value;
    }

  public:
    explicit AsyncTasks(QObject *owner) : QObject(owner) {}
    ~AsyncTasks() override { cancelAll(); }
    int activeCount() const { return jobs.size(); }
    void cancelAll() {
        for (auto token : jobs)
            token->store(true);
    }
    template <class Work, class Done> bool run(Work work, Done done) {
        if (jobs.size() >= 4)
            return false;
        using Result = decltype(work(processes::Cancellation{}));
        auto token = std::make_shared<std::atomic_bool>(false);
        jobs << token;
        auto watcher = new QFutureWatcher<Result>(this);
        QObject::connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token, done] {
            auto result = watcher->result();
            watcher->deleteLater();
            jobs.removeOne(token);
            if (!token->load())
                done(std::move(result));
        });
        watcher->setFuture(QtConcurrent::run(&pool(), [work, token] { return work(token); }));
        return true;
    }
};
