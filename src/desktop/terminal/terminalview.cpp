// SPDX-License-Identifier: GPL-3.0-only
#include "terminalview.h"
#include "common/appearance.h"
#include "common/theme.h"
#include <deque>
#include <optional>
#include <vterm.h>
namespace {
// Qt maps Command to ControlModifier and the physical Control key to MetaModifier on macOS.
#ifdef Q_OS_MACOS
constexpr auto terminalControl = Qt::MetaModifier;
constexpr auto commandModifier = Qt::ControlModifier;
#else
constexpr auto terminalControl = Qt::ControlModifier;
constexpr auto commandModifier = Qt::MetaModifier;
#endif
constexpr int inset = 10, historyBudget = 4 * 1024 * 1024;
QColor color(VTermScreen *screen, VTermColor value) {
    vterm_screen_convert_color_to_rgb(screen, &value);
    return QColor(value.rgb.red, value.rgb.green, value.rgb.blue);
}
VTermModifier modifiers(Qt::KeyboardModifiers mods) {
    return VTermModifier((mods.testFlag(Qt::ShiftModifier) ? VTERM_MOD_SHIFT : 0) |
                         (mods.testFlag(Qt::AltModifier) ? VTERM_MOD_ALT : 0) |
                         (mods.testFlag(terminalControl) ? VTERM_MOD_CTRL : 0));
}
QString text(const VTermScreenCell &cell) {
    int size = 0;
    while (size < VTERM_MAX_CHARS_PER_CELL && cell.chars[size])
        ++size;
    return size ? QString::fromUcs4(reinterpret_cast<const char32_t *>(cell.chars), size) : QString(" ");
}
} // namespace
struct TerminalView::Impl {
    TerminalView *view;
    terminals::Session *session;
    VTerm *term;
    VTermScreen *screen;
    int rows = 24, columns = 80, cellHeight = 20, ascent = 15;
    qreal cellWidth = 9;
    QCache<QString, QStaticText> glyphs{2048};
    bool cursorVisible = true, alternate = false;
    int mouseMode = 0, trimmed = 0;
    qsizetype historyBytes = 0;
    std::deque<QVector<VTermScreenCell>> history;
    std::optional<QPoint> anchor, selectionEnd;
    QString preedit;
    bool selecting = false;
    VTermScreenCell cell(int row, int col) const {
        VTermScreenCell result{};
        result.width = 1;
        vterm_color_rgb(&result.fg, 224, 229, 236);
        vterm_color_rgb(&result.bg, 23, 28, 34);
        if (row >= 0 && row < int(history.size())) {
            if (col >= 0 && col < history[row].size())
                result = history[row][col];
        } else if (row >= int(history.size()))
            vterm_screen_get_cell(screen, VTermPos{row - int(history.size()), col}, &result);
        if (result.chars[0] == uint32_t(-1))
            result.width = 0;
        return result;
    }
    QPoint position(QPoint point) const {
        return QPoint(qBound(0, qFloor((point.x() - inset) / cellWidth), columns - 1),
                      view->verticalScrollBar()->value() +
                          qBound(0, (point.y() - inset) / cellHeight, rows - 1));
    }
    bool selected(int row, int col) const {
        if (!anchor || !selectionEnd)
            return false;
        auto a = qint64(anchor->y()) * columns + anchor->x(),
             b = qint64(selectionEnd->y()) * columns + selectionEnd->x(), p = qint64(row) * columns + col;
        return p >= qMin(a, b) && p <= qMax(a, b);
    }
    void range(bool tail, int previous = 0) {
        view->verticalScrollBar()->setRange(0, int(history.size()));
        view->verticalScrollBar()->setPageStep(rows);
        view->verticalScrollBar()->setValue(tail ? int(history.size()) : qMax(0, previous - trimmed));
        trimmed = 0;
    }
    explicit Impl(TerminalView *v)
        : view(v), session(new terminals::Session(v)), term(vterm_new(24, 80)),
          screen(vterm_obtain_screen(term)) {
        vterm_set_utf8(term, 1);
        vterm_screen_enable_altscreen(screen, 1);
        vterm_screen_enable_reflow(screen, true);
        vterm_screen_set_damage_merge(screen, VTERM_DAMAGE_SCROLL);
        VTermColor fg, bg;
        vterm_color_rgb(&fg, 224, 229, 236);
        vterm_color_rgb(&bg, 23, 28, 34);
        vterm_state_set_default_colors(vterm_obtain_state(term), &fg, &bg);
        static const VTermScreenCallbacks callbacks = {
            .damage =
                [](VTermRect, void *p) {
                    static_cast<Impl *>(p)->view->viewport()->update();
                    return 1;
                },
            .moverect = nullptr,
            .movecursor =
                [](VTermPos, VTermPos, int visible, void *p) {
                    auto s = static_cast<Impl *>(p);
                    s->cursorVisible = visible;
                    s->view->viewport()->update();
                    return 1;
                },
            .settermprop =
                [](VTermProp prop, VTermValue *value, void *p) {
                    auto s = static_cast<Impl *>(p);
                    if (prop == VTERM_PROP_CURSORVISIBLE)
                        s->cursorVisible = value->boolean;
                    if (prop == VTERM_PROP_ALTSCREEN)
                        s->alternate = value->boolean;
                    if (prop == VTERM_PROP_MOUSE)
                        s->mouseMode = value->number;
                    return 1;
                },
            .bell =
                [](void *) {
                    QApplication::beep();
                    return 1;
                },
            .resize = nullptr,
            .sb_pushline =
                [](int cols, const VTermScreenCell *cells, void *p) {
                    auto s = static_cast<Impl *>(p);
                    s->history.emplace_back(cells, cells + cols);
                    s->historyBytes += cols * sizeof(VTermScreenCell);
                    while (s->historyBytes > historyBudget || s->history.size() > 4000) {
                        s->historyBytes -= s->history.front().size() * sizeof(VTermScreenCell);
                        s->history.pop_front();
                        ++s->trimmed;
                        s->anchor.reset();
                        s->selectionEnd.reset();
                    }
                    return 1;
                },
            .sb_popline =
                [](int cols, VTermScreenCell *cells, void *p) {
                    auto s = static_cast<Impl *>(p);
                    if (s->history.empty())
                        return 0;
                    auto line = std::move(s->history.back());
                    s->history.pop_back();
                    s->historyBytes -= line.size() * sizeof(VTermScreenCell);
                    for (int c = 0; c < cols; ++c) {
                        cells[c] = {};
                        cells[c].width = 1;
                        if (c < line.size())
                            cells[c] = line[c];
                    }
                    return 1;
                },
            .sb_clear =
                [](void *p) {
                    auto s = static_cast<Impl *>(p);
                    s->history.clear();
                    s->historyBytes = 0;
                    return 1;
                }};
        vterm_screen_set_callbacks(screen, &callbacks, this);
        vterm_output_set_callback(
            term,
            [](const char *bytes, size_t size, void *p) {
                auto s = static_cast<Impl *>(p);
                QByteArray value(bytes, int(size));
                emit s->view->inputGenerated(value);
                if (s->session->process() && !s->session->write(value) && s->session->running())
                    emit s->view->error("终端输入缓冲区已满，请稍后重试。");
            },
            this);
        vterm_screen_reset(screen, 1);
    }
    ~Impl() { vterm_free(term); }
    void paste() {
        auto bytes = QApplication::clipboard()->text().toUtf8();
        if (bytes.size() > 1024 * 1024) {
            emit view->error("一次粘贴最多支持 1 MiB 文本。");
            return;
        }
        vterm_keyboard_start_paste(term);
        if (session->process())
            session->write(bytes);
        emit view->inputGenerated(bytes);
        vterm_keyboard_end_paste(term);
    }
    QString urlAt(QPoint point) const {
        auto pos = position(point);
        QString line;
        int offset = 0;
        for (int col = 0; col < columns; ++col) {
            if (col == pos.x())
                offset = line.size();
            auto value = cell(pos.y(), col);
            if (value.width > 0)
                line += text(value);
        }
        static QRegularExpression pattern(R"(https?://[^\s<>"']+)");
        auto matches = pattern.globalMatch(line);
        while (matches.hasNext()) {
            auto m = matches.next();
            if (offset >= m.capturedStart() && offset < m.capturedEnd())
                return m.captured().remove(QRegularExpression("[),.;]+$"));
        }
        return {};
    }
};
TerminalView::TerminalView(QWidget *parent)
    : QAbstractScrollArea(parent), impl(std::make_unique<Impl>(this)) {
    setObjectName("terminalScreen");
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(impl->session, &terminals::Session::output, this, &TerminalView::receive);
    connect(impl->session, &terminals::Session::error, this, &TerminalView::error);
    connect(impl->session, &terminals::Session::ended, this, &TerminalView::ended);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), qOverload<>(&QWidget::update));
    applyFont();
}
TerminalView::~TerminalView() = default;
void TerminalView::start(QString program, QStringList arguments, QString cwd, QProcessEnvironment env) {
    impl->session->start(program, arguments, cwd, env, impl->rows, impl->columns);
}
terminals::Session *TerminalView::session() const { return impl->session; }
void TerminalView::applyFont() {
    setFont(appearance::codeFont());
    QFontMetricsF metrics(font());
    impl->cellWidth = qMax(1.0, metrics.horizontalAdvance('M'));
    impl->cellHeight = qMax(1, qCeil(metrics.height()));
    impl->ascent = qCeil(metrics.ascent());
    impl->glyphs.clear();
    resizeEvent(nullptr);
}
void TerminalView::receive(const QByteArray &data) {
    bool tail = verticalScrollBar()->value() == verticalScrollBar()->maximum();
    int old = verticalScrollBar()->value();
    vterm_input_write(impl->term, data.constData(), size_t(data.size()));
    vterm_screen_flush_damage(impl->screen);
    impl->range(tail, old);
    viewport()->update();
}
void TerminalView::resizeEvent(QResizeEvent *event) {
    if (event)
        QAbstractScrollArea::resizeEvent(event);
    int rows = qBound(2, (viewport()->height() - 2 * inset) / impl->cellHeight, 500),
        columns = qBound(2, qFloor((viewport()->width() - 2 * inset) / impl->cellWidth), 1000);
    if (rows != impl->rows || columns != impl->columns) {
        bool tail = verticalScrollBar()->value() == verticalScrollBar()->maximum();
        int old = verticalScrollBar()->value();
        impl->rows = rows;
        impl->columns = columns;
        impl->anchor.reset();
        impl->selectionEnd.reset();
        vterm_set_size(impl->term, rows, columns);
        impl->session->resize(rows, columns);
        vterm_screen_flush_damage(impl->screen);
        impl->range(tail, old);
    }
    viewport()->update();
}
void TerminalView::paintEvent(QPaintEvent *) {
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), QColor(theme::canvas));
    const int top = verticalScrollBar()->value();
    // Paint backgrounds before any glyphs: fractional cell edges and italic
    // overhang must not be erased merely because ANSI colours split a run.
    for (bool backgrounds : {true, false}) {
        for (int row = 0; row < impl->rows; ++row) {
            int col = 0;
            while (col < impl->columns) {
                auto c = impl->cell(top + row, col);
                if (c.width == 0) {
                    ++col;
                    continue;
                }
                auto fg = color(impl->screen, c.fg), bg = color(impl->screen, c.bg);
                if (c.attrs.reverse)
                    qSwap(fg, bg);
                if (impl->selected(top + row, col)) {
                    bg = QColor("#365777");
                    fg = QColor(Qt::white);
                }
                auto font = this->font();
                font.setBold(c.attrs.bold);
                font.setItalic(c.attrs.italic);
                font.setUnderline(c.attrs.underline);
                font.setStrikeOut(c.attrs.strike);
                QList<QPair<int, QString>> cells;
                cells.append({col, c.attrs.conceal ? QString(" ") : text(c)});
                int width = qMax(1, int(c.width)), end = col + width;
                while (end < impl->columns && c.width == 1) {
                    auto next = impl->cell(top + row, end);
                    if (next.width != 1 || memcmp(&next.attrs, &c.attrs, sizeof(c.attrs)) ||
                        memcmp(&next.fg, &c.fg, sizeof(c.fg)) || memcmp(&next.bg, &c.bg, sizeof(c.bg)) ||
                        impl->selected(top + row, end) != impl->selected(top + row, col))
                        break;
                    cells.append({end, next.attrs.conceal ? QString(" ") : text(next)});
                    ++end;
                }
                QRectF rect(inset + col * impl->cellWidth, inset + row * impl->cellHeight,
                            (end - col) * impl->cellWidth, impl->cellHeight);
                if (backgrounds) {
                    painter.fillRect(rect, bg);
                    col = end;
                    continue;
                }
                painter.setPen(fg);
                painter.setFont(font);
                // Terminal cells, not text shaping or rounded font advances, determine positions.
                // Cache shaped cell text so ordinary output does not reshape each glyph on every paint.
                const auto fontKey = font.key() + QChar(0);
                const qreal top = rect.y() + impl->ascent - QFontMetricsF(font).ascent();
                for (const auto &[column, value] : cells) {
                    if (value == " " && !c.attrs.underline && !c.attrs.strike)
                        continue;
                    const auto key = fontKey + value;
                    auto glyph = impl->glyphs.object(key);
                    if (!glyph) {
                        glyph = new QStaticText(value);
                        glyph->setTextFormat(Qt::PlainText);
                        glyph->prepare(QTransform(), font);
                        impl->glyphs.insert(key, glyph);
                    }
                    painter.drawStaticText(QPointF(inset + column * impl->cellWidth, top), *glyph);
                }
                col = end;
            }
        }
    }
    VTermPos cursor;
    vterm_state_get_cursorpos(vterm_obtain_state(impl->term), &cursor);
    int row = int(impl->history.size()) + cursor.row - top;
    if (impl->cursorVisible && row >= 0 && row < impl->rows) {
        QRectF rect(inset + cursor.col * impl->cellWidth, inset + row * impl->cellHeight, impl->cellWidth,
                    impl->cellHeight);
        painter.setPen(QColor(theme::accent));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(rect.adjusted(0, 0, -1, -1));
        if (!impl->preedit.isEmpty()) {
            painter.setFont(font());
            painter.drawText(QPointF(rect.x(), rect.y() + impl->ascent), impl->preedit);
        }
    }
}
bool TerminalView::event(QEvent *e) {
    if (e->type() == QEvent::ShortcutOverride) {
        auto key = static_cast<QKeyEvent *>(e);
        if (!key->modifiers().testFlag(commandModifier) || key->matches(QKeySequence::Close) ||
            key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Paste) ||
            key->matches(QKeySequence::SelectAll)) {
            e->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(e);
}
void TerminalView::keyPressEvent(QKeyEvent *event) {
    // A modifier press precedes the actual shortcut and must preserve the selection.
    if (event->key() == Qt::Key_Control || event->key() == Qt::Key_Meta ||
        event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt) {
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Close) && event->modifiers().testFlag(commandModifier)) {
        if (closeRequested)
            closeRequested();
        return;
    }
    if ((event->matches(QKeySequence::Copy) && event->modifiers().testFlag(commandModifier)) ||
        (event->key() == Qt::Key_C && event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
        const auto text = selectedText();
        if (!text.isEmpty())
            QApplication::clipboard()->setText(text);
        return;
    }
    if (event->matches(QKeySequence::Paste) ||
        (event->key() == Qt::Key_V && event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
        impl->paste();
        return;
    }
    if (event->matches(QKeySequence::SelectAll) && event->modifiers().testFlag(commandModifier)) {
        impl->anchor = QPoint(0, 0);
        impl->selectionEnd = QPoint(impl->columns - 1, int(impl->history.size()) + impl->rows - 1);
        viewport()->update();
        return;
    }
    if (impl->session->process() && !impl->session->running())
        return;
    impl->anchor.reset();
    impl->selectionEnd.reset();
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    static const QHash<int, VTermKey> keys = {{Qt::Key_Return, VTERM_KEY_ENTER},
                                              {Qt::Key_Enter, VTERM_KEY_ENTER},
                                              {Qt::Key_Backspace, VTERM_KEY_BACKSPACE},
                                              {Qt::Key_Tab, VTERM_KEY_TAB},
                                              {Qt::Key_Backtab, VTERM_KEY_TAB},
                                              {Qt::Key_Escape, VTERM_KEY_ESCAPE},
                                              {Qt::Key_Up, VTERM_KEY_UP},
                                              {Qt::Key_Down, VTERM_KEY_DOWN},
                                              {Qt::Key_Left, VTERM_KEY_LEFT},
                                              {Qt::Key_Right, VTERM_KEY_RIGHT},
                                              {Qt::Key_Home, VTERM_KEY_HOME},
                                              {Qt::Key_End, VTERM_KEY_END},
                                              {Qt::Key_PageUp, VTERM_KEY_PAGEUP},
                                              {Qt::Key_PageDown, VTERM_KEY_PAGEDOWN},
                                              {Qt::Key_Delete, VTERM_KEY_DEL},
                                              {Qt::Key_Insert, VTERM_KEY_INS}};
    auto mods = modifiers(event->modifiers());
    if (event->key() == Qt::Key_Backtab)
        mods = VTermModifier(mods | VTERM_MOD_SHIFT);
    if (keys.contains(event->key()))
        vterm_keyboard_key(impl->term, keys.value(event->key()), mods);
    else if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F35)
        vterm_keyboard_key(impl->term, VTermKey(VTERM_KEY_FUNCTION(event->key() - Qt::Key_F1 + 1)), mods);
    else if (event->modifiers().testFlag(terminalControl) && event->key() >= Qt::Key_A &&
             event->key() <= Qt::Key_Z)
        vterm_keyboard_unichar(impl->term, uint32_t('a' + event->key() - Qt::Key_A), mods);
    else
        for (auto codepoint : event->text().toUcs4())
            vterm_keyboard_unichar(impl->term, codepoint, mods);
    event->accept();
    viewport()->update();
}
void TerminalView::inputMethodEvent(QInputMethodEvent *e) {
    impl->preedit = e->preeditString();
    if (!e->commitString().isEmpty())
        impl->session->write(e->commitString().toUtf8());
    e->accept();
    viewport()->update();
}
QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const {
    if (query == Qt::ImCursorRectangle) {
        VTermPos pos;
        vterm_state_get_cursorpos(vterm_obtain_state(impl->term), &pos);
        return QRectF(inset + pos.col * impl->cellWidth,
                      inset + (int(impl->history.size()) + pos.row - verticalScrollBar()->value()) *
                                  impl->cellHeight,
                      impl->cellWidth, impl->cellHeight);
    }
    return QAbstractScrollArea::inputMethodQuery(query);
}
void TerminalView::mousePressEvent(QMouseEvent *e) {
    setFocus();
    auto p = impl->position(e->position().toPoint());
    if (impl->mouseMode && !e->modifiers().testFlag(Qt::ShiftModifier)) {
        vterm_mouse_move(impl->term, p.y() - verticalScrollBar()->value(), p.x(), modifiers(e->modifiers()));
        vterm_mouse_button(impl->term,
                           e->button() == Qt::LeftButton     ? 1
                           : e->button() == Qt::MiddleButton ? 2
                                                             : 3,
                           true, modifiers(e->modifiers()));
        return;
    }
    if (e->button() == Qt::LeftButton) {
        impl->anchor = p;
        impl->selectionEnd = p;
        impl->selecting = true;
        viewport()->update();
    }
}
void TerminalView::mouseMoveEvent(QMouseEvent *e) {
    auto p = impl->position(e->position().toPoint());
    if (impl->selecting) {
        impl->selectionEnd = p;
        viewport()->update();
    } else if (impl->mouseMode && !e->modifiers().testFlag(Qt::ShiftModifier))
        vterm_mouse_move(impl->term, p.y() - verticalScrollBar()->value(), p.x(), modifiers(e->modifiers()));
    viewport()->setCursor(!impl->urlAt(e->position().toPoint()).isEmpty() ? Qt::PointingHandCursor
                                                                          : Qt::IBeamCursor);
}
void TerminalView::mouseReleaseEvent(QMouseEvent *e) {
    if (impl->mouseMode && !e->modifiers().testFlag(Qt::ShiftModifier)) {
        vterm_mouse_button(impl->term,
                           e->button() == Qt::LeftButton     ? 1
                           : e->button() == Qt::MiddleButton ? 2
                                                             : 3,
                           false, modifiers(e->modifiers()));
        return;
    }
    if (e->button() == Qt::LeftButton) {
        auto p = impl->position(e->position().toPoint());
        if (impl->anchor && *impl->anchor == p) {
            auto url = impl->urlAt(e->position().toPoint());
            if (!url.isEmpty())
                QDesktopServices::openUrl(QUrl(url));
        }
        impl->selecting = false;
    }
}
void TerminalView::wheelEvent(QWheelEvent *e) {
    if (impl->mouseMode && !e->modifiers().testFlag(Qt::ShiftModifier)) {
        for (int n = 0; n < qMax(1, qAbs(e->angleDelta().y()) / 120); ++n)
            vterm_mouse_button(impl->term, e->angleDelta().y() > 0 ? 4 : 5, true, modifiers(e->modifiers()));
        e->accept();
    } else
        QAbstractScrollArea::wheelEvent(e);
}
void TerminalView::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    auto copy = menu.addAction("Copy", this, [this] { QApplication::clipboard()->setText(selectedText()); });
    copy->setEnabled(!selectedText().isEmpty());
    auto paste = menu.addAction("Paste", this, [this] { impl->paste(); });
#ifdef Q_OS_MACOS
    copy->setShortcut(QKeySequence::Copy);
    paste->setShortcut(QKeySequence::Paste);
#else
    copy->setShortcut(QKeySequence("Ctrl+Shift+C"));
    paste->setShortcut(QKeySequence("Ctrl+Shift+V"));
#endif
    menu.addSeparator();
    menu.addAction("Clear scrollback", this, [this] {
        impl->history.clear();
        impl->historyBytes = 0;
        impl->anchor.reset();
        impl->selectionEnd.reset();
        impl->range(true);
        viewport()->update();
    });
    menu.exec(e->globalPos());
}
QString TerminalView::screenText() const {
    QStringList lines;
    for (int row = 0; row < int(impl->history.size()) + impl->rows; ++row) {
        QString line;
        for (int col = 0; col < impl->columns; ++col) {
            auto value = impl->cell(row, col);
            if (value.width > 0)
                line += text(value);
        }
        while (line.endsWith(' '))
            line.chop(1);
        lines << line;
    }
    return lines.join('\n');
}
QString TerminalView::selectedText() const {
    if (!impl->anchor || !impl->selectionEnd)
        return {};
    QPoint a = *impl->anchor, b = *impl->selectionEnd;
    if (a.y() > b.y() || (a.y() == b.y() && a.x() > b.x()))
        qSwap(a, b);
    QStringList lines;
    for (int row = a.y(); row <= b.y(); ++row) {
        QString line;
        for (int col = row == a.y() ? a.x() : 0; col <= (row == b.y() ? b.x() : impl->columns - 1); ++col) {
            auto value = impl->cell(row, col);
            if (value.width > 0)
                line += text(value);
        }
        while (line.endsWith(' '))
            line.chop(1);
        lines << line;
    }
    return lines.join('\n');
}
