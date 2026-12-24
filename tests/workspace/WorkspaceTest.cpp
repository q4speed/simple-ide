#include "workspace.h"
#include "comparison.h"
#include <sqlite3.h>
#include <stdexcept>

namespace {
void check(bool condition, const char *why) {
    if (!condition)
        throw std::runtime_error(why);
}
void writeFile(QString path, QByteArray content) {
    QSaveFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(content) == content.size() && f.commit(), "write fixture");
}
void git(QString root, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(root);
    p.start("git", args);
    check(p.waitForFinished() && p.exitCode() == 0, "git fixture");
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName("SimpleIDE.WorkspaceTest");
    QTemporaryDir dir;
    check(dir.isValid(), "temporary workspace");
    QTemporaryDir plain,plainStorage;
    writeFile(plain.filePath("existing.txt"),"before");
    Workspace plainWorkspace(plain.path(),plainStorage.path());
    check(plainWorkspace.scan().changes.isEmpty(),"plain initial state");
    writeFile(plain.filePath("existing.txt"),"after edit");
    check(plainWorkspace.scan().changes.value("existing.txt")=='M',"plain saved edit");
    writeFile(plain.filePath("new.txt"),"new");
    check(plainWorkspace.scan().changes.value("new.txt")=='A',"plain new file");
    QFile::remove(plain.filePath("existing.txt"));
    auto removed = plainWorkspace.scan();
    check(removed.changes.value("existing.txt") == 'D' && !removed.paths.contains("existing.txt"),
          "plain deletion stays out of the file tree");
    writeFile(plain.filePath("existing.txt"),"before");
    check(!plainWorkspace.scan().changes.contains("existing.txt"),"plain restored");
    QTemporaryDir ignoredRoot,ignoredStorage;
    git(ignoredRoot.path(),{"init","-q"});
    QDir(ignoredRoot.path()).mkdir("cache");
    writeFile(ignoredRoot.filePath(".gitignore"),"cache/\n*.log\n");
    writeFile(ignoredRoot.filePath("cache/deep.txt"),"ignored");
    check(QDir(ignoredRoot.path()).mkpath("cache/private/empty"), "ignored folder fixture");
    writeFile(ignoredRoot.filePath("debug.log"),"ignored");
    Workspace ignoredWorkspace(ignoredRoot.path(),ignoredStorage.path());
    auto ignored=ignoredWorkspace.scan();
    check(ignored.ignored.contains("cache")&&ignored.directories.contains("cache"),"ignored directory listed");
    check(!ignored.directories.contains("cache/private"), "ignored children stay lazy");
    check(ignored.isIgnored("cache/deep.txt")&&ignored.isIgnored("debug.log"),"ignored rules propagated");
    check(!ignored.paths.contains("cache/deep.txt")&&!ignored.changes.contains("debug.log"),"ignored directory stays shallow");
    writeFile(ignoredRoot.filePath("debug.log"),"updated");
    ignoredWorkspace.scan();
    check(ignoredWorkspace.history("debug.log").isEmpty(),"ignored content excluded from history");
    QTemporaryDir moved, movedStorage;
    git(moved.path(), {"init", "-q"});
    check(QDir(moved.path()).mkpath("apps/desktop"), "create old source folder");
    writeFile(moved.filePath("apps/desktop/main.cpp"), "main");
    git(moved.path(), {"add", "apps"});
    git(moved.path(), {"-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "-qm", "base"});
    check(QDir(moved.path()).rename("apps", "src"), "move source folder");
    Workspace reorganized(moved.path(), movedStorage.path());
    for (bool staged : {false, true}) {
        if (staged)
            git(moved.path(), {"add", "-A"});
        auto tree = reorganized.scan();
        check(tree.children.value(QString{}) == QStringList{"src"} && !tree.directories.contains("apps") &&
                  tree.paths == QStringList{"src/desktop/main.cpp"} &&
                  tree.changes.value("apps/desktop/main.cpp") == 'D',
              "only current directories appear before and after staging a move");
    }
    check(QDir(moved.path()).rename("src/desktop/main.cpp", "main.cpp"), "move last file out");
    for (bool staged : {false, true}) {
        if (staged)
            git(moved.path(), {"add", "-A"});
        Workspace reopened(moved.path(), movedStorage.path());
        const auto tree = reopened.scan();
        check(tree.children.value("").contains("src") && tree.children.value("src").contains("src/desktop") &&
                  tree.directories.contains("src/desktop") && tree.children.value("src/desktop").isEmpty() &&
                  !tree.paths.contains("src/desktop") && !tree.changes.contains("src/desktop"),
              "empty directories survive moving the last file before and after staging");
    }
    check(QDir(moved.path()).rmdir("src/desktop") && QDir(moved.path()).rmdir("src"), "remove empty folders");
    check(!reorganized.scan().children.value("").contains("src"), "deleted directories stay removed");
    const QString path = dir.filePath("example.py");
    writeFile(path, "original\n");
    git(dir.path(), {"init", "-q"});
    git(dir.path(), {"add", "example.py"});
    git(dir.path(),
        {"-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "-qm", "base"});
    QTemporaryDir storage;
    Workspace ws(dir.path(), storage.path());
    auto initial = ws.scan();
    check(!initial.head.isEmpty() && initial.changes.isEmpty(), "clean Git baseline");
    check(initial.gitRepository&&!initial.branch.isEmpty()&&initial.gitHead==initial.head,"branch metadata independent of comparison");
    auto branch=initial.branch;
    git(dir.path(),{"checkout","--detach","-q"});auto detached=ws.scan();
    check(detached.branch.isEmpty()&&detached.gitHead==initial.gitHead,"detached HEAD metadata");
    git(dir.path(),{"checkout","-q",branch});
    check(ws.history({}).isEmpty(), "initial scan is not a change");
    writeFile(path, "changed once\n");
    auto changed = ws.scan();
    check(changed.changes.value("example.py") == 'M', "working tree changed");
    ws.captureRequested = true;
    auto captured=ws.scan();check(captured.changes.isEmpty(), "captured snapshot");
    check(captured.head.startsWith("snapshot:")&&captured.gitHead==initial.gitHead&&captured.branch==branch,"snapshot does not replace Git identity");
    writeFile(path, "another edit\nline two\n");
    auto snapshot = ws.scan();
    bool ok = false;
    check(ws.original(snapshot.head, "example.py", ok) == "changed once\n" && ok, "snapshot original");
    ws.useSnapshot = false;
    check(QFile::remove(path), "delete fixture file");
    auto deleted = ws.scan();
    check(deleted.changes.value("example.py") == 'D' && !deleted.paths.contains("example.py"),
          "Git deletion remains reviewable but hidden from the tree");
    ws.useSnapshot = true;
    auto missing = ws.scan();
    check(missing.changes.value("example.py") == 'D' && !missing.paths.contains("example.py"),
          "snapshot comparison does not resurrect deleted files");
    ws.useSnapshot = false;
    auto log = ws.history("example.py");
    check(log.size() == 3, "three separate events");
    auto v = ws.record(log[1].id);
    check(v.available && v.before == "changed once\n" && v.after == "another edit\nline two\n",
          "frozen history pair");
    check(ws.original(initial.head, "example.py", ok) == "original\n" && ok, "Git original");
    auto hunks = compareText("removed\nkeep\nlast\n", "keep\n");
    check(hunks.size() == 2 && hunks[0].line == 0 && hunks[1].line == 1, "boundary deletions");
    const auto dbName = storage.path() + "/" +
                        QCryptographicHash::hash(ws.root.toUtf8(), QCryptographicHash::Sha256).toHex() +
                        ".db";
    sqlite3 *db = nullptr;
    check(sqlite3_open(dbName.toUtf8(), &db) == SQLITE_OK, "open second connection");
    check(sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK, "hold writer lock");
    writeFile(dir.filePath("new.txt"), "new");
    auto locked = ws.scan();
    check(locked.changes.value("new.txt") == 'A' && !locked.error.isEmpty(),
          "Git still updates with history locked");
    sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    sqlite3_exec(db, "UPDATE events SET t=0", nullptr, nullptr, nullptr);
    check(ws.history({}).isEmpty() && !ws.record(log[0].id).available, "72 hour cutoff");
    sqlite3_close(db);
    QFile::remove(dbName);
}
