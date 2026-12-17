// SPDX-License-Identifier: GPL-3.0-only
#include "commitmodel.h"
#include "commitguard.h"
#include <algorithm>
namespace {
using gitprocess::execute;
QString head(const QString &root) {
    auto value = execute(root, {"rev-parse", "--verify", "HEAD"});
    return value.code ? QString{} : value.text();
}
QString pendingOperation(const QString &root) {
    auto dir = execute(root, {"rev-parse", "--absolute-git-dir"}).text();
    for (auto pair : {qMakePair("MERGE_HEAD", "merge"), qMakePair("CHERRY_PICK_HEAD", "cherry-pick"),
                      qMakePair("REVERT_HEAD", "revert")})
        if (QFileInfo::exists(QDir(dir).filePath(pair.first)))
            return pair.second;
    return {};
}
QString signature(const QString &root, const QStringList &paths, QString &error) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto &path : paths) {
        hash.addData(path.toUtf8());
        hash.addData(QByteArray(1, '\0'));
        QFileInfo info(QDir(root).filePath(path));
        if (info.isSymLink()) {
            hash.addData("link");
            hash.addData(info.symLinkTarget().toUtf8());
        } else if (!info.exists())
            hash.addData("missing");
        else if (info.isDir())
            hash.addData(execute(info.filePath(), {"rev-parse", "HEAD"}).out);
        else {
            hash.addData(QByteArray::number(int(info.permissions())));
            QFile file(info.filePath());
            if (!file.open(QIODevice::ReadOnly)) {
                error = "无法读取 " + path;
                return {};
            }
            while (!file.atEnd()) {
                auto bytes = file.read(65536);
                if (bytes.isEmpty() && file.error() != QFile::NoError) {
                    error = "无法读取 " + path;
                    return {};
                }
                hash.addData(bytes);
            }
        }
    }
    return QString::fromLatin1(hash.result().toHex());
}
struct Blob {
    QByteArray bytes;
    QString notice, error;
};
Blob readBlob(const QString &root, const QString &tree, const QString &path) {
    if (tree.isEmpty())
        return {};
    auto item = execute(root, {"--literal-pathspecs", "ls-tree", "-z", tree, "--", path});
    if (item.code)
        return {{}, {}, QString::fromUtf8(item.err)};
    if (item.out.isEmpty())
        return {};
    auto metadata = item.out.left(item.out.indexOf('\t')).split(' ');
    if (metadata.size() < 3)
        return {{}, {}, "无法读取文件版本"};
    if (metadata[0] == "160000")
        return {{}, "submodule · " + QString::fromLatin1(metadata[2]), {}};
    auto oid = QString::fromLatin1(metadata[2]);
    auto size = execute(root, {"cat-file", "-s", oid});
    if (size.code)
        return {{}, {}, QString::fromUtf8(size.err)};
    if (size.text().toLongLong() > 2 * 1024 * 1024)
        return {{}, "文件超过 2 MiB，未加载文本 diff。", {}};
    auto content = execute(root, {"cat-file", "blob", oid});
    if (content.code)
        return {{}, {}, QString::fromUtf8(content.err)};
    if (content.out.contains('\0'))
        return {{}, "Binary file · " + size.text() + " bytes", {}};
    return {content.out, {}, {}};
}
} // namespace
namespace commitmodel {
State readState(const QString &root) {
    State state;
    auto repository = execute(root, {"rev-parse", "--show-toplevel"});
    if(repository.code){state.error=QString::fromUtf8(repository.err);return state;}
    state.repositoryRoot=repository.text();
    state.head = ::head(root);
    state.branch = execute(root, {"symbolic-ref", "--quiet", "--short", "HEAD"}).text();
    auto status = execute(root, {"status", "--porcelain=v1", "-z", "--no-renames", "--untracked-files=all"});
    if (status.code) {
        state.error = QString::fromUtf8(status.err);
        return state;
    }
    QHash<QString, File> files;
    for (const auto &entry : status.out.split('\0'))
        if (entry.size() > 3) {
            auto path = QDir::cleanPath(QString::fromUtf8(entry.mid(3)));
            auto &file = files[path];
            file.path = path;
            if (entry.startsWith("??")) {
                if (file.index == ' ')
                    file.index = '?';
                file.work = '?';
            } else {
                file.index = entry[0];
                if (file.work != '?')
                    file.work = entry[1];
            }
        }
    state.files = files.values();
    std::sort(state.files.begin(), state.files.end(),
              [](const File &a, const File &b) { return a.path < b.path; });
    auto author = execute(root, {"var", "GIT_AUTHOR_IDENT"}).text();
    auto match = QRegularExpression(R"(^(.+ <[^>]+>) \d+ [+-]\d+$)").match(author);
    if (match.hasMatch())
        state.author = match.captured(1);
    if (!state.head.isEmpty()) {
        state.lastMessage = execute(root, {"log", "-1", "--format=%B"}).text();
        state.lastAuthor = execute(root, {"log", "-1", "--format=%an <%ae>"}).text();
    }
    state.operation = pendingOperation(root);
    for (const auto &file : state.files) {
        if (file.conflicted())
            state.conflicts << file.path;
        else if (file.staged())
            state.stagedPaths << file.path;
    }
    if (state.pending()) {
        auto entries = execute(state.repositoryRoot, {"ls-files", "--stage", "-z"});
        if (entries.code) {
            state.error = "无法核对冲突和暂存内容。";
            return state;
        }
        QByteArray marker;
        if (!state.operation.isEmpty()) {
            const auto name = state.operation.toUpper().replace('-', '_') + "_HEAD";
            auto ref = execute(root, {"rev-parse", "--git-path", name});
            QFile file(QDir(root).filePath(ref.text()));
            if (ref.code || !file.open(QIODevice::ReadOnly)) {
                state.error = "无法核对进行中的 Git 操作。";
                return state;
            }
            marker = file.readAll();
        }
        const auto work = signature(state.repositoryRoot, state.conflicts, state.error);
        state.operationSnapshot = QCryptographicHash::hash(marker + entries.out + work.toLatin1(),
                                                          QCryptographicHash::Sha256);
    }
    return state;
}
QProcessEnvironment Plan::environment() const {
    QProcessEnvironment env;
    env.insert("GIT_INDEX_FILE", storage->filePath("index"));
    return env;
}
PlanPtr prepare(const QString &root, QStringList paths, Source source) {
    auto plan = std::make_shared<Plan>();
    plan->root = root;
    plan->source = source;
    paths.removeDuplicates();
    paths.sort();
    plan->paths = paths;
    for (const auto &path : paths) {
        auto clean = QDir::cleanPath(path);
        if (path.isEmpty() || QDir::isAbsolutePath(path) || clean == ".." || clean.startsWith("../")) {
            plan->error = "无效的 commit 路径";
            return plan;
        }
    }
    auto state = readState(root);
    if (!state.error.isEmpty()) {
        plan->error = state.error;
        return plan;
    }
    plan->head = state.head;
    plan->reference = execute(root, {"symbolic-ref", "-q", "HEAD"}).text();
    plan->operation = state.operation;
    if (!state.operation.isEmpty()) {
        QStringList required;
        for (const auto &file : state.files)
            if (file.staged())
                required << file.path;
        required.sort();
        if (source != Source::Index || paths != required) {
            plan->error = state.operation + " 进行中，请重新打开 commit 处理冲突或继续操作。";
            return plan;
        }
    }
    auto realIndex = execute(root, {"write-tree"});
    if (realIndex.code) {
        plan->error = "请先解决 index 中的冲突。\n" + QString::fromUtf8(realIndex.err);
        return plan;
    }
    plan->indexTree = realIndex.text();
    if (source == Source::WorkingTree) {
        plan->signature = ::signature(root, paths, plan->error);
        if (!plan->error.isEmpty())
            return plan;
    }
    plan->storage = std::make_shared<QTemporaryDir>();
    if (!plan->storage->isValid()) {
        plan->error = "无法创建 commit 快照";
        return plan;
    }
    QFile list(plan->storage->filePath("paths"));
    if (!list.open(QIODevice::WriteOnly)) {
        plan->error = "无法创建路径清单";
        return plan;
    }
    for (const auto &path : paths) {
        list.write(path.toUtf8());
        list.write("\0", 1);
    }
    list.close();
    auto env = plan->environment();
    auto base = execute(root,
                        plan->head.isEmpty() ? QStringList{"read-tree", "--empty"}
                                             : QStringList{"read-tree", plan->head},
                        env);
    if (base.code) {
        plan->error = QString::fromUtf8(base.err);
        return plan;
    }
    if (!paths.isEmpty()) {
        gitprocess::Result update;
        if (source == Source::WorkingTree)
            update = execute(root,
                             {"--literal-pathspecs", "add", "-A", "--pathspec-from-file=" + list.fileName(),
                              "--pathspec-file-nul"},
                             env);
        else {
            auto entries = execute(state.repositoryRoot, {"ls-files", "--stage", "-z"});
            if (entries.code) {
                plan->error = QString::fromUtf8(entries.err);
                return plan;
            }
            auto format = execute(root, {"rev-parse", "--show-object-format"}).text();
            QByteArray zero(format == "sha256" ? 64 : 40, '0');
            QByteArray input;
            QSet<QString> selected(paths.begin(), paths.end());
            for (const auto &path : paths)
                input += "0 " + zero + "\t" + path.toUtf8() + QByteArray(1, '\0');
            for (auto entry : entries.out.split('\0')) {
                auto tab = entry.indexOf('\t');
                if (tab >= 0 && selected.contains(QString::fromUtf8(entry.mid(tab + 1))))
                    input += entry + QByteArray(1, '\0');
            }
            update = execute(root, {"update-index", "-z", "--index-info"}, env, input);
        }
        if (update.code) {
            plan->error = QString::fromUtf8(update.err);
            return plan;
        }
    }
    auto tree = execute(root, {"write-tree"}, env);
    if (tree.code) {
        plan->error = QString::fromUtf8(tree.err);
        return plan;
    }
    plan->tree = tree.text();
    auto compare = execute(root, {"diff", "--cached", "--quiet"}, env);
    plan->hasChanges = compare.code == 1;
    if (compare.code > 1) {
        plan->error = QString::fromUtf8(compare.err);
        return plan;
    }
    if (source == Source::WorkingTree) {
        auto after = ::signature(root, paths, plan->error);
        if (after != plan->signature)
            plan->error = "文件仍在变化，请 Refresh 后重新核对。";
    }
    return plan;
}
Validated validate(PlanPtr plan) {
    Validated result{plan, {}};
    if (!plan || !plan->error.isEmpty()) {
        result.error = plan ? plan->error : "没有可用的 commit 快照";
        return result;
    }
    auto index = execute(plan->root, {"write-tree"});
    if (::head(plan->root) != plan->head || index.code || index.text() != plan->indexTree ||
        pendingOperation(plan->root) != plan->operation) {
        result.error = "HEAD 或 index 已变化，请 Refresh 后重新核对。";
        return result;
    }
    if (plan->source == Source::WorkingTree) {
        QString error;
        auto current = ::signature(plan->root, plan->paths, error);
        if (!error.isEmpty() || current != plan->signature)
            result.error = "文件已变化，请 Refresh 后重新核对 diff。";
    }
    return result;
}
Outcome commit(const Validated &checked, const QString &message, const Options &options, const Runner &run) {
    Outcome outcome;
    auto plan = checked.plan;
    if (!plan || !checked.error.isEmpty()) {
        outcome.error = checked.error;
        return outcome;
    }
    if (message.trimmed().isEmpty()) {
        outcome.error = "请填写 Commit Message。";
        return outcome;
    }
    auto index = execute(plan->root, {"write-tree"});
    if (::head(plan->root) != plan->head || index.code || index.text() != plan->indexTree ||
        pendingOperation(plan->root) != plan->operation) {
        outcome.error = "HEAD 或 index 已变化，请重新核对。";
        return outcome;
    }
    auto guard =
        commitguard::prepare(plan->root, plan->storage->path(), plan->head, plan->reference, plan->tree);
    if (!guard.error.isEmpty()) {
        outcome.error = guard.error;
        return outcome;
    }
    auto environment = plan->environment();
    for (const auto &key : guard.environment().keys())
        environment.insert(key, guard.environment().value(key));
    QStringList args{"-c", "core.hooksPath=" + guard.hooks, "commit", "-F", "-"};
    if (options.amend)
        args << "--amend";
    if (options.signoff)
        args << "--signoff";
    if (!options.author.trimmed().isEmpty())
        args << "--author=" + options.author.trimmed();
    auto result = run(args, environment, message.trimmed().toUtf8() + "\n");
    QFile committed(guard.resultFile);
    if (!committed.open(QIODevice::ReadOnly)) {
        outcome.error = result.code ? QString::fromUtf8(result.err)
                                    : QString("Git 未返回引用事务确认，请核对 git log 与 status。");
        return outcome;
    }
    outcome.committed = true;
    outcome.head = QString::fromLatin1(committed.readAll()).trimmed();
    if (result.code) {
        outcome.warning = "commit 的引用事务已完成，但后续步骤失败或被取消，请核对 git log / status。\n" +
                          QString::fromUtf8(result.err);
        return outcome;
    }
    if (::head(plan->root) != outcome.head ||
        execute(plan->root, {"symbolic-ref", "-q", "HEAD"}).text() != plan->reference) {
        outcome.warning = "commit 已完成；之后 HEAD 又发生变化，已保留当前 index，请核对 git status。";
        return outcome;
    }
    index = execute(plan->root, {"write-tree"});
    if (index.code || index.text() != plan->indexTree)
        outcome.warning = "commit 已完成；期间 index 被其他操作修改，已保留，请核对 git status。";
    else if (!plan->paths.isEmpty()) {
        auto reset = execute(plan->root, {"--literal-pathspecs", "reset", "--quiet", "HEAD",
                                          "--pathspec-from-file=" + plan->storage->filePath("paths"),
                                          "--pathspec-file-nul"});
        if (reset.code)
            outcome.warning =
                "commit 已完成，但 index 未能自动更新，请核对 git status。\n" + QString::fromUtf8(reset.err);
    }
    return outcome;
}
Preview preview(PlanPtr plan, const QString &path) {
    Preview value;
    if (!plan || !plan->error.isEmpty()) {
        value.error = plan ? plan->error : "没有可用快照";
        return value;
    }
    return previewTrees(plan->root, plan->head, plan->tree, path);
}
Preview previewTrees(const QString &root, const QString &beforeTree, const QString &afterTree,
                     const QString &path) {
    Preview value;
    auto before = readBlob(root, beforeTree, path), after = readBlob(root, afterTree, path);
    if (!before.error.isEmpty() || !after.error.isEmpty()) {
        value.error = before.error + after.error;
        return value;
    }
    if (!before.notice.isEmpty() || !after.notice.isEmpty()) {
        value.notice = before.notice + "\n" + after.notice;
        return value;
    }
    QStringDecoder oldDecode(QStringDecoder::Utf8), newDecode(QStringDecoder::Utf8);
    value.before = oldDecode(before.bytes);
    value.after = newDecode(after.bytes);
    if (oldDecode.hasError() || newDecode.hasError()) {
        value.notice = "非 UTF-8 文件未加载文本 diff。";
        return value;
    }
    value.before.replace("\r\n", "\n");
    value.after.replace("\r\n", "\n");
    value.text = true;
    return value;
}
} // namespace commitmodel
