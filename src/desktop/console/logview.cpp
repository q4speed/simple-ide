// SPDX-License-Identifier: GPL-3.0-only
#include "logview.h"
#include "common/theme.h"
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSyntaxHighlighter>
namespace {
struct Link {
    int start, length;
    QUrl url;
};
QList<Link> links(const QString &text) {
    static const QRegularExpression pattern(R"(https?://[^\s<>"'\x00-\x20\x7f]+)",
                                            QRegularExpression::CaseInsensitiveOption);
    QList<Link> found;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        auto value = match.captured();
        while (!value.isEmpty()) {
            const auto last = value.back();
            bool punctuation = QStringLiteral(".,;:!?。，；：！？").contains(last);
            for (auto pair : {qMakePair('(', ')'), qMakePair('[', ']'), qMakePair('{', '}')})
                if (last == pair.second && value.count(pair.second) > value.count(pair.first))
                    punctuation = true;
            if (!punctuation)
                break;
            value.chop(1);
        }
        QUrl url(value, QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty() &&
            (url.scheme().compare("http", Qt::CaseInsensitive) == 0 ||
             url.scheme().compare("https", Qt::CaseInsensitive) == 0))
            found << Link{int(match.capturedStart()), int(value.size()), url};
    }
    return found;
}
class LinkHighlighter : public QSyntaxHighlighter {
  public:
    explicit LinkHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {}
    void highlightBlock(const QString &text) override {
        QTextCharFormat format;
        format.setForeground(QColor(theme::accent));
        format.setFontUnderline(true);
        for (const auto &link : links(text))
            setFormat(link.start, link.length, format);
    }
};
} // namespace
LogView::LogView(QWidget *parent) : QPlainTextEdit(parent) {
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    new LinkHighlighter(document());
    linkActivated = [](const QUrl &url) { QDesktopServices::openUrl(url); };
}
QUrl LogView::urlAt(QPoint point) const {
    const auto cursor = cursorForPosition(point);
    const auto position = cursor.positionInBlock();
    // cursorForPosition clamps to the nearest line; blank space below the text is not a link.
    const auto rect = cursorRect(cursor);
    if (point.y() < rect.top() || point.y() > rect.bottom())
        return {};
    for (const auto &link : links(cursor.block().text()))
        if (position >= link.start && position < link.start + link.length)
            return link.url;
    return {};
}
void LogView::mousePressEvent(QMouseEvent *event) {
    pressedPosition = event->position().toPoint();
    pressedUrl = event->button() == Qt::LeftButton ? urlAt(pressedPosition) : QUrl{};
    QPlainTextEdit::mousePressEvent(event);
}
void LogView::mouseMoveEvent(QMouseEvent *event) {
    const auto url = urlAt(event->position().toPoint());
    viewport()->setCursor(url.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
    setToolTip(url.toDisplayString());
    QPlainTextEdit::mouseMoveEvent(event);
}
void LogView::mouseReleaseEvent(QMouseEvent *event) {
    const auto url = urlAt(event->position().toPoint());
    const bool activate = event->button() == Qt::LeftButton && !pressedUrl.isEmpty() && url == pressedUrl &&
                          (event->position().toPoint() - pressedPosition).manhattanLength() <
                              QApplication::startDragDistance() &&
                          !textCursor().hasSelection() && !(event->modifiers() & Qt::ShiftModifier);
    pressedUrl.clear();
    QPlainTextEdit::mouseReleaseEvent(event);
    if (activate && linkActivated)
        linkActivated(url);
}
void LogView::mouseDoubleClickEvent(QMouseEvent *event) {
    pressedUrl.clear();
    QPlainTextEdit::mouseDoubleClickEvent(event);
    if (urlAt(event->position().toPoint()).isEmpty() && lineClicked)
        lineClicked(cursorForPosition(event->position().toPoint()).block().text());
}
void LogView::leaveEvent(QEvent *event) {
    viewport()->setCursor(Qt::IBeamCursor);
    setToolTip({});
    QPlainTextEdit::leaveEvent(event);
}

ProcessLogView::ProcessLogView(QWidget *parent) : LogView(parent) {
    setUndoRedoEnabled(false);
    setAcceptDrops(false);
    setObjectName("processOutput");
    setAccessibleName("进程输出与输入");
    setToolTip("在输出末尾输入，按 Enter 发送给程序");
}
void ProcessLogView::prepareInput() {
    auto cursor = textCursor();
    if (cursor.selectionStart() < inputStart) {
        cursor.movePosition(QTextCursor::End);
        setTextCursor(cursor);
    }
}
void ProcessLogView::appendOutput(const QString &text) {
    if (text.isEmpty())
        return;
    const auto old = textCursor();
    const bool editing = old.selectionStart() >= inputStart;
    const int position = old.position() - inputStart, anchor = old.anchor() - inputStart;
    const int scroll = verticalScrollBar()->value();
    const bool tail = scroll >= verticalScrollBar()->maximum() - 2;
    QTextCursor pending(document());
    pending.setPosition(inputStart);
    pending.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    const auto draft = pending.selectedText().replace(QChar::ParagraphSeparator, '\n');
    pending.removeSelectedText();
    pending.insertText(text);
    constexpr int limit = 2 * 1024 * 1024;
    if (document()->characterCount() > limit) {
        QTextCursor trim(document());
        trim.setPosition(0);
        trim.setPosition(document()->characterCount() - limit, QTextCursor::KeepAnchor);
        trim.removeSelectedText();
    }
    if (document()->blockCount() > 6000) {
        QTextCursor trim(document());
        trim.setPosition(0);
        trim.setPosition(document()->findBlockByNumber(document()->blockCount() - 6000).position(),
                         QTextCursor::KeepAnchor);
        trim.removeSelectedText();
    }
    pending.movePosition(QTextCursor::End);
    inputStart = pending.position();
    pending.insertText(draft);
    inputStart = document()->characterCount() - 1 - draft.size();
    if (editing) {
        QTextCursor restored(document());
        restored.setPosition(inputStart + qBound(0, anchor, int(draft.size())));
        restored.setPosition(inputStart + qBound(0, position, int(draft.size())), QTextCursor::KeepAnchor);
        setTextCursor(restored);
    } else
        setTextCursor(old);
    verticalScrollBar()->setValue(tail ? verticalScrollBar()->maximum() : scroll);
}
void ProcessLogView::finishInput() {
    accepting = false;
    setReadOnly(true);
    setToolTip({});
}
void ProcessLogView::clearOutput() {
    clear();
    inputStart = 0;
}
void ProcessLogView::keyPressEvent(QKeyEvent *event) {
    if (!accepting) {
        LogView::keyPressEvent(event);
        return;
    }
    if (event->matches(QKeySequence::Copy) || event->matches(QKeySequence::SelectAll)) {
        LogView::keyPressEvent(event);
        return;
    }
    if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo))
        return;
    if (event->matches(QKeySequence::Cut)) {
        copy();
        if (textCursor().selectionStart() >= inputStart) {
            auto cursor = textCursor();
            cursor.removeSelectedText();
            setTextCursor(cursor);
        }
        return;
    }
    if (event->matches(QKeySequence::Paste)) {
        paste();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        QTextCursor cursor(document());
        cursor.setPosition(inputStart);
        cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        auto input = cursor.selectedText().replace(QChar::ParagraphSeparator, '\n');
        cursor.clearSelection();
        cursor.insertText("\n");
        setTextCursor(cursor);
        inputStart = cursor.position();
        if (inputSubmitted)
            inputSubmitted(input);
        return;
    }
    if (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) {
        prepareInput();
        auto cursor = textCursor();
        if (!cursor.hasSelection()) {
            const bool backward = event->key() == Qt::Key_Backspace;
            const bool word = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
            const int origin = cursor.position();
            cursor.movePosition(backward ? (word ? QTextCursor::PreviousWord : QTextCursor::PreviousCharacter)
                                         : (word ? QTextCursor::NextWord : QTextCursor::NextCharacter));
            const int target = qMax(inputStart, cursor.position());
            cursor.setPosition(origin);
            cursor.setPosition(target, QTextCursor::KeepAnchor);
        }
        cursor.removeSelectedText();
        setTextCursor(cursor);
        return;
    }
    if (event->key() == Qt::Key_Tab || !event->text().isEmpty())
        prepareInput();
    LogView::keyPressEvent(event);
}
void ProcessLogView::inputMethodEvent(QInputMethodEvent *event) {
    if (!accepting)
        return;
    prepareInput();
    // IME replacement must never reach into previously emitted output.
    if (textCursor().position() + event->replacementStart() < inputStart)
        return;
    LogView::inputMethodEvent(event);
}
void ProcessLogView::insertFromMimeData(const QMimeData *source) {
    if (!accepting || !source->hasText())
        return;
    prepareInput();
    auto cursor = textCursor();
    cursor.insertText(source->text().left(65536));
    setTextCursor(cursor);
}
void ProcessLogView::contextMenuEvent(QContextMenuEvent *event) {
    QMenu menu(this);
    auto copyAction = menu.addAction("Copy", this, &QPlainTextEdit::copy);
    copyAction->setEnabled(textCursor().hasSelection());
    auto pasteAction = menu.addAction("Paste", this, &QPlainTextEdit::paste);
    pasteAction->setEnabled(accepting);
    menu.addAction("Select All", this, &QPlainTextEdit::selectAll);
    menu.exec(event->globalPos());
}
