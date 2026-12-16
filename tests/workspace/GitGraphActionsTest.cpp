// SPDX-License-Identifier: GPL-3.0-only
#include "graphmodel.h"
#include "historyactions.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(const QString &root, QStringList args) {
    auto r = gitprocess::execute(root, args);
    check(r.code == 0, qPrintable(QString::fromUtf8(r.err)));
    return r.out.trimmed();
}
void put(const QString &path, QByteArray text) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(text) == text.size(), "fixture");
}
QByteArray read(const QString &path) {
    QFile f(path);
    check(f.open(QIODevice::ReadOnly), "read fixture");
    return f.readAll();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir work, remote, config;
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    try {
        QList<gitlog::Commit> commits{{"merge", "left right", {}, {}, {}, "merge"},
                                      {"right", "base", {}, {}, {}, "right"},
                                      {"left", "base", {}, {}, {}, "left"},
                                      {"base", {}, {}, {}, {}, "base"}};
        auto graph = gitgraph::build(commits, {"merge", "left", "right", "base"});
        check(graph.rows.size() == 4 && graph.lanes == 2 && graph.rows["merge"].below.size() == 2,
              "graph represents merge and two branch lanes");
        check(graph.rows["base"].above.size() == 1, "branches converge at shared ancestor");
        auto filtered = gitgraph::build(commits, {"merge", "base"});
        check(filtered.rows.size() == 2 && filtered.rows["merge"].below.size() == 1,
              "filtered graph connects through hidden ancestors without inventing duplicate paths");
        auto canceled = std::make_shared<std::atomic_bool>(true);
        check(gitgraph::build(commits, {"merge"}, canceled).rows.isEmpty(), "graph work can be canceled");
        QList<gitlog::Commit> linear;
        QSet<QString> all;
        for (int i = 0; i < 2000; ++i) {
            const auto id = QString::number(i);
            linear.append({id, i == 1999 ? QString{} : QString::number(i + 1), {}, {}, {}, id});
            all.insert(id);
        }
        QElapsedTimer benchmark;
        benchmark.start();
        check(gitgraph::build(linear, all).rows.size() == 2000, "bounded large history graph");
        qInfo() << "GIT_GRAPH_2000_MS" << benchmark.elapsed();
        git(work.path(), {"init", "-b", "main"});
        git(work.path(), {"config", "user.name", "Fixture"});
        git(work.path(), {"config", "user.email", "fixture@example.invalid"});
        put(work.filePath("base.txt"), "base\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-qm", "base"});
        const auto base = QString::fromLatin1(git(work.path(), {"rev-parse", "HEAD"}));
        git(remote.path(), {"init", "--bare"});
        git(work.path(), {"remote", "add", "origin", remote.path()});
        git(work.path(), {"push", "-u", "origin", "main"});
        git(work.path(), {"switch", "-c", "feature"});
        put(work.filePath("feature.txt"), "feature\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-qm", "feature"});
        git(work.path(), {"switch", "main"});
        put(work.filePath("main.txt"), "main\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-qm", "main"});
        const auto main = QString::fromLatin1(git(work.path(), {"rev-parse", "HEAD"}));
        git(work.path(), {"merge", "--no-ff", "-m", "merge feature", "feature"});
        const auto merge = QString::fromLatin1(git(work.path(), {"rev-parse", "HEAD"}));
        auto log = gitlog::read({work.path()});
        check(log.error.isEmpty() && log.head == merge, "log current head");
        bool pushedBase = false, localMerge = false;
        QSet<QString> visible;
        for (const auto &c : log.commits) {
            visible.insert(c.oid);
            if (c.oid == base)
                pushedBase = c.publication == gitlog::Publication::RemoteKnown;
            if (c.oid == merge)
                localMerge = c.publication == gitlog::Publication::LocalOnly;
        }
        check(pushedBase && localMerge, "publication distinguishes known remote and local-only commits");
        check(gitgraph::build(log.commits, visible).lanes >= 2, "real Git DAG produces multiple lanes");
        auto runner = [&](const QStringList &args, const QProcessEnvironment &env, const QByteArray &input) {
            return gitprocess::execute(work.path(), args, env, input);
        };
        put(work.filePath("base.txt"), "staged\n");
        git(work.path(), {"add", "base.txt"});
        put(work.filePath("base.txt"), "unsaved disk edits\n");
        const auto index = git(work.path(), {"write-tree"});
        auto undo = historyactions::prepare(work.path(), merge, historyactions::Action::Undo);
        check(undo.error.isEmpty(), "undo accepts unpublished HEAD even with worktree and index changes");
        auto done = historyactions::execute(undo, 0, runner);
        check(done.error.isEmpty() && done.changed &&
                  git(work.path(), {"rev-parse", "HEAD"}) == main.toLatin1(),
              "undo moves branch to first parent");
        check(git(work.path(), {"write-tree"}) == index &&
                  read(work.filePath("base.txt")) == "unsaved disk edits\n" &&
                  read(work.filePath("feature.txt")) == "feature\n",
              "undo preserves exact index and file contents");
        check(!historyactions::prepare(work.path(), base, historyactions::Action::Undo).error.isEmpty(),
              "cannot undo a non-HEAD commit");
        auto stale = historyactions::prepare(work.path(), main, historyactions::Action::Undo);
        git(work.path(), {"switch", "-c", "other"});
        bool executed = false;
        auto rejected = historyactions::execute(stale, 0, [&](const auto &, const auto &, const auto &) {
            executed = true;
            return gitprocess::Result{};
        });
        check(!rejected.error.isEmpty() && !executed, "branch change invalidates reviewed undo");
        git(work.path(), {"switch", "main"});
        auto race = historyactions::prepare(work.path(), main, historyactions::Action::Undo);
        done = historyactions::execute(race, 0, [&](const auto &args, const auto &env, const auto &input) {
            git(work.path(), {"switch", "other"});
            return gitprocess::execute(work.path(), args, env, input);
        });
        check(!done.changed && !done.error.isEmpty() &&
                  git(work.path(), {"rev-parse", "main"}) == main.toLatin1(),
              "reference transaction rejects branch switch during undo");
        // Isolate the following revert scenarios in a clean fixture state, without discarding user data.
        git(work.path(), {"switch", "main"});
        git(work.path(), {"reset", "--hard", main});
        QFile::remove(work.filePath("feature.txt"));
        git(work.path(), {"push", "origin", "main"});
        check(!historyactions::prepare(work.path(), main, historyactions::Action::Undo).error.isEmpty(),
              "known published HEAD cannot be undone");
        auto revert = historyactions::prepare(work.path(), main, historyactions::Action::Revert);
        check(revert.error.isEmpty(), "published commit can be reverted");
        done = historyactions::execute(revert, 0, runner);
        check(done.changed && done.error.isEmpty() && !QFileInfo::exists(work.filePath("main.txt")),
              "revert creates inverse commit");
        check(git(work.path(), {"rev-list", "--count", main + "..HEAD"}) == "1",
              "revert preserves original history");
        // Reverting an older edit conflicts with a subsequent edit; abort retains the pre-revert state.
        put(work.filePath("base.txt"), "two\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-qm", "two"});
        const auto two = QString::fromLatin1(git(work.path(), {"rev-parse", "HEAD"}));
        put(work.filePath("base.txt"), "three\n");
        git(work.path(), {"add", "."});
        git(work.path(), {"commit", "-qm", "three"});
        auto three = git(work.path(), {"rev-parse", "HEAD"});
        revert = historyactions::prepare(work.path(), two, historyactions::Action::Revert);
        done = historyactions::execute(revert, 0, runner);
        check(!done.error.isEmpty() && gitlog::read({work.path()}).reverting,
              "conflicting revert exposes recoverable state");
        auto abort = historyactions::prepare(work.path(), {}, historyactions::Action::AbortRevert);
        done = historyactions::execute(abort, 0, runner);
        check(done.changed && done.error.isEmpty() && read(work.filePath("base.txt")) == "three\n" &&
                  git(work.path(), {"rev-parse", "HEAD"}) == three,
              "abort restores pre-revert state");
        revert = historyactions::prepare(work.path(), two, historyactions::Action::Revert);
        historyactions::execute(revert, 0, runner);
        put(work.filePath("base.txt"), "resolved\n");
        git(work.path(), {"add", "base.txt"});
        auto resume = historyactions::prepare(work.path(), {}, historyactions::Action::ContinueRevert);
        done = historyactions::execute(resume, 0, runner);
        check(done.changed && done.error.isEmpty() && !gitlog::read({work.path()}).reverting &&
                  read(work.filePath("base.txt")) == "resolved\n",
              "continue completes resolved revert");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
