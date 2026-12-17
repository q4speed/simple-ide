// SPDX-License-Identifier: GPL-3.0-only
#include "latesttask.h"
#include "asyncresult.h"
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
bool await(std::function<bool()> done) {
    QElapsedTimer time;
    time.start();
    while (!done() && time.elapsed() < 3000) {
        QCoreApplication::processEvents();
        QThread::msleep(2);
    }
    return done();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QThreadPool pool;
    pool.setMaxThreadCount(2);
    try {
        bool stale = false, delivered = false;
        auto readOwner = new QObject;
        tasks::read(readOwner, [] { return 1; }, [&](int) { stale = true; });
        delete readOwner;
        tasks::read(
            &app, [] { return 42; },
            [&](int value) { delivered = value == 42 && QThread::currentThread() == app.thread(); });
        QThreadPool::globalInstance()->waitForDone();
        check(await([&] { return delivered; }) && !stale, "deliver only to live owner on its thread");
        std::atomic_int active{0}, peak{0}, executed{0};
        QList<int> values;
        LatestTask<int, int> task(&app, &pool, [&](int n, auto cancel) {
            auto current = ++active;
            peak = qMax(peak.load(), current);
            ++executed;
            for (int i = 0; i < 30 && !cancel->load(); ++i)
                QThread::msleep(5);
            --active;
            return n;
        });
        task.completed = [&](int n) { values << n; };
        for (int i = 1; i <= 20; ++i)
            task.submit(i);
        check(await([&] { return !values.isEmpty(); }) && peak == 1 && executed <= 2 &&
                  values == QList<int>{20},
              "single flight and latest pending");
        QPointer<QObject> owner = new QObject;
        auto closing = new LatestTask<int, int>(owner, &pool, [](int n, auto) { return n; });
        closing->completed = [owner](int) { delete owner.data(); };
        closing->submit(1);
        check(await([&] { return !owner; }), "completion can destroy owner synchronously");
        QList<int> reentrant;
        LatestTask<int, int> again(&app, &pool, [](int n, auto) { return n; });
        again.completed = [&](int n) {
            reentrant << n;
            if (n == 1)
                again.submit(2);
        };
        again.submit(1);
        check(await([&] { return reentrant.size() == 2; }) && reentrant == QList<int>{1, 2},
              "completion resubmission is safe");
        QList<int> canceled;
        LatestTask<int, int> cancel(&app, &pool, [](int n, auto) { return n; });
        cancel.completed = [&](int n) {
            canceled << n;
            cancel.submit(2);
            cancel.invalidate();
        };
        cancel.submit(1);
        check(await([&] { return !canceled.isEmpty(); }), "cancel callback arrived");
        pool.waitForDone();
        QCoreApplication::processEvents();
        check(canceled == QList<int>{1}, "callback cancels replacement");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
