// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
bool await(std::function<bool()> done) {
    QElapsedTimer time;
    time.start();
    while (!done() && time.elapsed() < 15000)
        QTest::qWait(5);
    return done();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    try {
        ChangedFilesView view(2);
        view.resize(700, 400);
        view.show();
        const QList<filetree::Entry> entries{
            {"z.txt", 'A', "Added"}, {"dir/b.cpp", 'M', "Modified"}, {"dir/a.cpp", 'D', "Deleted"}};
        view.setEntries("project", entries, true, {"dir/a.cpp"});
        check(await([&] { return !view.loading(); }), "small tree loads");
        QAbstractItemModelTester tester(view.model(), QAbstractItemModelTester::FailureReportingMode::Fatal);
        auto root = view.findPath(""), dir = view.findPath("dir"), file = view.findPath("dir/b.cpp");
        check(view.model()->index(0, 0, root) == dir, "folders sort before files");
        check(root.data(Qt::CheckStateRole) == Qt::PartiallyChecked, "partial selection aggregates");
        view.checkPath("dir", true);
        check(view.checkedPaths().size() == 2, "subtree selects files");
        view.checkPath("", false);
        check(view.checkedPaths().isEmpty(), "root clears all selections");
        view.checkPath("dir/b.cpp", true);
        view.expand(dir);
        view.setCurrentIndex(file);
        view.setEntries("project", entries, true, view.checkedPaths());
        check(await([&] { return !view.loading(); }), "reload completes");
        check(view.currentPath() == "dir/b.cpp" && view.isExpanded(view.findPath("dir")),
              "reload retains selected path and expanded folder");
        view.clear();
        view.setEntries("project", entries, true, {"dir/b.cpp"});
        check(await([&] { return !view.loading(); }) && view.currentPath() == "dir/b.cpp",
              "clear during Git refresh retains preferred path");
        auto canceled = std::make_shared<std::atomic_bool>(true);
        check(!filetree::build({"canceled", entries, {}}, canceled), "canceled build discarded");
        auto safe =
            filetree::build({"safe", {{"../outside", 'M', {}}, {"/absolute", 'M', {}}, {"ok", 'M', {}}}, {}});
        check(safe->nodes.size() == 2, "unsafe paths rejected");
        ChangedFilesView large;
        large.resize(1000, 500);
        large.show();
        QList<filetree::Entry> many;
        many.reserve(100000);
        for (int i = 0; i < 100000; ++i)
            many.append({QString("folder-%1/file-%2.cpp").arg(i / 1000).arg(i, 6, 10, QChar('0')), 'M', {}});
        QElapsedTimer elapsed;
        elapsed.start();
        qint64 previous = 0, maximum = 0;
        QTimer heartbeat;
        heartbeat.setInterval(5);
        heartbeat.setTimerType(Qt::PreciseTimer);
        QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] {
            auto now = elapsed.elapsed();
            maximum = qMax(maximum, now - previous);
            previous = now;
        });
        heartbeat.start();
        large.setEntries("large", many);
        check(await([&] { return !large.loading(); }), "100k background tree loads");
        QTest::qWait(50);
        heartbeat.stop();
        check(large.findPath("folder-99/file-099999.cpp").isValid(), "all 100k paths indexed");
        qInfo() << "FILE_TREE_BENCH files=100000 elapsed_ms=" << elapsed.elapsed()
                << " max_5ms_heartbeat_ms=" << maximum;
        check(maximum < 250, "large model must not block event loop for 250ms");
        large.expand(large.findPath("folder-99"));
        large.setCurrentIndex(large.findPath("folder-99/file-099500.cpp"));
        large.scrollTo(large.currentIndex());
        QTest::qWait(20);
        int scroll = large.verticalScrollBar()->value();
        check(scroll > 0, "large tree scroll fixture");
        large.setEntries("large", many);
        check(await([&] { return !large.loading(); }), "large reload finishes");
        QTest::qWait(20);
        check(large.verticalScrollBar()->value() == scroll, "reload preserves scroll position");
        large.setEntries("obsolete", many);
        large.setEntries("latest", {{"latest.txt", 'A', {}}});
        check(await([&] { return !large.loading(); }), "replacement loads");
        check(large.findPath("latest.txt").isValid() &&
                  !large.findPath("folder-99/file-099999.cpp").isValid(),
              "stale build cannot replace latest result");
        large.setEntries("closing", many);
        large.clear();
        QTest::qWait(30);
        check(!large.loading() && large.model()->rowCount() == 0, "clear invalidates pending model");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
