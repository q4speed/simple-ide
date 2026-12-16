// SPDX-License-Identifier: GPL-3.0-only
#include "logmodel.h"
namespace gitlog {
namespace {
bool valid(const QString &oid) {
    return QRegularExpression("^(?:[0-9a-f]{40}|[0-9a-f]{64})$").match(oid).hasMatch();
}
QString error(const gitprocess::Result &r) {
    return r.code ? (r.err.isEmpty() ? QString("git · exit %1").arg(r.code) : QString::fromUtf8(r.err))
                  : QString{};
}
} // namespace
Log read(const Query &query, processes::Cancellation cancel) {
    Log value;
    auto refs = gitprocess::execute(
        query.root,
        {"for-each-ref", "--sort=refname", "--format=%(refname)", "refs/heads", "refs/remotes", "refs/tags"},
        {}, {}, cancel);
    if (refs.code) {
        value.error = error(refs);
        return value;
    }
    for (auto ref : QString::fromUtf8(refs.out).split('\n', Qt::SkipEmptyParts)) {
        QString group = ref.startsWith("refs/heads/")     ? "Local"
                        : ref.startsWith("refs/remotes/") ? "Remote"
                                                          : "Tags";
        value.refs << Ref{ref.mid(group == "Local" ? 11 : group == "Remote" ? 13 : 10), ref, group};
    }
    QStringList args{"--literal-pathspecs",
                     "log",
                     "--topo-order",
                     "--parents",
                     "-z",
                     "-n",
                     QString::number(qBound(1, query.limit, 2000) + 1),
                     "--format=%H%x00%P%x00%an%x00%aI%x00%D%x00%s"};
    if (query.ref.isEmpty())
        args << "--all";
    else if (query.ref == "HEAD" || query.ref.startsWith("refs/"))
        args << query.ref;
    else {
        value.error = "无效 Git 引用";
        return value;
    }
    args << "--";
    if (!query.path.isEmpty())
        args << query.path;
    auto result = gitprocess::execute(query.root, args, {}, {}, cancel);
    value.error = error(result);
    if (result.code)
        return value;
    auto fields = result.out.split('\0');
    for (int i = 0; i + 5 < fields.size(); i += 6) {
        auto oid = QString::fromLatin1(fields[i]).trimmed();
        if (!valid(oid))
            continue;
        value.commits << Commit{oid,
                                QString::fromLatin1(fields[i + 1]),
                                QString::fromUtf8(fields[i + 2]),
                                QString::fromUtf8(fields[i + 3]),
                                QString::fromUtf8(fields[i + 4]),
                                QString::fromUtf8(fields[i + 5])};
    }
    value.head = gitprocess::execute(query.root, {"rev-parse", "--verify", "HEAD"}, {}, {}, cancel).text();
    auto revert = gitprocess::execute(query.root, {"rev-parse", "--git-path", "REVERT_HEAD"}, {}, {}, cancel);
    value.reverting = !revert.code && QFileInfo::exists(QDir(query.root).filePath(revert.text()));
    // Bounded reachability query; never call an unclassified row 'pushed' after truncation.
    auto unpublished = gitprocess::execute(query.root,
        {"rev-list", "--topo-order", "--max-count=50001", "--all", "--not", "--remotes"}, {}, {}, cancel);
    if (unpublished.code) value.publicationError = error(unpublished);
    else {
        auto ids = unpublished.text().split('\n', Qt::SkipEmptyParts);
        const bool complete = ids.size() <= 50000;
        QSet<QString> local(ids.begin(), ids.end());
        for (auto &commit : value.commits)
            commit.publication = local.contains(commit.oid) ? Publication::LocalOnly
                : complete ? Publication::RemoteKnown : Publication::Unknown;
    }
    value.more = value.commits.size() > query.limit;
    if (value.more)
        value.commits.removeLast();
    return value;
}
Detail detail(const QString &root, const QString &oid, processes::Cancellation cancel) {
    Detail value;
    value.oid = oid;
    if (!valid(oid)) {
        value.error = "无效 commit OID";
        return value;
    }
    auto message = gitprocess::execute(root, {"show", "-s", "--format=%P%x00%B", oid}, {}, {}, cancel);
    if (message.code) {
        value.error = error(message);
        return value;
    }
    auto split = message.out.indexOf('\0');
    value.parent = QString::fromLatin1(message.out.left(split)).section(' ', 0, 0).trimmed();
    value.message = QString::fromUtf8(message.out.mid(split + 1)).trimmed();
    QStringList args{"--literal-pathspecs"};
    if (value.parent.isEmpty())
        args << "diff-tree" << "--root" << "--no-commit-id" << "-r" << "--name-status" << "--relative"
             << "--no-renames"
             << "-z" << oid;
    else
        args << "diff" << "--name-status" << "--relative" << "--no-renames" << "-z" << value.parent << oid;
    args << "--";
    auto files = gitprocess::execute(root, args, {}, {}, cancel);
    value.error = error(files);
    auto fields = files.out.split('\0');
    for (int i = 0; i + 1 < fields.size(); i += 2)
        if (!fields[i].isEmpty())
            value.files << File{QString::fromUtf8(fields[i + 1]), fields[i][0]};
    return value;
}
} // namespace gitlog
