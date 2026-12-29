// SPDX-License-Identifier: GPL-3.0-only
#include "markdownpreview.h"
#include "markdownstyle.h"
#include "editorpresentation.h"
#include "common/theme.h"
#include <Qsci/qscilexercss.h>
#include <Qsci/qscilexerjson.h>
#include <Qsci/qscilexeryaml.h>
#include <Qsci/qsciscintilla.h>

namespace {
struct FenceState {
    QString delimiter;
    enum Kind { Prose, Opening, Content, Closing };
    Kind consume(QStringView line) {
        static const QRegularExpression marker(R"(^ {0,3}(?:> ?)*(`{3,}|~{3,})(.*)$)");
        auto match = marker.matchView(line);
        if (delimiter.isEmpty()) {
            if (!match.hasMatch()) return Prose;
            delimiter = match.captured(1);
            return Opening;
        }
        if (match.hasMatch() && match.capturedView(1).startsWith(delimiter) &&
            match.capturedView(2).trimmed().isEmpty()) {
            delimiter.clear();
            return Closing;
        }
        return Content;
    }
};
} // namespace

// Qt can treat <br> as an unclosed HTML element and discard all subsequent prose.
// Make it self-closing only in preview input, preserving code and source line numbers.
QString MarkdownPreview::normalizeBreaks(const QString &source) {
    if (!source.contains("<br", Qt::CaseInsensitive)) return source;
    static const QRegularExpression token(R"((`++)(?!`).*?(?<!`)\1(?!`)|\\.|(<br[ \t]*>))",
                                          QRegularExpression::CaseInsensitiveOption);
    FenceState fence;
    QString result;
    qsizetype start = 0;
    for (auto line : QStringView(source).tokenize(u'\n')) {
        if (fence.consume(line) != FenceState::Prose || !line.contains(u'<')) continue;
        auto matches = token.globalMatchView(line);
        while (matches.hasNext()) {
            auto hit = matches.next();
            if (!hit.hasCaptured(2)) continue;
            const auto offset = line.data() - source.constData();
            const auto pos = offset + hit.capturedStart();
            result += QStringView(source).mid(start, pos - start);
            result += "<br/>";
            start = offset + hit.capturedEnd();
        }
    }
    if (!start) return source;
    result += QStringView(source).mid(start);
    return result;
}

// Qt drops the separators between consecutive fences, even of the same language.
// Use source line counts only when they agree with the rendered fenced blocks.
void MarkdownPreview::indexFences(const QString &source) {
    fenceStarts.clear();
    QVector<int> positions;
    for (auto b = document()->begin(); b.isValid(); b = b.next())
        if (b.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) positions.append(b.position());
    if (positions.isEmpty()) return;

    int row = 0;
    FenceState fence;
    for (auto line : QStringView(source).tokenize(u'\n')) {
        switch (fence.consume(line)) {
        case FenceState::Opening:
            if (row < positions.size()) fenceStarts.insert(positions[row]);
            break;
        case FenceState::Content: ++row; break;
        default: break;
        }
    }
    if (row != positions.size()) fenceStarts.clear();
}

QString MarkdownPreview::CodeRange::text() const {
    QString result;
    for (auto row = first; row.isValid(); row = row.next()) {
        if (row != first) result += '\n';
        result += row.text();
        if (row == last) break;
    }
    return result;
}

namespace {
namespace syntaxColor = editorpresentation::syntaxColor;
void paintSpan(QTextCursor &cursor, int start, int end, const QColor &color) {
    if (end <= start) return;
    QTextCharFormat format;
    format.setForeground(color);
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.mergeCharFormat(format);
}

// The CSS lexer groups a whole declaration value into one style. Only split
// that span, leaving comments, quoted strings and property names untouched.
void cssValue(QTextCursor &cursor, int start, QStringView value) {
    static const QRegularExpression tokens(
        R"css(url\([^)]*\)|(?<hex>#(?:[a-f0-9]{8}|[a-f0-9]{6}|[a-f0-9]{4}|[a-f0-9]{3})\b)|)css"
        R"css((?<function>[a-z][\w-]*)(?=\()|(?<![\w-])(?<number>[+-]?(?:\d*\.)?\d+(?:e[+-]?\d+)?))css"
        R"css((?<unit>[a-z]+|%)?)css",
        QRegularExpression::CaseInsensitiveOption);
    auto matches = tokens.globalMatchView(value);
    while (matches.hasNext()) {
        const auto hit = matches.next();
        auto paint = [&](const char *name, const char *color) {
            if (hit.hasCaptured(name))
                paintSpan(cursor, start + hit.capturedStart(name), start + hit.capturedEnd(name), QColor(color));
        };
        paint("hex", syntaxColor::blue);
        paint("function", syntaxColor::gold);
        paint("number", syntaxColor::cyan);
        paint("unit", syntaxColor::green);
    }
}

void yamlStrings(QTextCursor &cursor, int start, QStringView value) {
    static const QRegularExpression quoted(
        R"yaml((?:^|[\s\[,])("(?:\\.|[^"\\\n])*"|'(?:''|[^'\n])*'))yaml");
    auto matches = quoted.globalMatchView(value);
    while (matches.hasNext()) {
        auto hit = matches.next();
        paintSpan(cursor, start + hit.capturedStart(1), start + hit.capturedEnd(1), QColor(syntaxColor::green));
    }
}
} // namespace

void MarkdownPreview::highlightCode() {
    // Reuse a single offscreen lexer buffer. Keep unusually large listings plain.
    std::unique_ptr<QsciScintilla> buffer;
    QString current;
    int budget = 128 * 1024;
    for (const auto &range : codeRanges) {
        auto language = range.first.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage)
                            .simplified().section(' ', 0, 0).toLower();
        if (language.isEmpty()) continue;
        int start = range.first.position();
        int length = range.last.position() + range.last.length() - 1 - start;
        if (length > budget || length == 0) continue;
        budget -= length;
        if (language == "c" || language == "c++") language = "cpp";
        if (language == "shell") language = "sh";
        if (language == "typescript") language = "ts";
        if (!buffer) {
            buffer = std::make_unique<QsciScintilla>();
            buffer->setUtf8(true);
        }
        if (current != language) {
            auto lexer = editorpresentation::builtinLexer(language, buffer.get());
            if (!lexer) continue;
            auto old = buffer->lexer();
            buffer->setLexer(lexer);
            delete old;
            editorpresentation::lexer(lexer, false);
            current = language;
        }
        const auto text = range.text();
        buffer->setText(text);
        const int bytes = buffer->length();
        buffer->SendScintilla(QsciScintilla::SCI_COLOURISE, 0, -1);
        QByteArray styled(2 * bytes + 2, '\0');
        buffer->SendScintilla(QsciScintilla::SCI_GETSTYLEDTEXT, 0, bytes, styled.data());
        // Scintilla interleaves UTF-8 bytes and styles. QTextCursor counts UTF-16 units.
        QTextCursor cursor(document());
        for (int i = 0; i < bytes;) {
            const auto style = static_cast<unsigned char>(styled[2 * i + 1]);
            int end = start;
            do {
                const auto byte = static_cast<unsigned char>(styled[2 * i]);
                if ((byte & 0xc0) != 0x80) end += byte >= 0xf0 ? 2 : 1;
                ++i;
            } while (i < bytes && static_cast<unsigned char>(styled[2 * i + 1]) == style);
            const auto token = QStringView(text).mid(start - range.first.position(), end - start);
            auto color = buffer->lexer()->color(style);
            if (current == "css" && style == QsciLexerCSS::Value)
                cssValue(cursor, start, token);
            else if (current == "css" && style == QsciLexerCSS::ClassSelector)
                color = QColor(syntaxColor::gold);
            else if (current == "yaml" && style == QsciLexerYAML::Default)
                yamlStrings(cursor, start, token);
            else if (current == "yaml" && style == QsciLexerYAML::Identifier)
                color = QColor(syntaxColor::orange);
            else if (current == "yaml" && (style == QsciLexerYAML::Number || style == QsciLexerYAML::Keyword))
                color = buffer->lexer()->defaultColor();
            else if (current == "json" && style == QsciLexerJSON::Property)
                color = buffer->lexer()->color(QsciLexerJSON::String);
            if (color != buffer->lexer()->defaultColor())
                paintSpan(cursor, start, end, color);
            start = end;
        }
    }
}

QToolButton *MarkdownPreview::copyButton(int index) {
    if (index < copyButtons.size()) return copyButtons[index];
    auto button = new QToolButton(viewport());
    button->setObjectName("copyMarkdownCode");
    button->setAccessibleName("复制代码");
    button->setToolTip("复制代码");
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoRaise(true);
    button->setFixedSize(20, 20);
    button->setIconSize({14, 14});
    button->setIcon(QIcon(":/icons/actions/files.svg"));
    button->setStyleSheet("QToolButton { padding: 0; }");
    connect(button, &QToolButton::clicked, this, [this, button] {
        const int index = button->property("range").toInt();
        if (index < 0 || index >= codeRanges.size()) return;
        QApplication::clipboard()->setText(codeRanges[index].text());
        QToolTip::showText(button->mapToGlobal(button->rect().bottomLeft()), "已复制", button);
    });
    copyButtons.append(button);
    return button;
}

void MarkdownPreview::paintEvent(QPaintEvent *event) {
    // A single backdrop spans all line gaps. Native text selection stays above it.
    int used = 0;
    if (!codeRanges.isEmpty()) {
        auto layout = document()->documentLayout();
        const auto margins = document()->rootFrame()->frameFormat();
        const int x = horizontalScrollBar()->value(), y = verticalScrollBar()->value();
        const auto width = document()->size().width() - margins.leftMargin() - margins.rightMargin();
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(theme::markdown::codeBackground));
        for (int i = 0; i < codeRanges.size(); ++i) {
            const auto &range = codeRanges[i];
            auto top = layout->blockBoundingRect(range.first).top() - y - markdownstyle::codeTop;
            if (top >= viewport()->height()) break;
            auto bottom = layout->blockBoundingRect(range.last).bottom() - y + markdownstyle::codeInset;
            if (bottom < 0) continue;
            QRectF box(margins.leftMargin() - x, top, width, bottom - top);
            painter.drawRoundedRect(box, markdownstyle::codeRadius, markdownstyle::codeRadius);
            if (top >= -20) {
                auto button = copyButton(used++);
                button->setProperty("range", i);
                button->move(qRound(box.left()) + 1, qRound(top) + 1);
                button->show();
            }
        }
    }
    for (int i = used; i < copyButtons.size(); ++i) copyButtons[i]->hide();
    QTextBrowser::paintEvent(event);
}
