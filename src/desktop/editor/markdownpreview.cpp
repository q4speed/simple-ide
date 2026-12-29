// SPDX-License-Identifier: GPL-3.0-only
#include "common/horizontalscroll.h"
#include "markdownpreview.h"
#include "markdownstyle.h"
namespace {
bool codeBlock(const QTextBlock &block) {
    auto format = block.blockFormat();
    return format.hasProperty(QTextFormat::BlockCodeFence) ||
           format.hasProperty(QTextFormat::BlockCodeLanguage) || format.nonBreakableLines();
}
struct Run {
    int start, length;
    QTextCharFormat format;
};
void formatTables(QTextFrame *frame) {
    for (auto child : frame->childFrames()) {
        if (auto table = qobject_cast<QTextTable *>(child)) {
            auto format = table->format();
            format.setBorder(.75);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            format.setBorderBrush(QColor(theme::markdown::border));
            format.setBorderCollapse(true);
            format.setCellSpacing(0);
            format.setCellPadding(markdownstyle::cellPaddingY);
            format.setWidth(QTextLength(QTextLength::PercentageLength, 100));
            format.setColumnWidthConstraints({});
            format.setTopMargin(16);
            format.setBottomMargin(16);
            table->setFormat(format);
            for (int row = 0; row < table->rows(); ++row)
                for (int column = 0; column < table->columns(); ++column) {
                    auto cell = table->cellAt(row, column);
                    if (cell.row() != row || cell.column() != column)
                        continue;
                    auto style = cell.format().toTableCellFormat();
                    style.setTopPadding(markdownstyle::cellPaddingY);
                    style.setBottomPadding(markdownstyle::cellPaddingY);
                    style.setLeftPadding(markdownstyle::cellPaddingX);
                    style.setRightPadding(markdownstyle::cellPaddingX);
                    style.setBorder(.75);
                    style.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                    style.setBorderBrush(QColor(theme::markdown::border));
                    style.setBackground(
                        QColor(row < format.headerRowCount() ? theme::content : theme::canvas));
                    cell.setFormat(style);
                }
        }
        formatTables(child);
    }
}
} // namespace
MarkdownPreview::MarkdownPreview(QWidget *parent) : QTextBrowser(parent) {
    HorizontalScroll::install(this);
    setObjectName("markdownPreview");
    setFrameShape(QFrame::NoFrame);
    setReadOnly(true);
    setOpenLinks(false);
    document()->setUndoRedoEnabled(false);
    document()->setDocumentMargin(0);
    auto option = document()->defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDefaultTextOption(option);
    auto colors = palette();
    colors.setColor(QPalette::Base, QColor(theme::canvas));
    colors.setColor(QPalette::Text, QColor(theme::markdown::text));
    colors.setColor(QPalette::Link, QColor(theme::accent));
    setPalette(colors);
    applyFont();
    connect(this, &QTextBrowser::anchorClicked, this, [this](QUrl url) {
        if (url.toString().startsWith('#')) {
            scrollToAnchor(url.fragment());
            return;
        }
        auto resolved = document()->baseUrl().resolved(url);
        if (resolved.isLocalFile()) {
            if (openLocal)
                openLocal(resolved.toLocalFile());
        } else if (resolved.scheme() == "https" || resolved.scheme() == "http")
            QDesktopServices::openUrl(resolved);
    });
}
QVariant MarkdownPreview::loadResource(int type, const QUrl &name) {
    auto url = document()->baseUrl().resolved(name);
    if (type != QTextDocument::ImageResource || !url.isLocalFile())
        return {};
    QFileInfo file(url.toLocalFile());
    if (file.size() > 16 * 1024 * 1024)
        return {};
    QImageReader reader(file.filePath());
    auto size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > 40000000)
        return {};
    return reader.read();
}
void MarkdownPreview::applyFont() { document()->setDefaultFont(markdownstyle::bodyFont()); }
void MarkdownPreview::setMarkdown(const QString &source) {
    applyFont();
    QTextBrowser::setMarkdown(normalizeBreaks(source));
    indexFences(source);
    formatDocument();
    updatePageMargins();
}
void MarkdownPreview::setPlainText(const QString &text) {
    applyFont();
    QTextBrowser::setPlainText(text);
    fenceStarts.clear();
    formatDocument();
    updatePageMargins();
}
void MarkdownPreview::formatDocument() {
    auto doc = document();
    auto body = markdownstyle::bodyFont(), mono = markdownstyle::codeFont();
    qreal em = QFontMetricsF(body).height();
    qreal pixelSize = QFontInfo(body).pixelSize();
    codeRanges.clear();
    bool previousCode = false;
    QTextCursor edit(doc);
    edit.beginEditBlock();
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        auto format = block.blockFormat();
        int heading = format.headingLevel(), quote = format.intProperty(QTextFormat::BlockQuoteLevel);
        bool code = codeBlock(block);
        QTextCursor cursor(block);
        auto table = cursor.currentTable();
        QList<Run> runs;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            auto fragment = it.fragment();
            if (fragment.isValid())
                runs.append({fragment.position(), fragment.length(), fragment.charFormat()});
        }
        format.setTopMargin(0);
        format.setBottomMargin(table ? 0 : em * .8);
        format.setLineHeight(pixelSize *
                                 (table ? markdownstyle::tableHeight : markdownstyle::paragraphHeight) / 100,
                             QTextBlockFormat::FixedHeight);
        if (heading) {
            format.setTopMargin(block == doc->begin() ? 0
                                                      : em * (heading == 1   ? 1.5
                                                              : heading == 2 ? 1.6
                                                                             : 1.3));
            format.setBottomMargin(em * (heading == 1 ? .75 : heading == 2 ? .65 : .5));
            format.setLineHeight(heading == 1   ? 125
                                 : heading == 2 ? 130
                                                : 135,
                                 QTextBlockFormat::ProportionalHeight);
        } else if (code) {
            bool newRange = !previousCode || fenceStarts.contains(block.position()) ||
                block.previous().blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) !=
                    format.stringProperty(QTextFormat::BlockCodeLanguage);
            if (newRange)
                codeRanges.append({block, block});
            else
                codeRanges.last().last = block;
            format.setNonBreakableLines(true);
            format.setLineHeight(pixelSize * markdownstyle::codeHeight / 100, QTextBlockFormat::FixedHeight);
            format.setLeftMargin(markdownstyle::codeInset);
            format.setRightMargin(markdownstyle::codeInset);
            format.setTopMargin(newRange ? markdownstyle::codeTop + 8 +
                                              (previousCode ? markdownstyle::codeInset : 0) : 0);
            format.setBottomMargin(
                !block.next().isValid() || !codeBlock(block.next()) ? markdownstyle::codeInset + 8 : 0);
            format.clearBackground();
        } else if (block.textList())
            format.setBottomMargin(em * .25);
        if (quote) {
            format.setLeftMargin(14 * quote);
            format.setRightMargin(14);
        }
        cursor.setBlockFormat(format);
        for (const auto &run : runs) {
            auto style = run.format;
            bool inlineCode = style.fontFixedPitch();
            auto font = (code || inlineCode) ? mono : body;
            style.clearProperty(QTextFormat::FontSizeAdjustment);
            style.setFontFamilies(font.families());
            if (code) {
                style.setFontFixedPitch(true);
                style.setFontStyleHint(QFont::Monospace);
            }
            style.setFontPointSize(font.pointSizeF() *
                                   (heading ? markdownstyle::headings[qBound(1, heading, 6) - 1]
                                    : code  ? .95
                                            : 1));
            style.setForeground(QColor(heading ? theme::markdown::heading
                                       : quote ? theme::muted
                                               : theme::markdown::text));
            if (heading || (table && table->cellAt(cursor).row() < table->format().headerRowCount()))
                style.setFontWeight(QFont::DemiBold);
            if (inlineCode && !code)
                style.setBackground(QColor(theme::raised));
            if (style.isAnchor()) {
                style.setForeground(QColor(theme::accent));
                style.setFontUnderline(true);
            }
            cursor.setPosition(run.start);
            cursor.setPosition(run.start + run.length, QTextCursor::KeepAnchor);
            cursor.setCharFormat(style);
        }
        previousCode = code;
    }
    highlightCode();
    formatTables(doc->rootFrame());
    edit.endEditBlock();
}
void MarkdownPreview::updatePageMargins() {
    if (sizing)
        return;
    QScopedValueRollback<bool> guard(sizing, true);
    const bool narrow = viewport()->width() < markdownstyle::narrowWidth;
    const auto padding = narrow ? markdownstyle::narrowPadding : markdownstyle::pagePadding;
    const auto margin = narrow ? markdownstyle::narrowSidePadding : markdownstyle::sidePadding;
    auto frame = document()->rootFrame();
    auto format = frame->frameFormat();
    const auto top = codeBlock(document()->begin()) ? padding + markdownstyle::codeTop : padding;
    if (qAbs(format.leftMargin() - margin) < .1 && qAbs(format.topMargin() - top) < .1)
        return;
    format.setLeftMargin(margin);
    format.setRightMargin(margin);
    format.setTopMargin(top);
    format.setBottomMargin(padding);
    frame->setFrameFormat(format);
}
void MarkdownPreview::resizeEvent(QResizeEvent *event) {
    QTextBrowser::resizeEvent(event);
    updatePageMargins();
}

namespace previews {
MarkdownPane::MarkdownPane() {
    auto row = new QVBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(browser);
    browser->openLocal = [this](QString target) { if (openLocal) openLocal(target); };
    connect(browser->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (scrolled) scrolled();
    });
    connect(browser->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, [this] { geometryDirty = true; });
}

void MarkdownPane::applyFont() {
    browser->applyFont();
    browser->formatDocument();
    geometryDirty = true;
}

void MarkdownPane::render(const QString &path, const QString &text) {
    browser->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + "/"));
    if (text.size() > 1024 * 1024) {
        mapping.anchors.clear();
        blocks.clear();
        lines = 0;
        browser->setPlainText("文档较大，请使用编辑视图。预览支持 1 MiB 以内的文本。");
        return;
    }
    const int scroll = browser->verticalScrollBar()->value();
    browser->setMarkdown(text);
    browser->verticalScrollBar()->setValue(scroll);
    lines = 1 + text.count('\n');
    blocks = markdownSourceBlocks(text, browser->document());
    geometryDirty = true;
}

void MarkdownPane::rebuild() {
    if (!geometryDirty) return;
    geometryDirty = false;
    mapping.anchors.clear();
    mapping.anchors.append({0,0});
    auto document = browser->document();
    for (auto [line, position] : blocks) {
        auto block = document->findBlock(position);
        auto y = document->documentLayout()->blockBoundingRect(block).top();
        // Table cells can share a source line. Keep one anchor for the row.
        if (line <= mapping.anchors.last().x()) continue;
        if (y < mapping.anchors.last().y()) continue;
        mapping.anchors.append({double(line), y});
    }
    mapping.anchors.append({double(qMax(1,lines)), document->size().height()});
}

void MarkdownPane::scrollFromSource(double line) {
    if (!lines) return;
    rebuild();
    browser->verticalScrollBar()->setValue(qRound(mapping.map(line)));
}
std::optional<double> MarkdownPane::sourceLine() {
    if (!lines) return {};
    rebuild();
    return mapping.map(browser->verticalScrollBar()->value(), true);
}
} // namespace previews
