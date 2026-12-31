// SPDX-License-Identifier: GPL-3.0-only
#include "pushmodel.h"
namespace gitpush {
namespace {
QString failure(const gitprocess::Result &r) {
    return r.err.isEmpty() ? QString("git · exit %1").arg(r.code) : QString::fromUtf8(r.err).trimmed();
}
bool oid(const QString &s) {
    return QRegularExpression("^(?:[0-9a-f]{40}|[0-9a-f]{64})$").match(s).hasMatch();
}
QString trackingRef(const QStringList &specs, const QString &target) {
    const auto source = "refs/heads/" + target;
    auto match = [](QString pattern, const QString &value, QString *capture = nullptr) {
        auto expression =
            QRegularExpression("^" + QRegularExpression::escape(pattern).replace("\\*", "(.*)") + "$");
        auto found = expression.match(value);
        if (capture && found.hasMatch())
            *capture = found.captured(1);
        return found.hasMatch();
    };
    for (auto spec : specs)
        if (spec.startsWith('^') && match(spec.mid(1), source))
            return {};
    QSet<QString> destinations;
    for (auto spec : specs) {
        if (spec.startsWith('+'))
            spec.remove(0, 1);
        auto parts = spec.split(':');
        if (parts.size() != 2 || parts[0].count('*') > 1 || parts[1].count('*') != parts[0].count('*'))
            continue;
        QString capture;
        if (!match(parts[0], source, &capture))
            continue;
        auto destination = parts[1];
        destination.replace("*", capture);
        if (destination.startsWith("refs/remotes/"))
            destinations.insert(destination);
    }
    return destinations.size() == 1 ? *destinations.begin() : QString{};
}
QString remoteHead(const Selection &s, const QString &url, QString &error, processes::Cancellation cancel) {
    auto result = gitprocess::execute(s.root, {"ls-remote", "--heads", "--", url, "refs/heads/" + s.target},
                                      {}, {}, cancel);
    if (result.code) {
        error = result.failure == processes::Failure::Timeout
                    ? QString("查询远端分支超时，请检查网络后重试。")
                    : failure(result);
        return {};
    }
    for (auto line : result.out.split('\n')) {
        auto fields = line.split('\t');
        if (fields.size() == 2 && fields[1].trimmed() == ("refs/heads/" + s.target).toUtf8()) {
            auto value = QString::fromLatin1(fields[0]);
            if (oid(value))
                return value;
            error = "无法读取 remote commit。";
        }
    }
    return {};
}
} // namespace
Plan prepare(const Selection &s, processes::Cancellation cancel) {
    Plan p;
    p.selection = s;
    auto run = [&](QStringList args) { return gitprocess::execute(s.root, args, {}, {}, cancel); };
    auto fail = [&](const gitprocess::Result &v) {
        if (v.code)
            p.error = failure(v);
        return v.code != 0;
    };
    if (s.branch.isEmpty() || s.target.isEmpty() || s.remote.isEmpty() ||
        run({"check-ref-format", "refs/heads/" + s.branch}).code ||
        run({"check-ref-format", "refs/heads/" + s.target}).code) {
        p.error = "请选择有效的 Local branch 和 Target branch。";
        return p;
    }
    auto remotes = run({"remote"});
    if (fail(remotes))
        return p;
    if (!remotes.text().split('\n').contains(s.remote)) {
        p.error = "Remote 已不存在。";
        return p;
    }
    auto source = run({"rev-parse", "--verify", "refs/heads/" + s.branch + "^{commit}"});
    if (fail(source))
        return p;
    p.sourceOid = source.text();
    auto urls = run({"remote", "get-url", "--push", "--all", s.remote});
    if (fail(urls))
        return p;
    auto destinations = urls.text().split('\n', Qt::SkipEmptyParts);
    if (destinations.size() != 1) {
        p.error = "此 remote 配置了多个 Push URL，暂不支持统一预览，请在终端 Push。";
        return p;
    }
    p.pushUrl = destinations.first();
    auto fetch = run({"config", "--get-all", "remote." + s.remote + ".fetch"});
    if (fetch.code != 0 && fetch.code != 1) {
        p.error = failure(fetch);
        return p;
    }
    p.fetchSpecs = fetch.text().split('\n', Qt::SkipEmptyParts);
    p.trackingRef = trackingRef(p.fetchSpecs, s.target);
    if (!p.trackingRef.isEmpty())
        p.trackingOid = run({"rev-parse", "--verify", p.trackingRef}).text();
    // A tracking ref describes the fetch endpoint only. Never use it for a
    // different push URL, or infer a new branch from a missing local ref.
    if (s.preferTracking && oid(p.trackingOid) && p.trackingOid != p.sourceOid) {
        auto fetchUrl = run({"remote", "get-url", s.remote});
        if (!fetchUrl.code && fetchUrl.text() == p.pushUrl &&
            !run({"merge-base", "--is-ancestor", p.trackingOid, p.sourceOid}).code) {
            p.targetOid = p.trackingOid;
            p.fromTracking = true;
        }
    }
    if (!p.fromTracking) {
        p.targetOid = remoteHead(s, p.pushUrl, p.error, cancel);
        if (!p.error.isEmpty())
            return p;
    }
    if (!p.fromTracking && !p.targetOid.isEmpty()) {
        if (run({"cat-file", "-e", p.targetOid + "^{commit}"}).code) {
            p.error = "Remote 有尚未 fetch 的提交，请先 fetch 后重新打开 Push。";
            return p;
        }
        auto ancestor = run({"merge-base", "--is-ancestor", p.targetOid, p.sourceOid});
        if (ancestor.code) {
            p.error = ancestor.code == 1 ? "无法 fast-forward，请先 pull 或合并目标分支，再 Push。"
                                         : failure(ancestor);
            return p;
        }
    }
    auto range = p.targetOid.isEmpty() ? p.sourceOid : p.targetOid + ".." + p.sourceOid;
    auto count = run({"rev-list", "--count", range, "--"});
    if (fail(count))
        return p;
    p.count = count.text().toInt();
    // Use the exact reviewed snapshot, and exclude commits already on the
    // destination.
    auto history =
        run({"log", "-z", "-n", "200", "--format=%H%x00%P%x00%an%x00%aI%x00%D%x00%s", range, "--"});
    if (fail(history))
        return p;
    auto fields = history.out.split('\0');
    for (int i = 0; i + 5 < fields.size(); i += 6)
        if (oid(QString::fromLatin1(fields[i]).trimmed()))
            p.commits << gitlog::Commit{
                QString::fromLatin1(fields[i]).trimmed(), QString::fromLatin1(fields[i + 1]),
                QString::fromUtf8(fields[i + 2]),         QString::fromUtf8(fields[i + 3]),
                QString::fromUtf8(fields[i + 4]),         QString::fromUtf8(fields[i + 5])};
    auto files = p.targetOid.isEmpty()
                     ? run({"ls-tree", "-r", "--name-only", "-z", p.sourceOid, "--"})
                     : run({"diff", "--name-status", "--no-renames", "-z", p.targetOid, p.sourceOid, "--"});
    if (fail(files))
        return p;
    auto paths = files.out.split('\0');
    if (p.targetOid.isEmpty()) {
        for (const auto &path : paths)
            if (!path.isEmpty())
                p.files << gitlog::File{QString::fromUtf8(path), 'A'};
    } else {
        for (int i = 0; i + 1 < paths.size(); i += 2)
            if (!paths[i].isEmpty())
                p.files << gitlog::File{QString::fromUtf8(paths[i + 1]), paths[i][0]};
    }
    return p;
}
QString validate(const Plan &p, processes::Cancellation cancel) {
    if (!p.error.isEmpty() || !oid(p.sourceOid))
        return "Push 预览无效，请刷新。";
    auto source = gitprocess::execute(
        p.selection.root, {"rev-parse", "--verify", "refs/heads/" + p.selection.branch + "^{commit}"}, {}, {},
        cancel);
    if (source.code || source.text() != p.sourceOid)
        return "Local branch 已变化，请刷新 Push 预览后重新确认。";
    QString error;
    auto urls = gitprocess::execute(
        p.selection.root, {"remote", "get-url", "--push", "--all", p.selection.remote}, {}, {}, cancel);
    if (urls.code || urls.text() != p.pushUrl)
        return "Remote Push URL 已变化，请刷新 Push 预览。";
    auto target = remoteHead(p.selection, p.pushUrl, error, cancel);
    if (!error.isEmpty())
        return error;
    if (target != p.targetOid)
        return "远端分支与预览不一致，未推送。请先 Fetch，或在 Push 窗口点击刷新后重新确认。";
    return {};
}
QStringList arguments(const Plan &p) {
    return {"push", "--no-follow-tags", "--", p.pushUrl, p.sourceOid + ":refs/heads/" + p.selection.target};
}
QString recordSuccess(const Plan &p, processes::Cancellation cancel) {
    auto run = [&](QStringList args) { return gitprocess::execute(p.selection.root, args, {}, {}, cancel); };
    auto urls = run({"remote", "get-url", "--push", "--all", p.selection.remote});
    auto fetch = run({"config", "--get-all", "remote." + p.selection.remote + ".fetch"});
    if (urls.code || urls.text() != p.pushUrl || fetch.text().split('\n', Qt::SkipEmptyParts) != p.fetchSpecs)
        return "Push 已完成；remote 配置已变化，未更新本地跟踪关系。";
    if (p.trackingRef.isEmpty())
        return p.selection.upstream
                   ? QString("Push 已完成；remote 没有唯一可用的跟踪 refspec，未设置 upstream。")
                   : QString{};
    auto current = run({"rev-parse", "--verify", p.trackingRef});
    if (current.text() != p.sourceOid) {
        auto expected = p.trackingOid.isEmpty() ? QString(p.sourceOid.size(), '0') : p.trackingOid;
        auto update = run({"update-ref", p.trackingRef, p.sourceOid, expected});
        if (update.code)
            return "Push 已完成；跟踪引用已被其他操作更新，未覆盖。\n" + failure(update);
    }
    if (p.selection.upstream) {
        auto branch = run({"rev-parse", "--verify", "refs/heads/" + p.selection.branch});
        if (branch.code || branch.text() != p.sourceOid)
            return "Push 已完成；本地分支已变化，未修改 upstream。";
        auto update = run({"branch", "--set-upstream-to=" + p.trackingRef, "--", p.selection.branch});
        if (update.code)
            return "Push 已完成；upstream 未设置。\n" + failure(update);
    }
    return {};
}
} // namespace gitpush
