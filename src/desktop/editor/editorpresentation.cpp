// SPDX-License-Identifier: GPL-3.0-only
#include "editorpresentation.h"
#include "common/theme.h"
#include <QEvent>
#include <QPainter>
#include <QTimer>
#include <Qsci/qscilexer.h>
#include <Qsci/qscilexercmake.h>
#include <Qsci/qscilexerbash.h>
#include <Qsci/qscilexercpp.h>
#include <Qsci/qscilexercss.h>
#include <Qsci/qscilexerhtml.h>
#include <Qsci/qscilexerjava.h>
#include <Qsci/qscilexerjavascript.h>
#include <Qsci/qscilexerjson.h>
#include <Qsci/qscilexermarkdown.h>
#include <Qsci/qscilexerpython.h>
#include <Qsci/qscilexersql.h>
#include <Qsci/qscilexerxml.h>
#include <Qsci/qscilexeryaml.h>
#include <Qsci/qsciscintilla.h>
namespace editorpresentation {
namespace {
constexpr auto foreground = "#bcbec4";
// Syntactic call accents, not symbol resolution. Only native C/C++ identifier tokens qualify.
// Work is bounded to the visible region; strings/comments and lexer-owned styles are untouched.
class FunctionAccents final : public QObject {
    QsciScintilla *view;
    QTimer timer;
    bool enabled = false, dirty = true;
    int lastStart = -1, lastEnd = -1;
    void refresh() {
        if (!enabled)
            return;
        int first = view->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE, view->firstVisibleLine());
        int last = view->SendScintilla(QsciScintilla::SCI_DOCLINEFROMVISIBLE,
                                       view->firstVisibleLine() +
                                           view->SendScintilla(QsciScintilla::SCI_LINESONSCREEN) + 2);
        const int start = view->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE, qMax(0, first));
        int end = last >= 0 && last + 1 < view->lines()
                      ? int(view->SendScintilla(QsciScintilla::SCI_POSITIONFROMLINE, last + 1))
                      : view->length();
        end = qBound(start, end, qMin(view->length(), start + 65536));
        if (!dirty && start == lastStart && end == lastEnd)
            return;
        view->SendScintilla(QsciScintilla::SCI_SETINDICATORCURRENT, functionIndicator);
        if (dirty)
            view->SendScintilla(QsciScintilla::SCI_INDICATORCLEARRANGE, 0, view->length());
        else
            view->SendScintilla(QsciScintilla::SCI_INDICATORCLEARRANGE, start, end - start);
        dirty = false;
        lastStart = start;
        lastEnd = end;
        if (view->lexer())
            view->SendScintilla(QsciScintilla::SCI_COLOURISE, start, end);
        auto bytes = view->bytes(start, end);
        if (bytes.endsWith('\0'))
            bytes.chop(1);
        auto letter = [](unsigned char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        };
        auto digit = [](unsigned char ch) { return ch >= '0' && ch <= '9'; };
        for (int i = 0; i < bytes.size();) {
            if (!letter(bytes[i])) {
                ++i;
                continue;
            }
            const int word = i++;
            while (i < bytes.size() && (letter(bytes[i]) || digit(bytes[i])))
                ++i;
            int next = i;
            while (next < bytes.size() &&
                   (bytes[next] == ' ' || bytes[next] == '\t' || bytes[next] == '\n' || bytes[next] == '\r'))
                ++next;
            if (next < bytes.size() && bytes[next] == '(' &&
                view->SendScintilla(QsciScintilla::SCI_GETSTYLEAT, start + word) == QsciLexerCPP::Identifier)
                view->SendScintilla(QsciScintilla::SCI_INDICATORFILLRANGE, start + word, i - word);
        }
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show)
            timer.start();
        return QObject::eventFilter(object, event);
    }

  public:
    explicit FunctionAccents(QsciScintilla *target) : QObject(target), view(target) {
        setObjectName("functionAccents");
        timer.setSingleShot(true);
        timer.setInterval(20);
        connect(&timer, &QTimer::timeout, this, [this] { refresh(); });
        connect(view, &QsciScintilla::textChanged, this, [this] {
            dirty = true;
            if (enabled)
                timer.start();
        });
        connect(view, &QsciScintilla::SCN_UPDATEUI, this, [this](int flags) {
            if (enabled && (flags & (QsciScintilla::SC_UPDATE_CONTENT | QsciScintilla::SC_UPDATE_V_SCROLL)))
                timer.start();
        });
        view->viewport()->installEventFilter(this);
    }
    void configure(bool on, bool original) {
        enabled = on;
        dirty = true;
        view->indicatorDefine(QsciScintilla::TextColorIndicator, functionIndicator);
        view->setIndicatorForegroundColor(tone(QColor(syntaxColor::blue), original), functionIndicator);
        view->SendScintilla(QsciScintilla::SCI_SETINDICATORCURRENT, functionIndicator);
        view->SendScintilla(QsciScintilla::SCI_INDICATORCLEARRANGE, 0, view->length());
        if (enabled)
            timer.start();
        else
            timer.stop();
    }
};
} // namespace
QsciLexer *builtinLexer(const QString &ext, QsciScintilla *target) {
    if (ext == "cpp")
        return new QsciLexerCPP(target);
    if (ext == "py" || ext == "python")
        return new QsciLexerPython(target);
    if (ext == "java")
        return new QsciLexerJava(target);
    if (QStringList{"js", "ts", "tsx", "jsx", "mjs", "javascript"}.contains(ext))
        return new QsciLexerJavaScript(target);
    if (QStringList{"sh", "bash", "zsh"}.contains(ext))
        return new QsciLexerBash(target);
    if (ext == "sql")
        return new QsciLexerSQL(target);
    if (ext == "html" || ext == "htm")
        return new QsciLexerHTML(target);
    if (ext == "css")
        return new QsciLexerCSS(target);
    if (ext == "json")
        return new QsciLexerJSON(target);
    if (ext == "yaml" || ext == "yml")
        return new QsciLexerYAML(target);
    if (ext == "xml" || ext == "svg")
        return new QsciLexerXML(target);
    if (ext == "cmake")
        return new QsciLexerCMake(target);
    if (ext == "md" || ext == "markdown")
        return new QsciLexerMarkdown(target);
    return nullptr;
}
QColor paper(bool original) { return QColor(original ? "#252a30" : theme::canvas); }
QColor tone(QColor color, bool original) {
    if (!original)
        return color;
    const QColor grey("#9ba6b2");
    return QColor(qRound(color.red() * .72 + grey.red() * .28),
                  qRound(color.green() * .72 + grey.green() * .28),
                  qRound(color.blue() * .72 + grey.blue() * .28));
}
void lexer(QsciLexer *lex, bool original) {
    lex->setDefaultPaper(paper(original));
    lex->setPaper(paper(original));
    lex->setDefaultColor(tone(QColor(foreground), original));
    for (int style = 0; style < 128; ++style) {
        const auto name = lex->description(style).toLower();
        auto color =
            name.contains("comment")                            ? QColor("#7a7e85")
            : name.contains("string") || name.contains("quote") ? QColor(syntaxColor::green)
            : name.contains("tag")                              ? QColor(syntaxColor::gold)
            : name.contains("directive")                        ? QColor("#c77dbb")
            : name.contains("keyword") || (name.contains("preprocessor") || name.contains("pre-processor"))
                ? QColor(syntaxColor::orange)
            : name.contains("number")                               ? QColor(syntaxColor::cyan)
            : name.contains("function") || name.contains("method")  ? QColor(syntaxColor::blue)
            : name.contains("decorator") || name.contains("escape") ? QColor("#b3ae60")
                                                                    : QColor(foreground);
        if (qobject_cast<QsciLexerYAML *>(lex)) {
            if (style == QsciLexerYAML::Identifier)
                color = QColor(syntaxColor::orange);
            else if (style == QsciLexerYAML::Reference)
                color = QColor(syntaxColor::green);
        }
        lex->setColor(tone(color, original), style);
    }
}
void folding(QsciScintilla *view) {
    // Margins 0–3 belong to line numbers, changes, breakpoints and run actions.
    constexpr int margin = 4;
    if (!qobject_cast<QsciLexerYAML *>(view->lexer())) {
        if (view->folding() != QsciScintilla::NoFoldStyle) {
            view->SendScintilla(QsciScintilla::SCI_FOLDALL, QsciScintilla::SC_FOLDACTION_EXPAND);
            view->setFolding(QsciScintilla::NoFoldStyle, margin);
        }
        return;
    }
    view->setFolding(QsciScintilla::PlainFoldStyle, margin);
    view->setFoldMarginColors(paper(false), paper(false));
    view->setMarginWidth(margin, 17);
    for (int id : {QsciScintilla::SC_MARKNUM_FOLDER, QsciScintilla::SC_MARKNUM_FOLDEROPEN}) {
        QImage arrow(12, 12, QImage::Format_ARGB32);
        arrow.fill(Qt::transparent);
        QPainter painter(&arrow);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor("#858e9b"), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.translate(6, 6);
        if (id == QsciScintilla::SC_MARKNUM_FOLDEROPEN) painter.rotate(90);
        painter.drawPolyline(QPolygonF{{-2, -4}, {2, 0}, {-2, 4}});
        painter.end();
        view->markerDefine(arrow, id);
    }
}
void surface(QsciScintilla *view, bool original) {
    view->setMarginsBackgroundColor(paper(original));
    view->setMarginsForegroundColor(QColor("#6f737a"));
    view->setCaretLineBackgroundColor(QColor("#26282e"));
    view->setIndentationGuidesForegroundColor(QColor("#34363b"));
    view->setIndentationGuidesBackgroundColor(paper(original));
    view->SendScintilla(QsciScintilla::SCI_SETINDENTATIONGUIDES, QsciScintilla::SC_IV_LOOKBOTH);
}
void functions(QsciScintilla *view, bool enabled, bool original) {
    auto object = view->findChild<QObject *>("functionAccents", Qt::FindDirectChildrenOnly);
    auto accents = dynamic_cast<FunctionAccents *>(object);
    if (!accents)
        accents = new FunctionAccents(view);
    accents->configure(enabled, original);
}
} // namespace editorpresentation
