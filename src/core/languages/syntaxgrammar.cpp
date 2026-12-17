// SPDX-License-Identifier: GPL-3.0-only
#include "syntaxgrammar.h"
namespace syntax {
namespace {
int tone(const QString &scope) {
    return scope.startsWith("entity.name.tag")                                                ? 6
           : scope.startsWith("entity.name.function") || scope.startsWith("support.function") ? 7
           : scope.startsWith("entity.other.attribute-name")                                  ? 8
           : scope.startsWith("entity.name.type")                                             ? 9
           : scope.startsWith("meta.directive")                                               ? 10
           : scope.startsWith("keyword")                                                      ? 1
           : scope.startsWith("string")                                                       ? 2
           : scope.startsWith("comment")                                                      ? 3
           : scope.contains("numeric")                                                        ? 4
           : scope.contains("escape")                                                         ? 5
                                                                                              : -1;
}
struct Compiler {
    std::shared_ptr<Grammar> grammar = std::make_shared<Grammar>();
    QJsonObject repository;
    QHash<QString, QList<int>> compiled;
    QSet<QString> resolving;
    void fail(QString message) {
        if (grammar->error.isEmpty())
            grammar->error = std::move(message);
    }
    QList<int> entry(QJsonObject object, int depth, const QString &name = {}) {
        if (depth > 64 || grammar->rules.size() >= 512) {
            fail("语法规则超过深度或数量上限。");
            return {};
        }
        for (auto field : {"captures", "beginCaptures", "endCaptures", "while", "applyEndPatternLast"})
            if (object.contains(field)) {
                fail(QString("当前语法子集不支持 %1。").arg(field));
                return {};
            }
        if (object.contains("include")) {
            auto target = object["include"].toString();
            if (!target.startsWith('#')) {
                fail("未声明嵌入语法或不支持的引用：" + target);
                return {};
            }
            auto key = target.mid(1);
            if (compiled.contains(key))
                return compiled[key];
            if (resolving.contains(key) || !repository.contains(key)) {
                fail("未找到或循环引用语法规则：" + target);
                return {};
            }
            resolving.insert(key);
            auto ids = entry(repository[key].toObject(), depth + 1, key);
            resolving.remove(key);
            compiled[key] = ids;
            return ids;
        }
        if (!object.contains("match") && !object.contains("begin"))
            return patterns(object["patterns"].toArray(), depth + 1);
        Rule rule;
        rule.region = object.contains("begin");
        rule.style = tone(object["name"].toString());
        if (object.contains("contentName"))
            rule.contentStyle = tone(object["contentName"].toString());
        rule.begin = QRegularExpression(object[rule.region ? "begin" : "match"].toString(),
                                        QRegularExpression::UseUnicodePropertiesOption);
        if (rule.region)
            rule.end =
                QRegularExpression(object["end"].toString(), QRegularExpression::UseUnicodePropertiesOption);
        if (rule.begin.pattern().isEmpty() || !rule.begin.isValid() ||
            (rule.region && (rule.end.pattern().isEmpty() || !rule.end.isValid()))) {
            fail("无效或不完整的语法正则表达式。");
            return {};
        }
        rule.begin.optimize();
        if (rule.region)
            rule.end.optimize();
        int id = grammar->rules.size();
        grammar->rules << rule;
        if (!name.isEmpty())
            compiled[name] = {id};
        auto children = patterns(object["patterns"].toArray(), depth + 1);
        grammar->rules[id].children = children;
        return {id};
    }
    QList<int> patterns(QJsonArray array, int depth) {
        QList<int> result;
        for (auto value : array) {
            if (!value.isObject()) {
                fail("语法 pattern 必须是对象。");
                break;
            }
            result.append(entry(value.toObject(), depth));
            if (!grammar->error.isEmpty())
                break;
        }
        return result;
    }
};
int activeTone(const Grammar &grammar, const QList<int> &state) {
    for (auto it = state.crbegin(); it != state.crend(); ++it) {
        const auto &rule = grammar.rules[*it];
        int style = rule.contentStyle == -2 ? rule.style : rule.contentStyle;
        if (style >= 0)
            return style;
    }
    return 0;
}
Line styleLine(const Grammar &grammar, QByteArray bytes, QList<int> state, QString &diagnostic,
               const std::shared_ptr<std::atomic_bool> &cancel, QElapsedTimer &budget) {
    Line result;
    result.text = bytes;
    result.state = state;
    if (bytes.size() > 16384) {
        result.valid = false;
        result.styles = QByteArray(bytes.size(), 0);
        diagnostic = "超长行已使用纯文本着色。";
        return result;
    }
    auto text = QString::fromUtf8(bytes);
    qsizetype position = 0;
    int transitions = 0;
    while (position < text.size()) {
        if (cancel->load())
            return result;
        if (++transitions > 32768 || budget.elapsed() > 200) {
            result.valid = false;
            diagnostic = "语法解析达到工作预算，剩余内容使用纯文本。";
            result.styles.append(bytes.size() - result.styles.size(), char(0));
            return result;
        }
        qsizetype next = text.size(), length = 0;
        int picked = -1;
        bool closing = false;
        auto consider = [&](const QRegularExpression &expression, int id, bool end) {
            if (cancel->load() || budget.elapsed() > 200)
                return;
            auto match = expression.match(text, position);
            if (match.hasMatch() && match.capturedStart() < next) {
                next = match.capturedStart();
                length = match.capturedLength();
                picked = id;
                closing = end;
            }
        };
        if (!result.state.isEmpty())
            consider(grammar.rules[result.state.last()].end, result.state.last(), true);
        auto candidates =
            result.state.isEmpty() ? grammar.roots : grammar.rules[result.state.last()].children;
        for (auto id : candidates)
            consider(grammar.rules[id].begin, id, false);
        if (next > position)
            result.styles.append(text.mid(position, next - position).toUtf8().size(),
                                 char(activeTone(grammar, result.state)));
        if (picked < 0)
            break;
        auto style = grammar.rules[picked].style;
        result.styles.append(text.mid(next, length).toUtf8().size(),
                             char(style < 0 ? activeTone(grammar, result.state) : style));
        if (closing)
            result.state.removeLast();
        else if (grammar.rules[picked].region) {
            if (result.state.size() >= 64) {
                diagnostic = "语法嵌套超过上限。";
                result.styles.append(bytes.size() - result.styles.size(), char(0));
                break;
            }
            result.state << picked;
        } else if (!length) {
            diagnostic = "零长度 match 已跳过。";
            auto step = text.mid(next, 1).toUtf8().size();
            result.styles.append(step, char(activeTone(grammar, result.state)));
            length = 1;
        }
        position = next + length;
    }
    if (result.styles.size() < bytes.size())
        result.styles.append(bytes.size() - result.styles.size(), char(activeTone(grammar, result.state)));
    return result;
}
} // namespace
std::shared_ptr<const Grammar> compile(const QJsonObject &object,
                                       const QHash<QString, QJsonObject> &embedded) {
    Compiler loader;
    if (embedded.size() > 16) {
        loader.fail("嵌入语法数量超过 16 个。");
        return loader.grammar;
    }
    std::function<QJsonValue(QJsonValue, QString)> rewrite = [&](QJsonValue value,
                                                                 QString scope) -> QJsonValue {
        if (value.isArray()) {
            QJsonArray result;
            for (auto child : value.toArray())
                result.append(rewrite(child, scope));
            return result;
        }
        if (!value.isObject())
            return value;
        auto result = value.toObject();
        for (auto it = result.begin(); it != result.end(); ++it)
            it.value() = rewrite(it.value(), scope);
        if (result.contains("include")) {
            auto ref = result["include"].toString();
            if (ref.startsWith('#')) {
                if (!scope.isEmpty())
                    result["include"] = "#" + scope + "." + ref.mid(1);
            } else {
                auto source = ref.section('#', 0, 0);
                if (embedded.contains(source))
                    result["include"] =
                        "#" + source + "." + (ref.contains('#') ? ref.section('#', 1) : "$root");
            }
        }
        return result;
    };
    auto main = rewrite(object, {}).toObject();
    loader.repository = main["repository"].toObject();
    for (auto it = embedded.begin(); it != embedded.end(); ++it) {
        if (!QRegularExpression("^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$").match(it.key()).hasMatch()) {
            loader.fail("无效嵌入语法 scope：" + it.key());
            return loader.grammar;
        }
        auto doc = rewrite(it.value(), it.key()).toObject();
        auto repository = doc["repository"].toObject();
        repository["$root"] = QJsonObject{{"patterns", doc["patterns"]}};
        for (auto rule = repository.begin(); rule != repository.end(); ++rule) {
            auto key = it.key() + "." + rule.key();
            if (loader.repository.contains(key))
                loader.fail("嵌入语法规则名称冲突：" + key);
            loader.repository[key] = rule.value();
        }
    }
    if (loader.grammar->error.isEmpty())
        loader.grammar->roots = loader.patterns(main["patterns"].toArray(), 0);
    return loader.grammar;
}
Styled parse(std::shared_ptr<const Grammar> grammar, QByteArray bytes,
             std::shared_ptr<const Document> previous, int requestedStart, int requestedEnd,
             std::shared_ptr<std::atomic_bool> cancel) {
    Styled result;
    auto doc = std::make_shared<Document>();
    doc->bytes = bytes.size();
    QElapsedTimer budget;
    budget.start();
    auto lines = bytes.split('\n');
    for (int i = 0; i + 1 < lines.size(); ++i)
        lines[i].append('\n');
    if (lines.size() > 200000) {
        doc->diagnostic = "文件行数超过自定义语法着色上限，已保留纯文本。";
        result.start = 0;
        result.styles = QByteArray(bytes.size(), 0);
        result.document = doc;
        return result;
    }
    int prefix = 0;
    if (previous)
        while (prefix < lines.size() && prefix < previous->lines.size() && previous->lines[prefix].valid &&
               lines[prefix] == previous->lines[prefix].text)
            ++prefix;
    int suffix = 0;
    if (previous)
        while (suffix < lines.size() - prefix && suffix < previous->lines.size() - prefix &&
               previous->lines[previous->lines.size() - 1 - suffix].valid &&
               lines[lines.size() - 1 - suffix] == previous->lines[previous->lines.size() - 1 - suffix].text)
            ++suffix;
    for (int i = 0; i < prefix; ++i)
        doc->lines << previous->lines[i];
    QList<int> state = prefix ? doc->lines.last().state : QList<int>{};
    int changedStart = 0;
    for (int i = 0; i < prefix; ++i)
        changedStart += lines[i].size();
    int changedEnd = changedStart;
    for (int i = prefix; i < lines.size(); ++i) {
        if (cancel->load()) {
            result.canceled = true;
            return result;
        }
        if (previous && i >= lines.size() - suffix) {
            int old = i - lines.size() + previous->lines.size();
            auto oldState = old ? previous->lines[old - 1].state : QList<int>{};
            if (state == oldState) {
                for (int n = old; n < previous->lines.size(); ++n)
                    doc->lines << previous->lines[n];
                break;
            }
        }
        auto styled = styleLine(*grammar, lines[i], state, doc->diagnostic, cancel, budget);
        state = styled.state;
        doc->lines << styled;
        ++doc->parsedLines;
        changedEnd += lines[i].size();
        if (!styled.valid) {
            doc->moreWork = budget.elapsed() > 200 && i > prefix;
            for (int n = i + 1; n < lines.size(); ++n) {
                doc->lines << Line{lines[n], QByteArray(lines[n].size(), 0), state, false};
                changedEnd += lines[n].size();
            }
            break;
        }
    }
    if (cancel->load()) {
        result.canceled = true;
        return result;
    }
    result.start = qBound(0, qMin(changedStart, requestedStart), bytes.size());
    int end = qBound(result.start, qMax(changedEnd, requestedEnd), bytes.size());
    int offset = 0;
    for (const auto &line : doc->lines) {
        int from = qMax(0, result.start - offset);
        int to = qMin(line.styles.size(), end - offset);
        if (to > from)
            result.styles += line.styles.mid(from, to - from);
        offset += line.text.size();
        if (offset >= end)
            break;
    }
    result.document = doc;
    return result;
}
} // namespace syntax
