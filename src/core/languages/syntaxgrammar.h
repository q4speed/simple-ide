// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <atomic>
#include <memory>
namespace syntax {
struct Rule {
    QRegularExpression begin, end;
    QList<int> children;
    int style = -1;
    bool region = false;
    int contentStyle = -2; // -2 inherits region name; contentName can reset to surrounding text.
};
struct Grammar {
    QList<Rule> rules;
    QList<int> roots;
    QString error;
};
std::shared_ptr<const Grammar> compile(const QJsonObject &, const QHash<QString, QJsonObject> &embedded = {});
struct Line {
    QByteArray text, styles;
    QList<int> state;
    bool valid = true;
};
struct Document {
    QList<Line> lines;
    int bytes = 0, parsedLines = 0;
    bool moreWork = false;
    QString diagnostic;
};
struct Styled {
    std::shared_ptr<const Document> document;
    QByteArray styles;
    int start = 0;
    bool canceled = false;
};
Styled parse(std::shared_ptr<const Grammar>, QByteArray, std::shared_ptr<const Document>, int requestedStart,
             int requestedEnd, std::shared_ptr<std::atomic_bool>);
} // namespace syntax
