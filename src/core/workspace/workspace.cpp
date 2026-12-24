#include "workspace.h"
#include "treevisibility.h"
#include "gitprocess.h"
#include <optional>

namespace {
QByteArray runGit(const QString &root, QStringList args, int &code) {
    auto result = gitprocess::execute(root, args);
    code = result.code;
    return result.out;
}
QByteArray revision(qint64 stamp, qint64 size, const QByteArray &digest) {
    return digest.isEmpty() ? QByteArray::number(stamp) + ":" + QByteArray::number(size) : digest;
}
QStringList pathsFromGit(const QByteArray &data) {
    QStringList paths;
    for (auto p : data.split('\0'))
        if (!p.isEmpty())
            paths << QString::fromUtf8(p);
    return paths;
}
constexpr qint64 maxBytes = 1024 * 1024;
constexpr qint64 memoryBudget = 32 * 1024 * 1024;
} // namespace

Workspace::Workspace(QString directory, QString storageDirectory) : root(QDir(directory).absolutePath()) {
    auto data = storageDirectory.isEmpty()
                    ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                    : storageDirectory;
    QDir().mkpath(data);
    repository = std::make_shared<history::Repository>(
        data + "/" + QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex() + ".db");
}

Snapshot Workspace::scan(std::shared_ptr<std::atomic_bool> cancel) {
    Snapshot result;
    auto stopped = [&] { return cancel && cancel->load(); };
    auto runGit = [&](const QString &directory, QStringList args, int &status) {
        auto value = gitprocess::execute(directory, args, {}, {}, cancel);
        status = value.code;
        return value.out;
    };
    int code;
    runGit(root, {"rev-parse", "--show-prefix"}, code);
    bool repo = code == 0;
    QStringList paths;
    QSet<QString> hidden;
    if (repo) {
        result.gitRepository = true;
        result.branch =
            QString::fromUtf8(runGit(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}, code)).trimmed();
        result.head = QString::fromLatin1(runGit(root, {"rev-parse", "--verify", "HEAD"}, code)).trimmed();
        if (code)
            result.head.clear();
        result.gitHead = result.head;
        auto refs = runGit(root, {"for-each-ref", "--sort=refname", "--format=%(refname)%00%(objectname)%00%(upstream)"}, code);
        if (!code) result.gitRefs = QCryptographicHash::hash(refs, QCryptographicHash::Sha256);
        result.staged = QSet<QString>();
        for (const auto &path : pathsFromGit(runGit(
                 root, {"diff", "--cached", "--name-only", "--relative", "--no-renames", "-z", "--", "."},
                 code)))
            result.staged.insert(path);
        paths = pathsFromGit(
            runGit(root, {"ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", "."}, code));
        if (code) {
            result.error = "Git 文件列表读取失败";
            return result;
        }
        auto ignored = pathsFromGit(runGit(
            root, {"ls-files", "--others", "--ignored", "--exclude-standard", "--directory", "-z", "--", "."},
            code));
        if (!code)
            for (auto path : ignored) {
                bool directory = path.endsWith('/');
                if (directory)
                    path.chop(1);
                result.ignored.insert(path);
                if (directory)
                    result.directories.insert(path);
            }
        if (!result.head.isEmpty()) {
            auto fields = runGit(root,
                                 {"diff", "--no-ext-diff", "--relative", "--name-status", "--no-renames",
                                  "-z", result.head, "--", "."},
                                 code)
                              .split('\0');
            if (!code)
                for (int i = 0; i + 1 < fields.size() && !fields[i].isEmpty(); i += 2) {
                    auto path = QString::fromUtf8(fields[i + 1]);
                    result.changes[path] = fields[i][0];
                    if (fields[i][0] == 'A')
                        result.gitAdded.insert(path);
                    paths << path;
                }
        }
        for (const auto &path : pathsFromGit(
                 runGit(root, {"ls-files", "--others", "--exclude-standard", "-z", "--", "."}, code))) {
            result.changes[path] = 'A';
            result.gitAdded.insert(path);
            result.untracked.insert(path);
        }
    }

    // Git lists files, not empty directories. Walk directories separately while
    // leaving ignored subtrees to the project tree's on-demand loader.
    const QDir base(root);
    const auto filters = (repo ? QDir::Dirs : QDir::AllEntries) | QDir::Hidden |
                         QDir::NoDotAndDotDot | QDir::NoSymLinks;
    QList<QString> dirs{root};
    while (!dirs.isEmpty()) {
        if (stopped()) {
            result.canceled = true;
            return result;
        }
        const QDir dir(dirs.takeLast());
        for (const auto &entry : dir.entryInfoList(filters, QDir::NoSort)) {
            if (entry.isSymLink() || entry.isJunction())
                continue;
            const auto path = base.relativeFilePath(entry.absoluteFilePath());
            if (!entry.isDir()) {
                paths << path;
                continue;
            }
            const auto name = entry.fileName();
            if (name == ".git" || result.ignored.contains(path))
                continue;
            if (repo) {
                if (projecttree::hidden(entry) || QFileInfo::exists(entry.filePath() + "/.git"))
                    continue; // Keep nested repositories and submodules opaque.
            } else {
                static const QSet<QString> skip = {"node_modules", ".venv", "dist", "build", "__pycache__"};
                if (skip.contains(name) || name.endsWith(".app") || name.startsWith("build-"))
                    continue;
            }
            result.directories.insert(path);
            dirs << entry.absoluteFilePath();
        }
    }
    paths.removeDuplicates();
    paths.sort();
    result.paths.reserve(paths.size());
    QHash<QString, Entry> next;
    QList<history::Event> events;
    auto save = [&](const QString &path, const QString &kind, const Entry *before, const Entry *after) {
        if (initialized)
            events << history::Event{path,
                                     kind,
                                     {before != nullptr, before ? before->bytes : QByteArray{}},
                                     {after != nullptr, after ? after->bytes : QByteArray{}}};
    };
    qint64 cached = 0;
    for (auto &path : paths) {
        if (stopped()) {
            result.canceled = true;
            return result;
        }
        QFileInfo info(QDir(root).filePath(path));
        // Git and comparison baselines can report paths that no longer exist.
        // Keep those changes for review without recreating their folders in the tree.
        if (!info.exists() && !info.isSymLink())
            continue;
        result.paths << path;
        if (projecttree::hidden(info))
            hidden.insert(path);
        if (!info.isFile() || info.isSymLink())
            continue;
        auto it = previous.constFind(path);
        Entry e{info.size(), info.lastModified().toMSecsSinceEpoch(), {}, {}};
        if (it != previous.cend() && it->size == e.size && it->stamp == e.stamp)
            e = *it;
        else {
            if (e.size <= maxBytes) {
                QFile f(info.filePath());
                if (f.open(QIODevice::ReadOnly)) {
                    auto bytes = f.read(qMin(maxBytes, e.size) + 1);
                    if (f.error() != QFile::NoError || bytes.size() != e.size || f.size() != e.size) {
                        result.canceled = true;
                        return result;
                    }
                    bytes.squeeze();
                    e.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
                    if (!bytes.contains('\0') && cached + bytes.capacity() <= memoryBudget)
                        e.bytes = bytes.isEmpty() ? QByteArray("") : bytes;
                }
            }
            if (it == previous.cend())
                save(path, "新增", nullptr, &e);
            else if (it->digest != e.digest || e.digest.isEmpty())
                save(path, "修改", &*it, &e);
        }
        if (cached + e.bytes.capacity() > memoryBudget)
            e.bytes = QByteArray();
        result.revisions[path] = revision(e.stamp, e.size, e.digest);
        cached += e.bytes.capacity();
        next.insert(path, e);
    }
    for (auto it = previous.cbegin(); it != previous.cend(); ++it)
        if (!next.contains(it.key()))
            save(it.key(), "删除", &it.value(), nullptr);
    if (!repo) {
        if (!initialized)
            sessionBaseline = result.revisions;
        for (auto it = result.revisions.cbegin(); it != result.revisions.cend(); ++it) {
            if (!sessionBaseline.contains(it.key()))
                result.changes[it.key()] = 'A';
            else if (sessionBaseline.value(it.key()) != it.value())
                result.changes[it.key()] = 'M';
        }
        for (auto it = sessionBaseline.cbegin(); it != sessionBaseline.cend(); ++it)
            if (!result.revisions.contains(it.key()))
                result.changes[it.key()] = 'D';
    } else if (result.head.isEmpty()) {
        for (auto it = result.revisions.cbegin(); it != result.revisions.cend(); ++it)
            result.changes[it.key()] = 'A';
    }
    if (stopped()) {
        result.canceled = true;
        return result;
    }
    std::optional<history::BaselineFiles> capture;
    if (captureRequested.exchange(false)) {
        capture.emplace();
        for (auto it = next.cbegin(); it != next.cend(); ++it)
            capture->insert(it.key(), {revision(it->stamp, it->size, it->digest), it->bytes});
    }
    auto published = repository->publish(events, capture);
    if (!published.error.isEmpty())
        result.error = published.error;
    if (!published.capturedId.isEmpty())
        useSnapshot = true;
    if (useSnapshot.load()) {
        auto baseline = repository->baseline();
        if (baseline.id.isEmpty()) {
            useSnapshot = false;
            result.error = baseline.error.isEmpty() ? "请先记录当前磁盘快照" : baseline.error;
        } else {
            result.head = "snapshot:" + baseline.id;
            result.changes.clear();
            for (auto it = baseline.files.cbegin(); it != baseline.files.cend(); ++it) {
                auto current = next.constFind(it.key());
                if (current == next.cend())
                    result.changes[it.key()] = 'D';
                else if (revision(current->stamp, current->size, current->digest) != it->revision)
                    result.changes[it.key()] = 'M';
            }
            for (auto it = next.cbegin(); it != next.cend(); ++it)
                if (!baseline.files.contains(it.key()))
                    result.changes[it.key()] = 'A';
        }
    }
    result.paths.append(result.ignored.values());
    result.paths.removeDuplicates();
    result.paths.sort();
    // Build hierarchy and aggregate colours off the GUI thread. Views instantiate only expanded branches.
    QSet<QString> indexed;
    // Visibility only affects the project tree. Retain paths for Git, history and search.
    auto addChild = [&](const QString &parent, const QString &path, bool checkDisk) {
        if (hidden.contains(path) || (checkDisk && projecttree::hidden(QFileInfo(QDir(root).filePath(path)))))
            return;
        result.children[parent] << path;
        if (result.ignored.contains(path) && result.directories.contains(path) &&
            projecttree::hasVisibleChildren(QFileInfo(QDir(root).filePath(path))))
            result.expandableIgnored.insert(path);
    };
    for (const auto &path : result.paths) {
        auto parts = path.split('/');
        QString parent;
        auto kind = result.untracked.contains(path) ? '?' : result.changes.value(path, ' ');
        for (int i = 0; i < parts.size(); ++i) {
            auto key = parent.isEmpty() ? parts[i] : parent + "/" + parts[i];
            if (!indexed.contains(key)) {
                addChild(parent, key, i + 1 < parts.size() || result.ignored.contains(key));
                indexed.insert(key);
            }
            if (i + 1 < parts.size())
                result.directories.insert(key);
            if (!result.isIgnored(path)) {
                auto aggregate = result.directoryChanges.find(parent);
                if (aggregate == result.directoryChanges.end())
                    result.directoryChanges.insert(parent, kind);
                else if (aggregate.value() != kind)
                    aggregate.value() = 'M';
            }
            parent = key;
        }
    }
    // Empty directories belong in the tree, never in file history or change lists.
    for (const auto &path : result.directories)
        if (!indexed.contains(path))
            addChild(path.left(qMax(0, path.lastIndexOf('/'))), path, true);
    retainedBytes = cached;
    previous = std::move(next);
    initialized = true;
    return result;
}
QList<Record> Workspace::history(const QString &path, qint64 before) const {
    return repository->page(path, before);
}
HistoryVersion Workspace::record(qint64 id) const { return repository->version(id); }
QByteArray Workspace::original(const QString &head, const QString &path, bool &ok) const {
    if (head.startsWith("snapshot:"))
        return repository->original(head.mid(9), path, ok);
    int code;
    auto bytes = runGit(root, {"show", head + ":./" + path}, code);
    ok = code == 0;
    return bytes;
}
