// SPDX-License-Identifier: GPL-3.0-only
#include "selectionhistory.h"
#include "commitmodel.h"
#include "comparison.h"

namespace selectionhistory {
namespace {
// Follow surviving lines and the old side of replacements. Insertions have no ancestor.
QPair<int, int> originalRange(int first, int last, const QList<Hunk> &hunks) {
    int start = -1, end = -1, current = 0, original = 0;
    auto include = [&](int a, int b) {
        if (a > b)
            return;
        if (start < 0)
            start = a;
        end = b;
    };
    auto unchanged = [&](int until) {
        include(original + qMax(first, current) - current, original + qMin(last, until) - current);
    };
    for (const auto &h : hunks) {
        if (h.line > last)
            break;
        unchanged(h.line - 1);
        if (h.count && first < h.line + h.count && !h.old.isEmpty()) {
            if (h.count == h.old.size())
                include(h.oldLine + qMax(first - h.line, 0), h.oldLine + qMin(last - h.line, h.count - 1));
            else
                include(h.oldLine, h.oldLine + h.old.size() - 1);
        }
        current = h.line + h.count;
        original = h.oldLine + h.old.size();
    }
    unchanged(last);
    return {start, end};
}
} // namespace

Page read(const Query &q, int offset, processes::Cancellation token) {
    Page result;
    if (q.head.isEmpty() || q.first < 0 || q.last < q.first) {
        result.error = "没有可查询的已提交行。";
        return result;
    }
    auto base = commitmodel::previewTrees(q.root, {}, q.head, q.path);
    if (!base.text) {
        result.error = base.error.isEmpty() ? base.notice.trimmed() : base.error;
        return result;
    }
    auto diff = compareDetailed(base.after, q.text, token);
    if (!diff.error.isEmpty() || diff.canceled) {
        result.error = diff.error;
        return result;
    }
    auto [first, last] = originalRange(q.first, q.last, diff.hunks);
    if (first < 0 || base.after.isEmpty()) {
        result.error = "所选内容在 HEAD 中没有对应行，暂无提交历史。";
        return result;
    }
    constexpr int limit = 30;
    auto range = QString::number(first + 1) + "," + QString::number(last + 1) + ":" + q.path;
    auto log =
        gitprocess::execute(q.root,
                            {"--literal-pathspecs", "log", "--no-color", "--no-ext-diff", "--no-textconv",
                             "--no-show-signature", "-L", range, "--skip=" + QString::number(offset), "-n",
                             QString::number(limit + 1), "--format=%x00%H%x00%an%x00%as%x00%s%x00", q.head},
                            {}, {}, token);
    if (log.code) {
        result.error = log.err.isEmpty() ? QString("无法读取选区历史。") : QString::fromUtf8(log.err);
        return result;
    }
    const auto fields = QString::fromUtf8(log.out).split(QChar::Null);
    for (int i = 1; i + 4 < fields.size(); i += 5) {
        auto patch = fields[i + 4];
        // The dialog already identifies the file. Keep the hunk coordinates and content.
        auto hunk = patch.indexOf("\n@@ ");
        if (hunk >= 0)
            patch.remove(0, hunk + 1);
        result.entries.append({fields[i], fields[i + 1], fields[i + 2], fields[i + 3], patch});
    }
    if (result.entries.size() > limit) {
        result.entries.removeLast();
        result.more = true;
    }
    return result;
}
} // namespace selectionhistory
