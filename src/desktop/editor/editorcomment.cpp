// SPDX-License-Identifier: GPL-3.0-only
#include "editor.h"
#include "languageregistry.h"

namespace {
struct Syntax {
    QByteArray prefix, suffix;
};

Syntax syntaxFor(const QString &path, QsciScintilla *view, int line) {
    const auto language = languages::registry().match(path);
    auto lexer = language.lexer;
    if (language.id == "vue") {
        // Locate the enclosing SFC section, keeping the section tags themselves in markup.
        static const QRegularExpression section(R"(^\s*<(/?)(script|style|template)\b)", QRegularExpression::CaseInsensitiveOption);
        lexer = "html";
        for (int i = line; i >= 0; --i) {
            const auto match = section.match(view->text(i));
            if (!match.hasMatch()) continue;
            if (i != line && match.captured(1).isEmpty()) {
                const auto tag = match.captured(2).toLower();
                if (tag == "script") lexer = "javascript";
                if (tag == "style") lexer = "css";
            }
            break;
        }
    }
    if (lexer == "cpp" || lexer == "javascript" || lexer == "java") return {"//", {}};
    if (lexer == "python" || lexer == "bash" || lexer == "yaml" || lexer == "cmake") return {"#", {}};
    if (lexer == "sql") return {"--", {}};
    if (lexer == "css") return {"/*", "*/"};
    if (lexer == "html" || lexer == "xml" || lexer == "markdown") return {"<!--", "-->"};
    return {};
}
} // namespace

void Editor::toggleComment() {
    if (code->isReadOnly() || code->SendScintilla(QsciScintilla::SCI_GETSELECTIONS) != 1) return;
    int anchor = code->SendScintilla(QsciScintilla::SCI_GETANCHOR);
    int caret = code->SendScintilla(QsciScintilla::SCI_GETCURRENTPOS);
    const int first = code->SendScintilla(QsciScintilla::SCI_LINEFROMPOSITION, qMin(anchor, caret));
    int last = code->SendScintilla(QsciScintilla::SCI_LINEFROMPOSITION, qMax(anchor, caret));
    if (last > first && code->positionFromLineIndex(last, 0) == qMax(anchor, caret)) --last;
    const auto syntax = syntaxFor(languagePath, code, first);
    if (syntax.prefix.isEmpty()) return;

    // Use byte positions throughout, so non-ASCII text and selection direction survive edits.
    struct Row { int start, indent; QByteArray text; };
    QList<Row> rows;
    QByteArray common;
    bool uncomment = true;
    for (int n = first; n <= last; ++n) {
        auto text = code->text(n).toUtf8();
        while (text.endsWith('\n') || text.endsWith('\r')) text.chop(1);
        int indent = 0;
        while (indent < text.size() && (text[indent] == ' ' || text[indent] == '\t')) ++indent;
        if (indent == text.size() && first != last) continue;
        if (rows.isEmpty()) common = text.left(indent);
        else {
            int i = 0;
            while (i < common.size() && i < indent && common[i] == text[i]) ++i;
            common.truncate(i);
        }
        const auto body = text.trimmed();
        uncomment &= body.startsWith(syntax.prefix) &&
                     (syntax.suffix.isEmpty() || (body.endsWith(syntax.suffix) &&
                      body.size() >= syntax.prefix.size() + syntax.suffix.size()));
        rows.append({code->positionFromLineIndex(n, 0), indent, text});
    }
    if (rows.isEmpty()) return;
    // Avoid nested block comments that would end before the selected text.
    if (!uncomment && !syntax.suffix.isEmpty())
        for (const auto &row : rows)
            if (row.text.contains(syntax.suffix)) return;

    const bool singleCaret = anchor == caret;
    auto edit = [&](int pos, int remove, const QByteArray &insert, bool suffix = false) {
        auto adjust = [&](int &point) {
            if (point > pos || (point == pos && singleCaret && !suffix))
                point = qMax(pos, point - remove) + insert.size();
        };
        adjust(anchor);
        adjust(caret);
        if (remove) code->SendScintilla(QsciScintilla::SCI_DELETERANGE, pos, remove);
        if (!insert.isEmpty()) code->SendScintilla(QsciScintilla::SCI_INSERTTEXT, pos, insert.constData());
    };
    code->beginUndoAction();
    for (auto it = rows.crbegin(); it != rows.crend(); ++it) {
        const auto &row = *it;
        if (uncomment) {
            const int begin = row.indent + syntax.prefix.size();
            int end = row.text.size();
            if (!syntax.suffix.isEmpty()) {
                end = row.indent + row.text.trimmed().size() - syntax.suffix.size();
                const int space = end > begin && row.text[end - 1] == ' ';
                edit(row.start + end - space, syntax.suffix.size() + space, {});
                end -= space;
            }
            const int space = begin < end && row.text[begin] == ' ';
            edit(row.start + row.indent, syntax.prefix.size() + space, {});
        } else {
            if (!syntax.suffix.isEmpty()) edit(row.start + row.text.size(), 0, " " + syntax.suffix, true);
            edit(row.start + common.size(), 0, syntax.prefix + " ");
        }
    }
    code->SendScintilla(QsciScintilla::SCI_SETSEL, anchor, caret);
    code->endUndoAction();
}
