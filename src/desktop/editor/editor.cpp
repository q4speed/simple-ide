#include "changeoverview.h"
#include "layout/layoutstate.h"
#include "editor.h"
#include "editorpresentation.h"
#include "markdownpreview.h"
#include "common/appearance.h"
#include "editorcommands.h"
#include "syntaxlexer.h"
#include "languageregistry.h"
#include <Qsci/qscilexercmake.h>
#include <Qsci/qscilexerbash.h>
#include <Qsci/qscilexercpp.h>
#include <Qsci/qscilexercss.h>
#include <Qsci/qscilexercustom.h>
#include <Qsci/qscilexerhtml.h>
#include <Qsci/qscilexerjava.h>
#include <Qsci/qscilexerjavascript.h>
#include <Qsci/qscilexerjson.h>
#include <Qsci/qscilexermarkdown.h>
#include <Qsci/qscilexerpython.h>
#include <Qsci/qscilexersql.h>
#include <Qsci/qscilexerxml.h>
#include <Qsci/qscilexeryaml.h>
#include <Qsci/qscistyle.h>
#include <QtConcurrent>

namespace {
// Scintilla retains the line markers for hit testing. Paint each visible run once,
// including one row beyond either edge so scrolling never creates a false end cap.
class SourceView final : public QsciScintilla {
    void paintEvent(QPaintEvent *event) override {
        QsciScintilla::paintEvent(event);
        const int x = marginWidth(0);
        const int width = marginWidth(1);
        if (!event->rect().intersects(QRect(x, 0, width, viewport()->height())))
            return;
        const int height = SendScintilla(SCI_TEXTHEIGHT, 0);
        if (height <= 0)
            return;
        const int first = firstVisibleLine();
        const int count = lines();
        const unsigned mask = marginMarkerMask(1);
        const int last = (viewport()->height() + height - 1) / height;
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        int start = 0;
        unsigned run = 0;
        for (int row = first > 0 ? -1 : 0; row <= last + 1; ++row) {
            const int line = SendScintilla(SCI_DOCLINEFROMVISIBLE, first + row);
            const unsigned marker = row <= last && line >= 0 && line < count
                                        ? markersAtLine(line) & mask : 0;
            if (marker == run)
                continue;
            if (run) {
                painter.setBrush(QColor(run & (1 << 5) ? theme::diffRemoved
                                        : run & (1 << 4) ? theme::diffAdded : theme::diffModified));
                painter.drawRoundedRect(QRectF(x + (width - theme::diffBarWidth) / 2.0,
                                               start * height + theme::diffBarInset, theme::diffBarWidth,
                                               (row - start) * height - 2 * theme::diffBarInset),
                                        theme::diffBarRadius, theme::diffBarRadius);
            }
            start = row;
            run = marker;
        }
    }
};
} // namespace

Editor::Editor() {
    auto outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);
    markdownSplit=new QSplitter;outer->addWidget(markdownSplit,1);
    sourcePane=new QWidget;sourcePane->setObjectName("markdownSource");markdownSplit->addWidget(sourcePane);
    auto preview=new MarkdownPreview;markdownPreview=preview;markdownSplit->addWidget(preview);
    markdownSplit->setStretchFactor(0,1);markdownSplit->setStretchFactor(1,1);preview->hide();
    preview->openLocal=[this](QString path){if(openLocal)openLocal(path);};
    auto layout = new QVBoxLayout(sourcePane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    findBar = new QWidget;
    auto row = new QHBoxLayout(findBar);
    row->setContentsMargins(4, 2, 6, 2);
    row->addStretch();
    findInput = new QLineEdit;
    findInput->setPlaceholderText("在当前文件中查找");
    findInput->setClearButtonEnabled(true);
    row->addWidget(findInput);
    auto feedback = new QLabel;
    row->addWidget(feedback);
    auto find = [this, feedback](bool forward) {
        auto text = findInput->text();
        feedback->setText(
            !text.isEmpty() && !code->findFirst(text, false, false, false, true, forward) ? "未找到" : "");
    };
    connect(findInput, &QLineEdit::returnPressed, this, [find] { find(true); });
    for (auto label : {QString("上一处"), QString("下一处"), QString("关闭")}) {
        auto b = new QToolButton;
        b->setText(label);
        row->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, find, label] {
            if (label == "关闭") {
                findBar->hide();
                code->setFocus();
            } else
                find(label == "下一处");
        });
    }
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), findBar);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this] {
        findBar->hide();
        code->setFocus();
    });
    layout->addWidget(findBar);
    findBar->hide();
    reviewPopup=new QFrame(this,Qt::Popup);
    reviewPopup->setObjectName("changeReview");reviewPopup->setProperty("role","changeReview");
    reviewPopup->installEventFilter(this);
    auto popupLayout=new QVBoxLayout(reviewPopup);popupLayout->setContentsMargins(1,1,1,1);popupLayout->setSpacing(0);
    auto header=new QHBoxLayout;header->setContentsMargins(10,4,6,4);
    reviewTitle=new QLabel;header->addWidget(reviewTitle,1);
    auto close=new QToolButton;close->setText("×");close->setToolTip("关闭改动预览（Esc）");close->setAccessibleName(close->toolTip());
    header->addWidget(close);popupLayout->addLayout(header);
    connect(close,&QToolButton::clicked,reviewPopup,&QWidget::hide);
    auto dismiss=new QShortcut(QKeySequence(Qt::Key_Escape),reviewPopup);dismiss->setContext(Qt::WidgetWithChildrenShortcut);
    connect(dismiss,&QShortcut::activated,reviewPopup,&QWidget::hide);
    originalView=new QsciScintilla(reviewPopup);originalView->setObjectName("originalContent");
    originalView->setUtf8(true);originalView->setReadOnly(true);originalView->setFrameShape(QFrame::NoFrame);
    originalView->setMarginWidth(0,0);originalView->setMarginWidth(1,0);originalView->setMarginWidth(2,0);
    originalView->setScrollWidth(1);originalView->setScrollWidthTracking(true);
    popupLayout->addWidget(originalView);
    reviewPopup->hide();
    auto split = new QSplitter;
    layout->addWidget(split);
    leftCode = new QsciScintilla;
    leftCode->setFrameShape(QFrame::NoFrame);
    leftCode->setObjectName("originalDocument");
    leftCode->setReadOnly(true);
    leftCode->setPaper(QColor("#232a30"));
    leftCode->setColor(QColor("#aab5c1"));
    leftCode->setUtf8(true);
    split->addWidget(leftCode);
    leftCode->hide();
    auto view = new SourceView;
    code = view;
    code->setFrameShape(QFrame::NoFrame);
    auto currentPane = new QWidget;
    auto currentLayout = new QHBoxLayout(currentPane);
    currentLayout->setContentsMargins(0, 0, 0, 0);
    currentLayout->setSpacing(0);
    currentLayout->addWidget(code, 1);
    changeOverview = new ChangeOverview;
    currentLayout->addWidget(changeOverview);
    split->addWidget(currentPane);
    changeOverview->activated = [this](int index) {
        if (diffRevision != revision || index < 0 || index >= hunks.size()) return;
        selected = index;
        const int line = qBound(0, hunks[index].line, code->lines() - 1);
        code->ensureLineVisible(line);
        code->setCursorPosition(line, 0);
        code->SendScintilla(QsciScintilla::SCI_VERTICALCENTRECARET);
        code->setFocus();
        requestScrollSync(ScrollSource::Current);
    };
    layoutstate::splitter(markdownSplit,"editor.markdown",[](const QSplitter &){return QList<int>{1,1};});
    layoutstate::splitter(split,"editor.diff",[](const QSplitter &){return QList<int>{1,1};});
    static QThreadPool comparisonPool;static bool poolReady=false;if(!poolReady){poolReady=true;comparisonPool.setMaxThreadCount(2);}
    diffTask=new LatestTask<DiffInput,DiffOutput>(this,&comparisonPool,[](DiffInput input,processes::Cancellation cancel){return DiffOutput{compareDetailed(input.before,input.after,cancel),input.revision};});
    diffTask->completed=[this](DiffOutput output){if(output.revision!=revision||output.result.canceled)return;
        if(!output.result.error.isEmpty()){hunks.clear();diffRevision=0;paintHunks();if(revisionSummary)revisionSummary->setText(output.result.error);if(syntaxDiagnostic)syntaxDiagnostic("diff · "+output.result.error);return;}
        hunks=std::move(output.result.hunks);diffMapping=diffScrollMapping(hunks,leftCode->lines(),code->lines());diffRevision=revision;requestScrollSync(ScrollSource::Current);reviewPopup->hide();selected=-1;paintHunks();
        if (revisionSummary) {
            revisionSummary->setText(QString("%1 处差异").arg(hunks.size()));
            if (!hunks.isEmpty()) {
                selected = 0;
                code->setCursorPosition(qBound(0, hunks.first().line, code->lines() - 1), 0);
                code->SendScintilla(QsciScintilla::SCI_VERTICALCENTRECARET);
                requestScrollSync(ScrollSource::Current);
            }
        }
        if(viewChanged)viewChanged();
    };
    // UPDATEUI may run inside Scintilla's paint event. Scrolling another native
    // widget there re-enters Cocoa's backing store while it is being painted.
    // Coalesce notifications and perform all cross-pane scrolling on a later turn.
    scrollSyncTimer.setSingleShot(true);
    scrollSyncTimer.setInterval(0);
    connect(&scrollSyncTimer,&QTimer::timeout,this,[this] {
        auto source=pendingScrollSource;
        pendingScrollSource.reset();
        if(!source)return;
        if(markdownGeometryDirty){
            QScopedValueRollback<bool> guard(syncingScroll,true);
            markdownGeometryDirty=false;
            rebuildMarkdownGeometry();
        }
        switch(*source){
        case ScrollSource::Current: syncCodeScroll(true);syncMarkdownScroll(true);break;
        case ScrollSource::Original: syncCodeScroll(false);break;
        case ScrollSource::Preview: syncMarkdownScroll(false);break;
        }
    });
    connect(code, &QsciScintilla::SCN_UPDATEUI, this, [this](int updated) {
        if (!(updated & QsciScintilla::SC_UPDATE_V_SCROLL)) return;
        int row=code->firstVisibleLine();
        if(row==lastCodeRow)return;
        lastCodeRow=row;
        requestScrollSync(ScrollSource::Current);
    });
    connect(leftCode, &QsciScintilla::SCN_UPDATEUI, this, [this](int updated) {
        if (!(updated & QsciScintilla::SC_UPDATE_V_SCROLL)) return;
        int row=leftCode->firstVisibleLine();
        if(row==lastOriginalRow)return;
        lastOriginalRow=row;
        requestScrollSync(ScrollSource::Original);
    });
    // User scroll input must not depend on when Cocoa next paints Scintilla.
    connect(code->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]{requestScrollSync(ScrollSource::Current);});
    connect(leftCode->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]{requestScrollSync(ScrollSource::Original);});
    code->viewport()->setMouseTracking(true);
    code->viewport()->installEventFilter(this);
    leftCode->viewport()->installEventFilter(this);
    connect(markdownPreview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { requestScrollSync(ScrollSource::Preview); });
    connect(markdownPreview->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, [this] {
        if (!syncingScroll && markdown && markdownRevision == contentRevision) {
            markdownGeometryDirty=true;
            if(!pendingScrollSource)
                requestScrollSync(markdownScrollFromSource ? ScrollSource::Current : ScrollSource::Preview);
        }
    });
    code->setUtf8(true);
    code->setEolMode(QsciScintilla::EolUnix);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code->setMarginType(0, QsciScintilla::NumberMargin);
    code->setMarginLineNumbers(0, true);
    code->setMarginWidth(0, "00000");
    code->setMarginType(1, QsciScintilla::SymbolMargin);
    code->setMarginMarkerMask(1,(1<<1)|(1<<4)|(1<<5));
    code->setMarginWidth(1,theme::diffMarkerWidth);
    for (int id : {1, 4, 5})
        code->markerDefine(QsciScintilla::Invisible, id);
    code->setMarginType(2,QsciScintilla::SymbolMargin);
    code->setMarginMarkerMask(2,1<<2);code->setMarginWidth(2,8);
    code->setMarginSensitivity(1, true);
    runGutter=new RunGutter(code);runGutter->activate=[this](launches::Entry entry,launches::EntryAction action){if(runEntry)runEntry(entry,action);};
    for(auto [id,color]:{std::pair{3,theme::diffModifiedBackground},std::pair{6,theme::diffAddedBackground}}){
        code->markerDefine(QsciScintilla::Background,id);code->setMarkerBackgroundColor(QColor(color),id);
    }
    code->markerDefine(QsciScintilla::Circle,2);code->setMarkerBackgroundColor(QColor("#ff7777"),2);
    for(auto [id,color]:{std::pair{3,theme::diffModifiedBackground},std::pair{7,theme::diffRemovedBackground}}){
        originalView->markerDefine(QsciScintilla::Background,id);originalView->setMarkerBackgroundColor(QColor(color),id);
    }
    code->setCaretForegroundColor(Qt::white);
    code->setCaretLineVisible(true);
    code->setCaretLineBackgroundColor(QColor("#202831"));
    code->setIndentationsUseTabs(false);
    code->setTabWidth(4);
    code->setAutoIndent(true);
    connect(code,&QsciScintilla::marginClicked,this,[this](int margin,int line,Qt::KeyboardModifiers){
        if (margin != 1 || diffRevision != revision) return;
        // Deletions have no current row; anchor them before the next row or at EOF.
        for(int i=0;i<hunks.size();++i){
            const auto& h=hunks[i];
            bool inside=h.count?line>=h.line&&line<h.line+h.count:line==qBound(0,h.line,code->lines()-1);
            if (!inside) continue;
            selected = i;
            if (h.old.isEmpty()) {
                // Insertions have no previous text to preview. Select the whole added range.
                reviewPopup->hide();
                const int end = h.line + h.count;
                const int limit = end < code->lines() ? code->positionFromLineIndex(end, 0) : code->length();
                code->SendScintilla(QsciScintilla::SCI_SETSEL, code->positionFromLineIndex(h.line, 0), limit);
                code->setFocus();
            } else {
                showOriginal(i);
            }
            break;
        }
    });
    previewTimer.setSingleShot(true);previewTimer.setInterval(180);
    connect(code,&QsciScintilla::textChanged,this,[this]{if(markdown)previewTimer.start();});
    connect(&previewTimer,&QTimer::timeout,this,[this]{if(markdownPreview->isVisible())updateMarkdown();});
    debounce.setSingleShot(true);
    debounce.setInterval(250);
    connect(code, &QsciScintilla::textChanged, this, [this] {
        reviewPopup->hide();++revision;++contentRevision;
        changeOverview->setChanges({}, code->lines());
        debounce.start();
    });
    connect(&debounce, &QTimer::timeout, this, [this] { schedule(); });
}
void Editor::highlight(const QString& path){
    languagePath=path;
    configureSyntax(code,path,false);
    configureSyntax(leftCode,path,true);
}
void Editor::configureSyntax(QsciScintilla* target,const QString& path,bool original) {
    auto errors=languages::reload();if(!errors.isEmpty()&&syntaxDiagnostic)syntaxDiagnostic(errors.join("\n"));
    auto definition=languages::registry().match(path);auto old=target->lexer();QsciLexer* lex=nullptr;
    if(definition.grammar)
            {auto grammar=definition.grammar;
            if(!grammar->error.isEmpty()){if(syntaxDiagnostic)syntaxDiagnostic(grammar->error);return;}
            auto lexer=new SyntaxLexer(grammar,target);lexer->applied=[this,original](QString diagnostic){if(diagnostic!=property("syntaxDiagnostic").toString()){setProperty("syntaxDiagnostic",diagnostic);if(syntaxDiagnostic&&!diagnostic.isEmpty())syntaxDiagnostic(diagnostic);}if(original&&reviewPopup->isVisible()&&popupHunk>=0&&popupHunk<hunks.size()){auto styles=originalStyles(hunks[popupHunk]);originalView->SendScintilla(QsciScintilla::SCI_STARTSTYLING,0);originalView->SendScintilla(QsciScintilla::SCI_SETSTYLINGEX,styles.size(),styles.constData());}};lex=lexer;}
    if (!lex) {
        auto ext=definition.lexer;
        if (ext=="cpp")
            lex = new QsciLexerCPP(target);
        else if (ext == "py" || ext == "python")
            lex = new QsciLexerPython(target);
        else if (ext == "java")
            lex = new QsciLexerJava(target);
        else if (QStringList{"js", "ts", "tsx", "jsx", "mjs", "javascript"}.contains(ext))
            lex = new QsciLexerJavaScript(target);
        else if (QStringList{"sh", "bash", "zsh"}.contains(ext))
            lex = new QsciLexerBash(target);
        else if (ext == "sql")
            lex = new QsciLexerSQL(target);
        else if (ext == "html" || ext == "htm")
            lex = new QsciLexerHTML(target);
        else if (ext == "css")
            lex = new QsciLexerCSS(target);
        else if (ext == "json")
            lex = new QsciLexerJSON(target);
        else if (ext == "yaml" || ext == "yml")
            lex = new QsciLexerYAML(target);
        else if (ext == "xml")
            lex = new QsciLexerXML(target);
        else if (ext == "cmake")
            lex = new QsciLexerCMake(target);
        else if (ext == "md" || ext == "markdown")
            lex = new QsciLexerMarkdown(target);
    }
    const auto paper = editorpresentation::paper(original);
    auto font = appearance::codeFont();
    if (lex) {
        lex->setFont(font);
        editorpresentation::lexer(lex, original);
        if (auto cpp = qobject_cast<QsciLexerCPP *>(lex)) cpp->setStylePreprocessor(true);
    }
    target->setLexer(lex);
    if(lex)for(auto it=definition.keywords.cbegin();it!=definition.keywords.cend();++it){auto base=lex->keywords(it.key()+1);auto value=QByteArray(base?base:"")+" "+it.value().join(' ').toUtf8();target->SendScintilla(QsciScintilla::SCI_SETKEYWORDS,it.key(),value.constData());}
    if (old)
        old->deleteLater();
    if (!lex) {
        target->setPaper(paper);
        target->setColor(editorpresentation::tone(QColor("#bcbec4"),original));
        target->setFont(font);
    }
    editorpresentation::surface(target, original);
    const bool cpp = definition.lexer == "cpp" && !definition.grammar;
    editorpresentation::functions(target, cpp, original);
    if (original) editorpresentation::functions(originalView, cpp, true);
}
void Editor::applyShortcuts(QWidget* commandsOwner){
    for(auto view:{code,leftCode,originalView})editorcommands::apply(view,commandsOwner?commandsOwner:shortcuts::owner(this));
}
void Editor::applyFont() {
    applyShortcuts();
    auto wrapping =
        QSettings().value("editor/wrap", false).toBool() ? QsciScintilla::WrapWord : QsciScintilla::WrapNone;
    for (auto view : {code, leftCode}) {
        view->setTabWidth(QSettings().value("editor/tabWidth", 4).toInt());
        view->setWrapMode(wrapping);
    }
    auto font = appearance::codeFont();
    if (auto lex = code->lexer())
        lex->setFont(font);
    code->setFont(font);
    code->setMarginsFont(font);
    code->setMarginWidth(0, "00000");
    originalView->setFont(font);
    leftCode->setFont(font);
    if (revisionSummary) {
        leftCode->setMarginsFont(font);
        leftCode->setMarginWidth(0, "00000");
    }
    if(leftCode->lexer())leftCode->lexer()->setFont(font);
    configureOriginalStyles();
    for(auto view:{code,leftCode,originalView}){
        view->SendScintilla(QsciScintilla::SCI_SETEXTRAASCENT,0);
        view->SendScintilla(QsciScintilla::SCI_SETEXTRADESCENT,0);
        const int natural=view->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
        const int extra=qRound(natural*(appearance::lineSpacing()-1.0));
        view->SendScintilla(QsciScintilla::SCI_SETEXTRAASCENT,extra/2);
        view->SendScintilla(QsciScintilla::SCI_SETEXTRADESCENT,extra-extra/2);
    }
    markdownPreview->applyFont();
    if(markdown&&markdownPreview->isVisible())updateMarkdown();
    paintHunks();
}
void Editor::refreshLanguages() { highlight(languagePath);configureOriginalStyles();paintHunks();runGutter->setFile(runEntry?languagePath:QString{}); }
void Editor::load(const QString &path, const QString &text, bool ro,bool allowMarkdown) {
    clearBaseline();
    code->setText(text);
    code->setModified(false);
    code->setReadOnly(ro);
    setFilePath(path, allowMarkdown);
    applyFont();
}
void Editor::setFilePath(const QString &path, bool allowMarkdown) {
    highlight(path);
    runGutter->setFile(runEntry?path:QString{});
    auto ext=QFileInfo(path).suffix().toLower();
    markdown=allowMarkdown&&(ext=="md"||ext=="markdown"||ext=="mdown");
    if(markdown){
        markdownPreview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()+"/"));
        setMarkdownMode(qBound(0,QSettings().value("editor/markdownMode",2).toInt(),2));
    }else{sourcePane->show();markdownPreview->hide();}
}
void Editor::clearBaseline() {
    scrollSyncTimer.stop();
    pendingScrollSource.reset();
    leftCode->hide();
    ++revision;
    diffTask->invalidate();
    baseline.reset();
    hunks.clear();
    reviewPopup->hide();
    selected = -1;
    paintHunks();
    if(viewChanged)viewChanged();
}
void Editor::loadRevisionDiff(const QString &path, const QString &before, const QString &after,
                              const QString &revisions) {
    auto bar = new QHBoxLayout;
    bar->setContentsMargins(10, 4, 10, 4);
    auto refs = new QLabel(revisions);
    refs->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bar->addWidget(refs);
    bar->addStretch();
    revisionSummary = new QLabel("正在对比…");
    revisionSummary->setObjectName("revisionSummary");
    revisionSummary->setTextFormat(Qt::PlainText);
    bar->addWidget(revisionSummary);
    for (int delta : {-1, 1}) {
        auto button = new QToolButton;
        button->setText(delta < 0 ? "↑" : "↓");
        button->setToolTip(delta < 0 ? "上一处改动" : "下一处改动");
        button->setAccessibleName(button->toolTip());
        connect(button, &QToolButton::clicked, this, [this, delta] { navigate(delta); });
        bar->addWidget(button);
    }
    static_cast<QVBoxLayout *>(layout())->insertLayout(0, bar);
    leftCode->setMarginType(0, QsciScintilla::NumberMargin);
    leftCode->setMarginLineNumbers(0, true);
    leftCode->setMarginWidth(1, 0);
    for (auto [id, color] : {std::pair{3, theme::diffModifiedBackground},
                             std::pair{7, theme::diffRemovedBackground}}) {
        leftCode->markerDefine(QsciScintilla::Background, id);
        leftCode->setMarkerBackgroundColor(QColor(color), id);
    }
    load(path, after, true, false);
    code->setCaretLineVisible(false);
    setBaseline(before);
    leftCode->show();
}
void Editor::setBaseline(QString text) {
    changeOverview->setChanges({}, code->lines());
    baseline = std::move(text);
    leftCode->setText(*baseline);
    leftCode->SendScintilla(QsciScintilla::SCI_COLOURISE,0,-1);
    ++revision;
    if (revisionSummary) {
        debounce.stop();
        schedule();
    } else {
        debounce.start();
    }
}
void Editor::schedule(){if(baseline)diffTask->submit({*baseline,code->text(),revision});}
Editor::~Editor(){reviewPopup->removeEventFilter(this);}
bool Editor::eventFilter(QObject* watched,QEvent* event){
    if (code && watched == code->viewport()) {
        if (event->type() == QEvent::MouseMove) {
            auto mouse = static_cast<QMouseEvent*>(event);
            const auto point = mouse->position().toPoint();
            const int start = code->marginWidth(0);
            const bool inGutter = point.x() >= start && point.x() < start + code->marginWidth(1);
            if (inGutter && mouse->buttons() == Qt::NoButton) {
                // Match SourceView's painted rows even on empty or horizontally scrolled lines.
                const int height = code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT, 0);
                const int row = code->firstVisibleLine() + point.y() / qMax(1, height);
                const int line = code->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE, row);
                const bool clickable = diffRevision == revision && line >= 0 && line < code->lines() &&
                                       (code->markersAtLine(line) & code->marginMarkerMask(1));
                code->viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
                changeGutterHovered = true;
                // Scintilla would replace this with its default margin arrow.
                return true;
            }
            if (changeGutterHovered) {
                changeGutterHovered = false;
                code->viewport()->unsetCursor();
            }
        } else if (event->type() == QEvent::Leave && changeGutterHovered) {
            changeGutterHovered = false;
            code->viewport()->unsetCursor();
        }
    }

    // Observe before delivery, but read the resulting position on the queued
    // turn, after Scintilla has processed the wheel. Never scroll during paint.
    if(event->type()==QEvent::Wheel){
        if(watched==code->viewport())requestScrollSync(ScrollSource::Current);
        else if(watched==leftCode->viewport())requestScrollSync(ScrollSource::Original);
    }
    if(watched==reviewPopup&&event->type()==QEvent::Hide){popupHunk=-1;paintHunks();}
    return QWidget::eventFilter(watched,event);
}
void Editor::configureOriginalStyles(){
    auto font=appearance::codeFont();auto family=font.family().toUtf8();
    QColor back(theme::diffRemovedBackground);int background=back.red()|(back.green()<<8)|(back.blue()<<16);
    for(int style=0;style<128;++style){
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETFONT,style,family.constData());
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETSIZEFRACTIONAL,style,appearance::points()*100);
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETFORE,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETFORE,style));
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETBACK,style,background);
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETBOLD,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETBOLD,style));
        originalView->SendScintilla(QsciScintilla::SCI_STYLESETITALIC,style,leftCode->SendScintilla(QsciScintilla::SCI_STYLEGETITALIC,style));
    }
    originalView->setPaper(back);
    editorpresentation::surface(originalView, true);
    originalView->setIndentationGuidesBackgroundColor(back);
}
QByteArray Editor::originalStyles(const Hunk& h)const{
    auto bytes=h.old.join('\n').toUtf8();QByteArray styles(bytes.size(),0);
    int start=leftCode->positionFromLineIndex(h.oldLine,0);
    for(int i=0;i<bytes.size();++i)styles[i]=char(leftCode->SendScintilla(QsciScintilla::SCI_GETSTYLEAT,start+i)&127);
    return styles;
}
void Editor::paintHunks(){
    changeOverview->setChanges(diffRevision == revision ? hunks : QList<Hunk>{}, code->lines());
    for(int id:{1,3,4,5,6})code->markerDeleteAll(id);
    if (revisionSummary) {
        leftCode->markerDeleteAll(3);
        leftCode->markerDeleteAll(7);
    }
    for(int i=0;i<hunks.size();++i){
        const auto& h=hunks[i];
        if (revisionSummary)
            for (int n = 0; n < h.old.size(); ++n)
                leftCode->markerAdd(h.oldLine + n, n < h.count ? 3 : 7);
        int marker=h.old.isEmpty()?4:h.count==0?5:1;
        if(!h.count)code->markerAdd(qBound(0,h.line,code->lines()-1),marker);
        for(int n=0;n<h.count;++n){
            code->markerAdd(h.line+n,marker);
            if(revisionSummary || popupHunk==i)code->markerAdd(h.line+n,n<h.old.size()?3:6);
        }
    }
}
void Editor::showOriginal(int index){
    if(index<0||index>=hunks.size()||hunks[index].old.isEmpty())return;
    if(reviewPopup->isVisible()&&popupHunk==index){reviewPopup->hide();return;}
    reviewPopup->hide();popupHunk=index;
    const auto& h=hunks[index];bool deleted=h.count==0;
    reviewTitle->setText(QString("%1 · 修改前 %2–%3 行").arg(deleted?"删除":"修改").arg(h.oldLine+1).arg(h.oldLine+h.old.size()));
    configureOriginalStyles();
    originalView->setText(h.old.join('\n'));
    auto styles=originalStyles(h);
    originalView->SendScintilla(QsciScintilla::SCI_STARTSTYLING,0);
    originalView->SendScintilla(QsciScintilla::SCI_SETSTYLINGEX,styles.size(),styles.constData());
    originalView->markerDeleteAll(3);originalView->markerDeleteAll(7);
    for(int n=0;n<h.old.size();++n)originalView->markerAdd(n,n<h.count?3:7);
    originalView->setFirstVisibleLine(0);originalView->setCursorPosition(0,0);
    int height=originalView->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT,0);
    int line=qBound(0,h.line,code->lines()-1);
    int pos=code->positionFromLineIndex(line,0);
    int y=code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION,0,pos)+height;
    auto location=code->mapToGlobal(QPoint(code->marginWidth(0)+code->marginWidth(1),y));
    auto screen=QGuiApplication::screenAt(location);
    QRect available=screen?screen->availableGeometry():QRect(location,QSize(900,600));
    reviewPopup->resize(qMin(qMax(420,code->width()-code->marginWidth(0)),available.width()-24),
                        qMin(qMax(95,height*h.old.size()+54),qMin(440,available.height()-32)));
    location.setX(qBound(available.left()+8,location.x(),available.right()-reviewPopup->width()-8));
    if(location.y()+reviewPopup->height()>available.bottom()-8)location.setY(qMax(available.top()+8,location.y()-height-reviewPopup->height()));
    reviewPopup->move(location);paintHunks();reviewPopup->show();originalView->setFocus();
}
void Editor::toggleOriginal(){
    if(hunks.isEmpty())return;
    if(selected<0){
        int line,col;code->getCursorPosition(&line,&col);selected=0;
        for(int i=0;i<hunks.size();++i)if(hunks[i].line<=line)selected=i;
    }
    showOriginal(selected);
}
void Editor::navigate(int delta) {
    if (hunks.isEmpty())
        return;
    selected =
        selected < 0 ? (delta > 0 ? 0 : hunks.size() - 1) : (selected + delta + hunks.size()) % hunks.size();
    int line = qBound(0, hunks[selected].line, code->lines() - 1);
    code->setCursorPosition(line, 0);
    code->ensureLineVisible(line);
    code->setFocus();
}

void Editor::toggleSideBySide() {
    if (revisionSummary) return;
    if(markdown)setMarkdownMode(0);
    if (leftCode->isVisible()) {
        leftCode->hide();
        return;
    }
    if (!baseline)
        return;
    leftCode->setText(*baseline);
    leftCode->show();
    requestScrollSync(ScrollSource::Current);
}

void Editor::showFind() {
    if(markdown&&!sourcePane->isVisible())setMarkdownMode(2);
    auto selection = code->selectedText();
    if (!selection.isEmpty() && !selection.contains('\n'))
        findInput->setText(selection);
    findBar->show();
    findInput->setFocus();
    findInput->selectAll();
}


void Editor::setMarkdownMode(int mode){
    if(!markdown)return;
    reviewPopup->hide();
    QSettings().setValue("editor/markdownMode",mode);
    currentMarkdownMode=mode;
    sourcePane->setVisible(mode!=1);markdownPreview->setVisible(mode!=0);
    if(mode!=0)updateMarkdown();
    if(mode==2){
        markdownGeometryDirty=true;
        requestScrollSync(ScrollSource::Current);
    }
    if(viewChanged)viewChanged();
}
namespace {
// Scintilla scrollbars count display rows, including wrapped lines. Map through
// document lines so differently wrapped panes still refer to the same content.
double scrollDocumentLine(QsciScintilla* view) {
    int row = view->firstVisibleLine();
    int line = view->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE, row);
    int start = view->SendScintilla(QsciScintilla::SCI_VISIBLEFROMDOCLINE, line);
    int wraps = qMax(1, int(view->SendScintilla(QsciScintilla::SCI_WRAPCOUNT, line)));
    return line + double(row-start)/wraps;
}
void scrollToDocumentLine(QsciScintilla* view, double position) {
    int line = qBound(0, int(position), view->lines()-1);
    int row = view->SendScintilla(QsciScintilla::SCI_VISIBLEFROMDOCLINE, line);
    int wraps = qMax(1, int(view->SendScintilla(QsciScintilla::SCI_WRAPCOUNT, line)));
    view->setFirstVisibleLine(row + qBound(0, qRound((position-line)*wraps), wraps-1));
}
}
void Editor::requestScrollSync(ScrollSource source) {
    if(syncingScroll)return;
    pendingScrollSource=source;
    if(!scrollSyncTimer.isActive())scrollSyncTimer.start();
}
void Editor::syncCodeScroll(bool fromCurrent) {
    if (syncingScroll || !leftCode->isVisible() || diffRevision != revision) return;
    QScopedValueRollback<bool> guard(syncingScroll, true);
    auto from = fromCurrent ? code : leftCode;
    auto to = fromCurrent ? leftCode : code;
    scrollToDocumentLine(to, diffMapping.map(scrollDocumentLine(from), fromCurrent));
    (fromCurrent ? lastOriginalRow : lastCodeRow) = to->firstVisibleLine();
}
void Editor::rebuildMarkdownGeometry() {
    markdownMapping.anchors.clear();
    markdownMapping.anchors.append({0,0});
    auto document = markdownPreview->document();
    for (auto [line, position] : markdownBlocks) {
        auto block = document->findBlock(position);
        auto y = document->documentLayout()->blockBoundingRect(block).top();
        // Table cells can share a source line. Keep one anchor for the row.
        if (line <= markdownMapping.anchors.last().x()) continue;
        if (y < markdownMapping.anchors.last().y()) continue;
        markdownMapping.anchors.append({double(line), y});
    }
    markdownMapping.anchors.append({double(qMax(1,code->lines())), document->size().height()});
}
void Editor::syncMarkdownScroll(bool fromSource) {
    if (syncingScroll || !markdown || currentMarkdownMode != 2 || markdownRevision != contentRevision
        || previewTimer.isActive() || markdownMapping.anchors.isEmpty()) return;
    QScopedValueRollback<bool> guard(syncingScroll, true);
    markdownScrollFromSource = fromSource;
    if (fromSource) {
        markdownPreview->verticalScrollBar()->setValue(qRound(markdownMapping.map(scrollDocumentLine(code))));
    } else {
        scrollToDocumentLine(code, markdownMapping.map(markdownPreview->verticalScrollBar()->value(), true));
        lastCodeRow=code->firstVisibleLine();
    }
}
void Editor::updateMarkdown(){
    auto text=code->text();
    if(text.size()>1024*1024){
        QScopedValueRollback<bool> guard(syncingScroll,true);
        markdownMapping.anchors.clear();markdownBlocks.clear();
        markdownPreview->setPlainText("文档较大，请使用编辑视图。预览支持 1 MiB 以内的文本。");return;
    }
    {
        QScopedValueRollback<bool> guard(syncingScroll,true);
        auto scroll=markdownPreview->verticalScrollBar()->value();
        markdownPreview->setMarkdown(text);
        markdownPreview->verticalScrollBar()->setValue(scroll);
        markdownBlocks=markdownSourceBlocks(text,markdownPreview->document());
        markdownRevision=contentRevision;
        rebuildMarkdownGeometry();
    }
    requestScrollSync(ScrollSource::Current);
}
