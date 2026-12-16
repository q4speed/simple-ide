// SPDX-License-Identifier: GPL-3.0-only
#include "historyactions.h"
#include "commitguard.h"
namespace historyactions {
namespace {
bool valid(const QString &oid) {
    return QRegularExpression("^(?:[0-9a-f]{40}|[0-9a-f]{64})$").match(oid).hasMatch();
}
bool exists(const QString &root, const QString &name) {
    auto path = gitprocess::execute(root, {"rev-parse", "--git-path", name});
    return !path.code && QFileInfo::exists(QDir(root).filePath(path.text()));
}
QString failure(const gitprocess::Result &result) {
    return result.err.isEmpty() ? "Git 操作失败。" : QString::fromUtf8(result.err);
}
} // namespace
Plan prepare(const QString &root, const QString &oid, Action action, processes::Cancellation cancel) {
    Plan p;
    p.root = root;
    p.oid = oid;
    p.action = action;
    auto run = [&](QStringList args) { return gitprocess::execute(root, args, {}, {}, cancel); };
    auto head = run({"rev-parse", "--verify", "HEAD"});
    if (head.code) {
        p.error = failure(head);
        return p;
    }
    p.head = head.text();
    p.reference = run({"symbolic-ref", "-q", "HEAD"}).text();
    const bool reverting = exists(root, "REVERT_HEAD") || exists(root, "sequencer");
    if (action == Action::ContinueRevert || action == Action::AbortRevert) {
        if (!exists(root, "REVERT_HEAD"))
            p.error = "当前没有待继续或取消的 Revert。";
        return p;
    }
    if (reverting || exists(root, "MERGE_HEAD") || exists(root, "CHERRY_PICK_HEAD") ||
        exists(root, "rebase-merge") || exists(root, "rebase-apply")) {
        p.error = "请先完成或取消当前 merge、revert、cherry-pick 或 rebase。";
        return p;
    }
    if (!valid(oid)) {
        p.error = "无效 commit OID。";
        return p;
    }
    auto commit = run({"rev-list", "--parents", "-n", "1", oid, "--"});
    if (commit.code) {
        p.error = failure(commit);
        return p;
    }
    p.parents = commit.text().split(' ', Qt::SkipEmptyParts);
    if (p.parents.isEmpty() || p.parents.takeFirst() != oid) {
        p.error = "无法读取提交。";
        return p;
    }
    if (action == Action::Undo) {
        if (oid != p.head) {
            p.error = "Undo Commit 只适用于当前 HEAD 提交。";
            return p;
        }
        if (p.parents.isEmpty()) {
            p.error = "首个提交没有父提交，暂不能 Undo Commit。";
            return p;
        }
        auto published = run({"for-each-ref", "--contains=" + oid, "--format=%(refname)", "refs/remotes/"});
        if (published.code) {
            p.error = failure(published);
            return p;
        }
        if (!published.text().isEmpty()) {
            p.error = "此提交已在本地远程跟踪分支中，请使用 Revert Commit。";
            return p;
        }
        auto tree = run({"rev-parse", p.parents.first() + "^{tree}"});
        if (tree.code)
            p.error = failure(tree);
        else
            p.tree = tree.text();
    } else {
        auto status = run({"status", "--porcelain=v1", "--untracked-files=no"});
        if (status.code)
            p.error = failure(status);
        else if (!status.out.trimmed().isEmpty())
            p.error = "Revert 前请先处理工作区和暂存区的已有改动。";
    }
    return p;
}
Result execute(const Plan &p, int mainline, const commitmodel::Runner &runner) {
    if (!p.error.isEmpty())
        return {false, p.error};
    auto fresh = prepare(p.root, p.oid, p.action);
    if (!fresh.error.isEmpty())
        return {false, fresh.error};
    if (fresh.head != p.head || fresh.reference != p.reference)
        return {false, "HEAD 或分支已变化，请重新操作。"};
    if (p.action == Action::Undo) {
        QTemporaryDir storage;
        if (!storage.isValid())
            return {false, "无法创建操作目录。"};
        auto guard = commitguard::prepare(p.root, storage.path(), p.head, p.reference, p.tree);
        if (!guard.error.isEmpty())
            return {false, guard.error};
        auto result = runner({"-c", "core.hooksPath=" + guard.hooks, "update-ref", "-m",
                              "undo commit: " + p.oid.left(12), p.reference.isEmpty() ? "HEAD" : p.reference,
                              p.parents.first(), p.head},
                             guard.environment(), {});
        auto now = gitprocess::execute(
            p.root, {"rev-parse", "--verify", p.reference.isEmpty() ? "HEAD" : p.reference});
        return {!now.code && now.text() == p.parents.first(), result.code ? failure(result) : QString{}};
    }
    QStringList args{"revert"};
    QProcessEnvironment env;
    if (p.action == Action::ContinueRevert) {
        args << "--continue";
        env.insert("GIT_EDITOR", "true");
    } else if (p.action == Action::AbortRevert)
        args << "--abort";
    else {
        args << "--no-edit";
        if (p.parents.size() > 1) {
            if (mainline < 1 || mainline > p.parents.size())
                return {false, "请选择有效的 Mainline parent。"};
            args << "-m" << QString::number(mainline);
        }
        args << p.oid;
    }
    auto result = runner(args, env, {});
    return {result.code == 0, result.code ? failure(result) : QString{}};
}
} // namespace historyactions
