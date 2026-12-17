// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "comparison.h"
#include <QtGui>
#include <algorithm>

// Monotone content coordinates, independent of scrollbar ranges and view sizes.
// Repeated coordinates represent content present on only one side.
class ScrollMapping {
public:
    QVector<QPointF> anchors;
    double map(double value, bool reverse = false) const {
        if (anchors.isEmpty()) return 0;
        auto x = [reverse](QPointF p){ return reverse ? p.y() : p.x(); };
        auto y = [reverse](QPointF p){ return reverse ? p.x() : p.y(); };
        auto next = std::upper_bound(anchors.begin(), anchors.end(), value,
            [&](double v, QPointF p){ return v < x(p); });
        if (next == anchors.begin()) return y(*next);
        auto previous = next - 1;
        if (next == anchors.end()) return y(*previous);
        double length = x(*next) - x(*previous);
        return y(*previous) + (length > 0 ? (value - x(*previous)) / length : 0)
            * (y(*next) - y(*previous));
    }
};

inline ScrollMapping diffScrollMapping(const QList<Hunk>& hunks, int oldLines, int newLines) {
    ScrollMapping result;
    result.anchors.append({0, 0});
    for (const auto& h : hunks) {
        result.anchors.append({double(h.oldLine), double(h.line)});
        result.anchors.append({double(h.oldLine + h.old.size()), double(h.line + h.count)});
    }
    result.anchors.append({double(oldLines), double(newLines)});
    return result;
}

// Qt's native Markdown renderer does not expose source positions. Associate its
// text blocks with exact, ordered text matches in the source, ignoring markup.
// Unmatched constructs use the surrounding verified anchors, never whole-page %.
inline QVector<QPair<int,int>> markdownSourceBlocks(const QString& source, QTextDocument* document) {
    auto normalized = [](QString text) {
        QString result;
        for (auto c : text) if (c.isLetterOrNumber()) result += c;
        return result;
    };
    QString searchable;searchable.reserve(source.size());
    QVector<int> sourceLines;sourceLines.reserve(source.size());
    int line = 0;
    static const QRegularExpression linkTarget(R"(!?\[([^\]]*)\]\([^\)]*\))");
    static const QRegularExpression tag(R"(<[^>]+>)");
    for (auto text : source.split('\n')) {
        text.replace(linkTarget, "\\1");
        text.remove(tag);
        auto key = normalized(text);
        searchable += key;
        for (int i = 0; i < key.size(); ++i) sourceLines.append(line);
        ++line;
    }
    QVector<QPair<int,int>> result;
    int offset = 0;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        const auto key = normalized(block.text());
        if (key.isEmpty()) continue;
        // Bound work for unsupported HTML and other unmatched constructs.
        auto window = QStringView(searchable).mid(offset, qMin(searchable.size()-offset, qsizetype(8192)+key.size()));
        int found = window.indexOf(key);
        if (found < 0) continue;
        found += offset;
        result.append({sourceLines[found], block.position()});
        offset = found + key.size();
    }
    return result;
}
