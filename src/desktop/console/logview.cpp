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
#include <QTextBlock>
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
void LogView::setPaused(bool state) {
    paused = state;
    if (!paused) verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void LogView::appendDebug(const QString &text) {
    const int scroll = verticalScrollBar()->value();
    const bool follow = !paused && scroll >= verticalScrollBar()->maximum() - 2;
    const int previous = blockCount();
    appendPlainText(text);
    refreshLines(maximumBlockCount() && blockCount() >= maximumBlockCount() ? 0 : previous - 1);
    verticalScrollBar()->setValue(follow ? verticalScrollBar()->maximum() : scroll);
}

void LogView::setFilter(int level, QString text, bool collapse) {
    severity = level;
    keyword = std::move(text);
    fold = collapse;
    refreshLines();
}

void LogView::refreshLines(int from) {
    const bool filtering = severity || !keyword.isEmpty();
    if (!filtering && !fold && totals.isEmpty()) return;
    static const QRegularExpression error(
        R"(\b(?:err(?:or)?|fatal|panic|critical|traceback)\b|\b\w*Exception\b|\b[a-z]+Error\b|错误|异常)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression warning(R"(\bwarn(?:ing)?\b|警告)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression frame(
        R"(^\s*(?:at\s+\S+|File "[^"]+", line \d+|\.{3} \d+ more|#\d+\s+0x[0-9a-fA-F]+))");
    // Keep prefix counts so a streaming update only scans changed blocks.
    if (from > totals.size()) from = 0;
    totals.resize(from);
    Totals count = from ? totals.last() : Totals{};
    auto first = document()->findBlockByNumber(from);
    for (auto block = first; block.isValid(); block = block.next()) {
        const QString line = block.text();
        const bool match = (!severity || (severity == 1 ? error : warning).match(line).hasMatch()) &&
                           line.contains(keyword, Qt::CaseInsensitive);
        const bool collapsed = fold && match && keyword.isEmpty() && frame.match(line).hasMatch();
        const bool input = !isReadOnly() && block == document()->lastBlock();
        const bool visible = input || (match && !collapsed);
        if (collapsed && !input) ++count.frames;
        if (match && !collapsed && !line.isEmpty()) ++count.matches;
        if (filtering || fold) totals.append(count);
        if (block.isVisible() == visible) continue;
        block.setVisible(visible);
        block.setLineCount(visible ? 1 : 0);
    }
    if (filterStatus) filterStatus(count.frames, filtering && !count.matches);
    if (first.isValid())
        document()->markContentsDirty(first.position(), document()->characterCount() - first.position());
    viewport()->update();
}

void LogView::findVisible(const QString &text, bool backwards) {
    if (text.isEmpty()) return;
    auto flags = backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags{};
    auto cursor = textCursor();
    for (int pass = 0; pass < 2; ++pass) {
        while (!(cursor = document()->find(text, cursor, flags)).isNull()) {
            if (cursor.block().isVisible()) {
                setTextCursor(cursor);
                return;
            }
            cursor.movePosition(backwards ? QTextCursor::StartOfBlock : QTextCursor::EndOfBlock);
        }
        cursor = QTextCursor(document());
        if (backwards) cursor.movePosition(QTextCursor::End);
    }
}

QString LogView::visibleSelection() const {
    const auto cursor = textCursor();
    if (totals.isEmpty()) return cursor.selectedText().replace(QChar::ParagraphSeparator, '\n');
    const int start = cursor.selectionStart(), end = cursor.selectionEnd();
    QString result;
    for (auto block = document()->findBlock(start); block.isValid() && block.position() < end; block = block.next()) {
        if (!block.isVisible()) continue;
        const int left = qMax(start - block.position(), 0);
        result += block.text().mid(left, end - block.position() - left);
        if (block.position() + block.length() <= end) result += '\n';
    }
    return result;
}

QMimeData *LogView::createMimeDataFromSelection() const {
    auto data = new QMimeData;
    data->setText(visibleSelection());
    return data;
}

void LogView::contextMenuEvent(QContextMenuEvent *event) {
    showLogMenu(createStandardContextMenu(event->pos()), event);
}

void LogView::showLogMenu(QMenu *menu, QContextMenuEvent *event) {
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (openJson) {
        // Freeze the output before more process data can move the cursor or trim the log.
        auto cursor = textCursor();
        const bool selected = cursor.hasSelection();
        if (!selected && event->reason() == QContextMenuEvent::Mouse)
            cursor = cursorForPosition(event->pos());
        const auto text = selected ? visibleSelection() :
                          cursor.block().isVisible() ? cursor.block().text() : QString{};
        menu->addSeparator();
        auto action = menu->addAction(selected ? "在 JSON 查看器中打开选中内容" : "在 JSON 查看器中打开当前行",
                                      this, [open = openJson, text] { open(text); });
        action->setObjectName("openLogJson");
        action->setToolTip("将输出复制到独立 JSON 标签页，保留原始日志");
        action->setEnabled(!text.trimmed().isEmpty());
    }
    menu->popup(event->globalPos());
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
    const bool tail = !paused && scroll >= verticalScrollBar()->maximum() - 2;
    QTextCursor pending(document());
    pending.setPosition(inputStart);
    pending.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    const auto draft = pending.selectedText().replace(QChar::ParagraphSeparator, '\n');
    const int firstChanged = pending.blockNumber();
    pending.removeSelectedText();
    pending.insertText(text);
    constexpr int limit = 2 * 1024 * 1024;
    const bool trimmed = document()->characterCount() > limit || document()->blockCount() > 6000;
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
    refreshLines(trimmed ? 0 : firstChanged);
    verticalScrollBar()->setValue(tail ? verticalScrollBar()->maximum() : scroll);
}
void ProcessLogView::finishInput() {
    accepting = false;
    setReadOnly(true);
    refreshLines();
    setToolTip({});
}
void ProcessLogView::clearOutput() {
    clear();
    inputStart = 0;
    refreshLines();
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
        refreshLines(qMax(0, cursor.blockNumber() - 1));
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
    auto menu = new QMenu(this);
    auto copyAction = menu->addAction("Copy", this, &QPlainTextEdit::copy);
    copyAction->setEnabled(textCursor().hasSelection());
    auto pasteAction = menu->addAction("Paste", this, &QPlainTextEdit::paste);
    pasteAction->setEnabled(accepting);
    menu->addAction("Select All", this, &QPlainTextEdit::selectAll);
    showLogMenu(menu, event);
}
