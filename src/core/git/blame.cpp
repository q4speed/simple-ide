// SPDX-License-Identifier: GPL-3.0-only
#include "blame.h"
#include "gitprocess.h"

namespace gitblame {
Result read(QString root, QString path, QString text, processes::Cancellation cancel) {
    if (text.isEmpty()) return {};
    if (text.size() > 4 * 1024 * 1024 || text.count('\n') > 100000)
        return {{}, "文件过大，无法显示逐行提交信息"};
    const auto data = gitprocess::execute(root, {"blame", "--porcelain", "--encoding=UTF-8",
                                                 "--contents", "-", "--", path}, {}, text.toUtf8(), cancel);
    if (data.code || data.failure != processes::Failure::None) {
        const auto detail = QString::fromUtf8(data.err).trimmed();
        return {{}, detail.isEmpty() ? QString("无法获取逐行提交信息") : detail};
    }
    // Porcelain emits the author and subject only on the first occurrence of each commit.
    Result result;
    QHash<QByteArray, Line> commits;
    Line *entry = nullptr;
    QByteArrayView remaining(data.out);
    while (!remaining.isEmpty()) {
        if (cancel && cancel->load()) return {};
        const auto end = remaining.indexOf('\n');
        if (end < 0) break;
        const auto row = remaining.first(end);
        remaining = remaining.sliced(end + 1);
        if (!entry) {
            const int size = row.indexOf(' ');
            if (size != 40 && size != 64) return {{}, "无法识别 Git Blame 输出"};
            const auto oid = row.first(size).toByteArray();
            entry = &commits[oid];
            if (oid != QByteArray(size, '0')) entry->oid = QString::fromLatin1(oid);
        } else if (row.startsWith('\t')) {
            result.lines.append(*entry);
            entry = nullptr;
        } else if (row.startsWith("author ")) {
            entry->author = QString::fromUtf8(row.sliced(7));
        } else if (row.startsWith("author-time ")) {
            entry->date = QDateTime::fromSecsSinceEpoch(row.sliced(12).toLongLong()).toString("yyyy-MM-dd HH:mm");
        } else if (row.startsWith("summary ")) {
            entry->summary = QString::fromUtf8(row.sliced(8));
        }
    }
    if (result.lines.size() != text.count('\n') + !text.endsWith('\n'))
        return {{}, "提交信息与编辑器行数不一致"};
    return result;
}
} // namespace gitblame
