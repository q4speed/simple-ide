// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>
#include <QVector>

namespace jsonview {
constexpr int maxBytes = 4 * 1024 * 1024;
enum class Kind { Object, Array, String, Number, Boolean, Null };
struct Node {
    Kind kind;
    int parent, row, begin, end;
    QString key, value;
    QVector<int> children;
    int keyBegin = -1, keyEnd = -1;
    bool container() const { return kind == Kind::Object || kind == Kind::Array; }
};
struct Edit {
    int begin, end;
    QString replacement, error;
};
struct Document {
    QString text, error;
    int line = -1, column = -1;
    QVector<Node> nodes;
    QString path(int id) const;
    Edit edit(int id, bool rename, const QString &text) const;
    QString raw(int id) const;
    QString member(int id) const;
    QString formatted(int id = 0) const;
};
Document parse(QString text);
struct Change { int before, after; };
QVector<Change> compare(const Document &before, const Document &after);
} // namespace jsonview
