// SPDX-License-Identifier: GPL-3.0-only
#include "jsondocument.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace jsonview {
namespace {
QString quoted(const QString &s) {
    auto data = QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(data.mid(1, data.size() - 2));
}

// Keep ranges into the snapshot. Converting the whole input to a QJsonObject
// would reorder keys and round numbers outside the native integer range.
class Reader {
    Document doc;
    int pos = 0;

    QChar current() const { return pos < doc.text.size() ? doc.text[pos] : QChar{}; }
    void spaces() {
        while (current() == ' ' || current() == '\n' || current() == '\r' || current() == '\t')
            ++pos;
    }
    bool take(QChar c) {
        if (current() != c) return false;
        ++pos;
        return true;
    }
    bool fail(const QString &message) {
        doc.error = message;
        const auto prefix = QStringView(doc.text).left(pos);
        doc.line = prefix.count('\n');
        doc.column = pos - prefix.lastIndexOf('\n') - 1;
        return false;
    }
    bool string(QString &decoded) {
        int from = pos;
        if (!take('"')) return fail("对象的键需要双引号");
        bool escaped = false;
        while (pos < doc.text.size()) {
            if (current().unicode() < 32) return fail("字符串包含未转义的控制字符");
            if (take('"')) {
                if (!escaped) {
                    decoded = doc.text.mid(from + 1, pos - from - 2);
                } else {
                    auto json = QJsonDocument::fromJson("[" + doc.text.mid(from, pos - from).toUtf8() + "]");
                    if (json.isNull()) return fail("字符串转义无效");
                    decoded = json.array().first().toString();
                }
                return true;
            }
            if (take('\\')) {
                escaped = true;
                if (take('u')) {
                    for (int i = 0; i < 4; ++i) {
                        if (!QStringLiteral("0123456789abcdefABCDEF").contains(current()))
                            return fail("Unicode 转义需要四位十六进制数字");
                        ++pos;
                    }
                    continue;
                }
                if (!QStringLiteral("\"\\/bfnrt").contains(current())) return fail("字符串转义无效");
            }
            ++pos;
        }
        return fail("字符串缺少结束引号");
    }
    bool value(int parent, int row, QString key, int depth) {
        if (depth > 128 || doc.nodes.size() >= 100000) {
            doc.error = "层级超过 128 或节点超过 10 万，请使用源码视图";
            return false;
        }
        spaces();
        int id = doc.nodes.size();
        doc.nodes.append(Node{Kind::Null, parent, row, pos, pos, std::move(key), {}, {}});
        const bool object = take('{');
        if (object || take('[')) {
            doc.nodes[id].kind = object ? Kind::Object : Kind::Array;
            QChar close = object ? '}' : ']';
            QSet<QString> keys;
            spaces();
            if (!take(close)) {
                int index = 0;
                do {
                    spaces();
                    QString child = QString::number(index);
                    const int keyBegin = pos;
                    int keyEnd = -1;
                    if (object) {
                        if (!string(child)) return false;
                        keyEnd = pos;
                        if (keys.contains(child)) return fail("存在重复的键，无法唯一定位，请检查源码");
                        keys.insert(child);
                        spaces();
                        if (!take(':')) return fail("键后缺少冒号");
                    }
                    const int childId = doc.nodes.size();
                    doc.nodes[id].children.append(childId);
                    if (!value(id, index++, child, depth + 1)) return false;
                    if (object) {
                        doc.nodes[childId].keyBegin = keyBegin;
                        doc.nodes[childId].keyEnd = keyEnd;
                    }
                    spaces();
                } while (take(','));
                if (!take(close)) return fail(QString("需要逗号或 %1").arg(close));
            }
        } else if (current() == '"') {
            doc.nodes[id].kind = Kind::String;
            if (!string(doc.nodes[id].value)) return false;
        } else {
            static const QRegularExpression literal(
                R"(\A(?:true|false|null|-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?)\z)");
            const auto start = pos;
            while (pos < doc.text.size() && current().unicode() > 32 &&
                   current() != ',' && current() != ']' && current() != '}') ++pos;
            auto &node = doc.nodes[id];
            node.value = doc.text.mid(start, pos - start);
            if (!literal.match(node.value).hasMatch()) {
                pos = start;
                return fail("需要有效的 JSON 值");
            }
            node.kind = node.value == "null" ? Kind::Null :
                        node.value == "true" || node.value == "false" ? Kind::Boolean : Kind::Number;
        }
        doc.nodes[id].end = pos;
        return true;
    }
  public:
    Document read(QString input) {
        if (input.size() > maxBytes || input.toUtf8().size() > maxBytes) {
            doc.error = "JSON 预览支持 4 MiB 以内的文件，请使用源码视图";
            return doc;
        }
        doc.text = std::move(input);
        take(QChar(0xfeff));
        if (value(-1, 0, "root", 0)) {
            spaces();
            if (pos != doc.text.size()) fail("JSON 值之后有多余内容");
        }
        if (!doc.error.isEmpty()) doc.nodes.clear();
        return std::move(doc);
    }
};

void appendFormatted(const Document &doc, int id, int depth, QString &out) {
    const auto &node = doc.nodes[id];
    if (node.children.isEmpty()) {
        out += doc.raw(id);
        return;
    }
    bool object = node.kind == Kind::Object;
    out += object ? "{\n" : "[\n";
    for (int child : node.children) {
        out += QString((depth + 1) * 2, ' ');
        if (object) out += quoted(doc.nodes[child].key) + ": ";
        appendFormatted(doc, child, depth + 1, out);
        out += child == node.children.last() ? "\n" : ",\n";
    }
    out += QString(depth * 2, ' ');
    out += object ? '}' : ']';
}
} // namespace

Document parse(QString input) { return Reader{}.read(std::move(input)); }
Edit Document::edit(int id, bool rename, const QString &input) const {
    const auto &node = nodes[id];
    Edit change{node.begin, node.end, input, {}};
    if (input.size() > maxBytes) change.error = "内容超过 4 MiB";
    else if (rename) {
        if (node.keyBegin < 0) change.error = "只能修改对象的键名";
        else {
            for (int other : nodes[node.parent].children)
                if (other != id && nodes[other].key == input)
                    return {0, 0, {}, "同一对象中已存在这个键"};
            change = {node.keyBegin, node.keyEnd, quoted(input), {}};
        }
    } else if (node.kind == Kind::String) {
        change.replacement = quoted(input);
    } else {
        auto fragment = parse(input);
        if (!fragment.error.isEmpty()) change.error = "请输入有效的 JSON 值";
        else {
            change.replacement = fragment.raw(0);
            if (fragment.nodes.first().container()) {
                // Combined nesting/node counts may exceed the limit even for a valid fragment.
                auto candidate = text;
                candidate.replace(node.begin, node.end - node.begin, change.replacement);
                change.error = parse(std::move(candidate)).error;
            }
        }
    }
    if (change.error.isEmpty() &&
        text.toUtf8().size() - text.mid(change.begin, change.end - change.begin).toUtf8().size()
            + change.replacement.toUtf8().size() > maxBytes)
        change.error = "修改后内容超过 4 MiB";
    return change;
}

QString Document::raw(int id) const {
    const auto &node = nodes[id];
    return text.mid(node.begin, node.end - node.begin);
}
QString Document::member(int id) const {
    const auto &node = nodes[id];
    if (node.keyBegin < 0) return formatted(id);
    return text.mid(node.keyBegin, node.keyEnd - node.keyBegin) + ": " + formatted(id);
}
QString Document::formatted(int id) const {
    QString out;
    appendFormatted(*this, id, 0, out);
    return out;
}
QString Document::path(int id) const {
    static const QRegularExpression simple(R"(^[A-Za-z_$][A-Za-z0-9_$]*\z)");
    QStringList parts;
    while (nodes[id].parent >= 0) {
        const auto &node = nodes[id];
        id = node.parent;
        if (nodes[id].kind == Kind::Array)
            parts.prepend("[" + node.key + "]");
        else if (simple.match(node.key).hasMatch())
            parts.prepend((id == 0 ? "" : ".") + node.key);
        else
            parts.prepend("[" + quoted(node.key) + "]");
    }
    return parts.isEmpty() ? "$" : parts.join("");
}

QVector<Change> compare(const Document &before, const Document &after) {
    QVector<Change> changes;
    auto visit = [&](auto &self, int a, int b) -> void {
        if (a < 0 || b < 0) {
            changes.append(Change{a, b});
            return;
        }
        const auto &left = before.nodes[a], &right = after.nodes[b];
        if (left.kind != right.kind || left.value != right.value) {
            changes.append(Change{a, b});
            return;
        }
        if (!left.container()) return;
        QHash<QString, int> remaining;
        for (int i : left.children) remaining.insert(before.nodes[i].key, i);
        for (int i : right.children) {
            auto found = remaining.find(after.nodes[i].key);
            int old = found == remaining.end() ? -1 : found.value();
            if (old >= 0) remaining.erase(found);
            self(self, old, i);
        }
        for (int i : left.children)
            if (remaining.contains(before.nodes[i].key)) self(self, i, -1);
    };
    if (!before.nodes.isEmpty() && !after.nodes.isEmpty()) visit(visit, 0, 0);
    return changes;
}
} // namespace jsonview
