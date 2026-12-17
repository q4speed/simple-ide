// SPDX-License-Identifier: GPL-3.0-only
#include "comparison.h"
#include "gitprocess.h"
ReviewResult compareDetailed(const QString &before, const QString &after,
                             std::shared_ptr<std::atomic_bool> cancel) {
    ReviewResult result;
    auto &hunks = result.hunks;
    if (before == after)
        return result;
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        result.error = "无法创建 diff 临时目录";
        return result;
    }
    for (auto [name, body] : {std::pair{"old", &before}, std::pair{"new", &after}}) {
        QFile f(tmp.filePath(name));
        if (!f.open(QIODevice::WriteOnly)) {
            result.error = f.errorString();
            return result;
        }
        auto bytes = body->toUtf8();
        if (f.write(bytes) != bytes.size()) {
            result.error = f.errorString();
            return result;
        }
    }
    auto comparison = gitprocess::execute(
        tmp.path(),
        {"diff", "--no-index", "--no-color", "--no-ext-diff", "--text", "-U0", "--", "old", "new"}, {}, {},
        cancel);
    if (comparison.failure == processes::Failure::Canceled) {
        result.canceled = true;
        return result;
    }
    if (comparison.code != 0 && comparison.code != 1) {
        result.error = comparison.err.isEmpty() ? "无法完成 diff" : QString::fromUtf8(comparison.err);
        return result;
    }
    auto patch = comparison.out;
    static const QRegularExpression header(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)");
    for (auto &line : QString::fromUtf8(patch).split('\n')) {
        auto m = header.match(line);
        if (m.hasMatch()) {
            int count = m.captured(4).isEmpty() ? 1 : m.captured(4).toInt();
            int oldCount = m.captured(2).isEmpty() ? 1 : m.captured(2).toInt();
            hunks.append({m.captured(3).toInt() - (count ? 1 : 0),
                          count,
                          {},
                          m.captured(1).toInt() - (oldCount ? 1 : 0)});
        } else if (!hunks.isEmpty() && line.startsWith('-'))
            hunks.last().old << line.mid(1);
    }
    return result;
}

QList<Hunk> compareText(const QString &before, const QString &after) {
    return compareDetailed(before, after).hunks;
}
