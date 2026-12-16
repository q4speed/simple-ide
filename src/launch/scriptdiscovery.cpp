// SPDX-License-Identifier: GPL-3.0-only
#include "launchtypes.h"
namespace launches {
namespace {
bool shell(QString name) { return QStringList{"sh", "bash", "zsh", "dash", "ksh", "fish"}.contains(name); }
bool python(QString name) {
    static QRegularExpression pattern("^python(?:[0-9]+(?:\\.[0-9]+)*)?(?:\\.exe)?$");
    return pattern.match(name).hasMatch();
}
struct Token {
    QString text;
    int start, end, column;
    bool literal = false;
};
QList<Token> tokens(const QString &source, processes::Cancellation cancel) {
    QList<Token> out;
    int column = 0;
    for (int i = 0; i < source.size();) {
        if ((cancel && cancel->load()) || out.size() > 200000)
            return {};
        QChar ch = source[i];
        if (ch == '\n') {
            ++i;
            column = 0;
            continue;
        }
        if (ch.isSpace() || ch == QChar(0xfeff)) {
            ++i;
            ++column;
            continue;
        }
        if (ch == '#') {
            while (i < source.size() && source[i] != '\n') {
                ++i;
                ++column;
            }
            continue;
        }
        if (ch == '\\' && i + 1 < source.size() && source[i + 1] == '\n') {
            i += 2;
            column = 0;
            continue;
        }
        int start = i, col = column;
        QString prefix;
        if (ch.isLetter() || ch == '_') {
            while (i < source.size() && (source[i].isLetterOrNumber() || source[i] == '_')) {
                ++i;
                ++column;
            }
            auto word = source.mid(start, i - start);
            if (i < source.size() && (source[i] == '\'' || source[i] == '"') &&
                QRegularExpression("^[rRuUbBfF]{1,2}$").match(word).hasMatch())
                prefix = word;
            else {
                out.append({word, start, i, col, false});
                continue;
            }
        }
        ch = source[i];
        if (ch == '\'' || ch == '"') {
            bool triple = source.mid(i, 3) == QString(3, ch);
            int width = triple ? 3 : 1;
            i += width;
            column += width;
            int body = i;
            bool ended = false;
            while (i < source.size()) {
                if (cancel && cancel->load())
                    return {};
                if (source.mid(i, width) == QString(width, ch)) {
                    ended = true;
                    break;
                }
                if (source[i] == '\\' && i + 1 < source.size()) {
                    if (source[i + 1] == '\n')
                        column = 0;
                    else
                        column += 2;
                    i += 2;
                    continue;
                }
                if (source[i] == '\n') {
                    if (!triple)
                        break;
                    column = 0;
                } else
                    ++column;
                ++i;
            }
            auto value = source.mid(body, i - body);
            if (ended) {
                i += width;
                column += width;
            }
            bool literal = ended && !triple && !prefix.contains('f', Qt::CaseInsensitive) &&
                           !prefix.contains('b', Qt::CaseInsensitive);
            out.append({literal ? value : QString{}, start, i, col, literal});
            continue;
        }
        QString symbol(ch);
        ++i;
        ++column;
        if (ch == '=' && i < source.size() && source[i] == '=') {
            symbol += "=";
            ++i;
            ++column;
        }
        out.append({symbol, start, i, col, false});
    }
    return out;
}
} // namespace
ScriptHeader scriptHeader(const QString &file, const QString &text) {
    ScriptHeader result;
    auto suffix = QFileInfo(file).suffix().toLower();
    if (suffix == "py" || suffix == "pyw")
        result.type = "builtin.python";
    else if (shell(suffix))
        result.type = "builtin.shell";
    auto line = text.section('\n', 0, 0);
    if (line.startsWith(QChar(0xfeff)))
        line.remove(0, 1);
    if (!line.startsWith("#!"))
        return result;
    if (line.size() >= 4096) {
        result.error = "Shebang 超过 4 Ki 字符，请明确指定 Interpreter。";
        return result;
    }
    auto parts = QProcess::splitCommand(line.mid(2).trimmed());
    if (!parts.isEmpty() && QFileInfo(parts.first()).fileName() == "env") {
        parts.removeFirst();
        if (!parts.isEmpty() && parts.first() == "-S")
            parts.removeFirst();
    }
    if (parts.isEmpty() || parts.first().startsWith('-') || parts.first().contains('=')) {
        result.error = "无法解析 shebang，请在运行配置中指定 Interpreter。";
        return result;
    }
    auto name = QFileInfo(parts.first()).fileName().toLower();
    auto type = shell(name) ? QString("builtin.shell") : python(name) ? QString("builtin.python") : QString{};
    if (type.isEmpty()) {
        result.error = "不支持该 shebang 解释器，请在运行配置中明确指定 Interpreter。";
        return result;
    }
    result.type = type;
    result.command = parts;
    return result;
}
Config currentFileConfig(const QString &file, const QString &firstLine) {
    if (file.isEmpty())
        return {};
    Config config;
    config.name = QFileInfo(file).fileName();
    config.id = "current-file:" +
                QString(QCryptographicHash::hash(file.toUtf8(), QCryptographicHash::Sha256).toHex());
    config.type = scriptHeader(file, firstLine).type;
    if (config.type == "builtin.python")
        config.options = {{"interpreter", "auto"}, {"targetKind", "script"}, {"target", file}};
    else if (config.type == "builtin.shell")
        config.options = {{"interpreter", "auto"}, {"script", file}};
    else if (QFileInfo(file).isExecutable()) {
        config.type = "builtin.executable";
        config.options = {{"program", file}, {"adapter", "lldb-dap"}};
    }
    return config;
}

Discovery scriptEntries(const QString &file, const QString &text, processes::Cancellation cancel) {
    Discovery result;
    if (text.isEmpty() || text.size() > 1024 * 1024 || (cancel && cancel->load()))
        return result;
    auto header = scriptHeader(file, text);
    if (header.type.isEmpty())
        return result;
    int start = 0, end = qMax(1, int(text.indexOf('\n')));
    if (end > text.size())
        end = text.size();
    if (header.type == "builtin.python") {
        auto stream = tokens(text, cancel);
        for (int i = 0; i < stream.size(); ++i) {
            if (stream[i].literal || stream[i].text != "if" || stream[i].column != 0)
                continue;
            QList<Token> condition;
            int j = i + 1;
            for (; j < stream.size() && j < i + 24; ++j) {
                if (stream[j].text == ":" && !stream[j].literal)
                    break;
                if (stream[j].text != "(" && stream[j].text != ")")
                    condition << stream[j];
            }
            if (j >= stream.size() || stream[j].text != ":" || condition.size() != 3)
                continue;
            auto name = [](const Token &t) { return !t.literal && t.text == "__name__"; };
            auto main = [](const Token &t) { return t.literal && t.text == "__main__"; };
            if (!condition[1].literal && condition[1].text == "==" &&
                ((name(condition[0]) && main(condition[2])) || (main(condition[0]) && name(condition[2])))) {
                start = stream[i].start;
                end = stream[j].end;
                break;
            }
        }
    }
    if (cancel && cancel->load())
        return {};
    const auto options = currentFileConfig(file, text).options;
    result.entries.append(
        {"file", QFileInfo(file).fileName(), header.type, file, start, end, int(text.left(start).count('\n')),
         options, header.type == "builtin.python",
         header.type == "builtin.python" ? "使用所选 Python 解释器和 debugpy 调试整个脚本。" : ""});
    return result;
}
} // namespace launches
