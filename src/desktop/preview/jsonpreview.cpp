// SPDX-License-Identifier: GPL-3.0-only
#include "common/horizontalscroll.h"
#include "jsonpreview.h"
#include "common/appearance.h"

namespace previews {
using namespace jsonview;
namespace {
QColor color(Kind kind) {
    switch (kind) {
    case Kind::String: return QColor("#85c994");
    case Kind::Number: return QColor("#6dc7d0");
    case Kind::Boolean: return QColor("#eab37c");
    case Kind::Null: return QColor("#bf98d6");
    default: return QColor(theme::muted);
    }
}
QString display(const Node &node) {
    if (node.kind == Kind::Object) return QString("{ %1 }").arg(node.children.size());
    if (node.kind == Kind::Array) return QString("[ %1 ]").arg(node.children.size());
    if (node.kind == Kind::String) {
        auto text = node.value;
        if (text.isEmpty()) return "\"\"";
        text.replace('\n', "\\n").replace('\r', "\\r").replace('\t', "\\t");
        return node.value.front().isSpace() || node.value.back().isSpace() ? '"' + text + '"' : text;
    }
    return node.value;
}
} // namespace

// Indexes refer to immutable snapshot offsets. No widget or item per JSON value.
class JsonTree final : public QAbstractItemModel {
  public:
    explicit JsonTree(QObject *parent) : QAbstractItemModel(parent) {}
    Document doc;
    void replace(Document next) {
        beginResetModel();
        doc = std::move(next);
        endResetModel();
    }
    QModelIndex at(int id, int column = 0) const {
        return id < 0 ? QModelIndex{} : createIndex(doc.nodes[id].row, column, quintptr(id));
    }
    // Closing delimiters occupy a virtual last row, outside the document's node IDs.
    bool closing(const QModelIndex &i) const { return i.internalId() >= quintptr(doc.nodes.size()); }
    QModelIndex index(int row, int column, const QModelIndex &parent) const override {
        if (!hasIndex(row, column, parent)) return {};
        if (!parent.isValid()) return at(0);
        const auto &children = doc.nodes[parent.internalId()].children;
        if (row == children.size()) return createIndex(row, 0, parent.internalId() + doc.nodes.size());
        return at(children[row]);
    }
    QModelIndex parent(const QModelIndex &index) const override {
        if (!index.isValid()) return {};
        if (closing(index)) return at(index.internalId() - doc.nodes.size());
        return at(doc.nodes[index.internalId()].parent);
    }
    int columnCount(const QModelIndex &) const override { return 1; }
    int rowCount(const QModelIndex &parent) const override {
        if (!parent.isValid()) return doc.nodes.isEmpty() ? 0 : 1;
        if (parent.column() || closing(parent)) return 0;
        int size = doc.nodes[parent.internalId()].children.size();
        return size ? size + 1 : 0;
    }
    Qt::ItemFlags flags(const QModelIndex &index) const override {
        if (!index.isValid() || closing(index)) return Qt::NoItemFlags;
        auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        const auto &node = doc.nodes[index.internalId()];
        if (!node.container() || node.keyBegin >= 0) flags |= Qt::ItemIsEditable;
        return flags;
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid()) return {};
        if (closing(index)) {
            if (role != Qt::DisplayRole) return {};
            return doc.nodes[index.internalId() - doc.nodes.size()].kind == Kind::Array ? "]" : "}";
        }
        const auto &node = doc.nodes[index.internalId()];
        if (role == Qt::UserRole + 1 && node.container())
            return node.kind == Kind::Array ? "[" : "{";
        if (role == Qt::ForegroundRole) return color(node.kind);
        if (role == Qt::UserRole) return display(node);
        if (role == Qt::DisplayRole) {
            if (node.parent < 0) return {};
            if (doc.nodes[node.parent].kind == Kind::Array)
                return "[" + node.key + "]";
            return node.key.isEmpty() ? QString("\"\"") : node.key;
        }
        if (role == Qt::ToolTipRole) {
            const auto text = doc.path(index.internalId()) + " · " + display(node);
            return "<pre>" + text.left(512).toHtmlEscaped() + "</pre>";
        }
        return {};
    }
};

namespace {
class InlineValue final : public QStyledItemDelegate {
    static constexpr auto separator = " :";
    static constexpr int valueGap = 12;
    QTreeView *tree;
    mutable QFontMetrics measured;
    mutable QHash<quintptr, int> widths;

    int keyWidth(const QModelIndex &index, const QFontMetrics &metrics) const {
        if (metrics != measured) {
            measured = metrics;
            widths.clear();
        }
        const auto parent = index.parent();
        const auto id = parent.internalId();
        auto cached = widths.constFind(id);
        if (cached != widths.cend()) return cached.value();

        // Measure each expanded group once. Outliers keep their natural width.
        const auto model = static_cast<const JsonTree *>(index.model());
        const int limit = metrics.horizontalAdvance('0') * 20;
        int width = 0;
        for (int child : model->doc.nodes[id].children) {
            const int advance = metrics.horizontalAdvance(model->at(child).data().toString());
            if (advance <= limit) width = qMax(width, advance);
        }
        widths.insert(id, width);
        return width;
    }

  public:
    explicit InlineValue(QTreeView *view)
        : QStyledItemDelegate(view), tree(view), measured(view->font()) {
        connect(view->model(), &QAbstractItemModel::modelReset, this, [this] { widths.clear(); });
    }
    bool rename = false;
    bool whole = false;
    QPersistentModelIndex selectedKey;
    struct Selection {
        int begin = 0, end = 0;
        bool pair = false;
        bool active() const { return end > begin; }
        QString replaced(const Node &node, bool key, const QString &text) const {
            if (!active()) return text;
            auto original = key ? node.key : node.value;
            return original.replace(begin, end - begin, text);
        }
    } selection;

    int valueOffset(const QModelIndex &index, int width, const QFontMetrics &metrics) const {
        if (!index.parent().isValid()) return 0;
        const int key = qMax(metrics.horizontalAdvance(index.data().toString()),
                             qMin(keyWidth(index, metrics), (width - 11) * 2 / 5));
        return key + metrics.horizontalAdvance(separator) + valueGap;
    }

    void drag(const QModelIndex &index, int from, int to) {
        auto rect = tree->visualRect(index);
        const bool key = selectedKey == index;
        const QFontMetrics metrics(tree->font(), tree);
        const int left = rect.left() + 3;
        const int valueX = left + valueOffset(index, rect.width(), metrics);
        const auto &node = static_cast<const JsonTree *>(index.model())->doc.nodes[index.internalId()];
        if (node.keyBegin >= 0 && ((key && to >= valueX) ||
            (!key && from >= valueX && to <= left + metrics.horizontalAdvance(index.data().toString())))) {
            selection = {0, 0, true};
            tree->viewport()->update(rect);
            return;
        }
        if (!key && node.container()) {
            selection = {};
            tree->viewport()->update(rect);
            return;
        }
        const int origin = key ? left : valueX;
        const auto text = index.data(key ? Qt::DisplayRole : Qt::UserRole).toString();
        QTextLayout layout(text, tree->font(), tree);
        layout.beginLayout();
        auto line = layout.createLine();
        layout.endLayout();
        if (!line.isValid()) return;
        const int a = line.xToCursor(from - origin), b = line.xToCursor(to - origin);
        selection = {qMin(a, b), qMax(a, b)};
        tree->viewport()->update(rect);
    }

    // Map displayed escapes and optional surrounding quotes back to the decoded string.
    Selection range(const Node &node, bool key) const {
        if (key || node.kind != Kind::String) return selection;
        const auto &value = node.value;
        if (value.isEmpty()) return {};
        int pos = value.front().isSpace() || value.back().isSpace() ? 1 : 0;
        Selection result;
        for (int i = 0; i < value.size() && pos < selection.end; ++i) {
            const auto ch = value[i];
            pos += ch == '\n' || ch == '\t' || ch == '\r' ? 2 : 1;
            if (pos <= selection.begin) ++result.begin;
            ++result.end;
        }
        return result;
    }
    mutable QPointer<QLineEdit> field;
    bool onKey(const QModelIndex &index, QPoint point) const {
        const auto model = static_cast<const JsonTree *>(index.model());
        if (!index.isValid() || model->closing(index) || model->doc.nodes[index.internalId()].keyBegin < 0)
            return false;
        const int x = point.x() - tree->visualRect(index).left() - 3;
        return x >= 0 && x < QFontMetrics(tree->font(), tree).horizontalAdvance(index.data().toString());
    }
    std::function<void(QModelIndex, bool, QString)> commit;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override {
        field = new QLineEdit(parent);
        field->setObjectName("jsonField");
        field->setProperty("rename", rename);
        field->setMaxLength(maxBytes);
        field->setFont(tree->font());
        field->setStyleSheet("QLineEdit { padding:0 3px; min-height:0; }");
        return field;
    }
    void setEditorData(QWidget *editor, const QModelIndex &index) const override {
        const auto &node = static_cast<const JsonTree *>(index.model())->doc.nodes[index.internalId()];
        auto field = static_cast<QLineEdit *>(editor);
        field->setText(field->property("rename").toBool() ? node.key : node.value);
        field->selectAll();
    }
    void setModelData(QWidget *editor, QAbstractItemModel *, const QModelIndex &index) const override {
        auto field = static_cast<QLineEdit *>(editor);
        if (field->isModified()) commit(index, field->property("rename").toBool(), field->text());
    }
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &opt,
                              const QModelIndex &index) const override {
        auto rect = opt.rect;
        if (editor->property("rename").toBool()) {
            const QFontMetrics metrics(tree->font(), tree);
            rect.setWidth(qMin(rect.width(), qMax(96, metrics.horizontalAdvance(index.data().toString()) + 18)));
        } else if (index.parent().isValid()) {
            QFontMetrics metrics(tree->font(), tree);
            rect.setLeft(rect.left() + qBound(0, valueOffset(index, rect.width(), metrics),
                                              qMax(0, rect.width() - 90)));
        }
        editor->setGeometry(rect);
    }
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override {
        const QFontMetrics metrics(tree->font(), tree);
        if (static_cast<const JsonTree *>(index.model())->closing(index))
            return {metrics.horizontalAdvance('}') + 12, metrics.height() + 3};
        const int offset = valueOffset(index, tree->header()->maximumSectionSize(), metrics);
        return {offset + metrics.horizontalAdvance(index.data(Qt::UserRole).toString()) + 16,
                metrics.height() + 3};
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        auto opt = option;
        initStyleOption(&opt, index);
        const QString key = opt.text;
        const bool closing = static_cast<const JsonTree *>(index.model())->closing(index);
        const bool selected = opt.state.testFlag(QStyle::State_Selected);
        opt.state &= ~QStyle::State_Selected;
        opt.text.clear();
        opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        p->save();
        if (whole) p->fillRect(opt.rect, QColor("#355780"));
        const auto font = tree->font();
        const QFontMetrics metrics(font, tree);
        p->setFont(font);
        auto rect = opt.rect.adjusted(3 - (closing ? tree->indentation() : 0), 0, -8, 0);
        p->setClipRect(rect, Qt::IntersectClip);
        auto draw = [&](const QString &text, QColor ink, bool highlight = false) {
            if (rect.width() <= 0) return;
            if (highlight && selected && !whole && !selection.pair) {
                if (selection.active()) {
                    QTextLayout layout(text, font, tree);
                    layout.beginLayout();
                    auto line = layout.createLine();
                    layout.endLayout();
                    if (line.isValid()) {
                        QTextLayout::FormatRange mark;
                        mark.start = selection.begin;
                        mark.length = selection.end - selection.begin;
                        mark.format.setBackground(QColor("#355780"));
                        p->setPen(ink);
                        layout.draw(p, QPointF(rect.left(), rect.top() + (rect.height() - line.height()) / 2),
                                    {mark});
                    }
                    rect.setLeft(rect.left() + metrics.horizontalAdvance(text));
                    return;
                }
                auto region = rect;
                region.setWidth(metrics.horizontalAdvance(text));
                p->fillRect(region.adjusted(-2, 1, 2, -1), QColor("#355780"));
            }
            p->setPen(ink);
            p->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                        metrics.elidedText(text, Qt::ElideRight, rect.width()));
            rect.setLeft(rect.left() + metrics.horizontalAdvance(text));
        };
        const QColor punctuation("#8994a3");
        if (closing) draw(key, punctuation);
        else {
            const auto open = index.data(Qt::UserRole + 1).toString();
            const bool expanded = !open.isEmpty() && tree->isExpanded(index);
            const auto value = expanded ? open : index.data(Qt::UserRole).toString();
            if (selected && !whole && selection.pair) {
                auto region = rect;
                region.setWidth(valueOffset(index, opt.rect.width(), metrics) + metrics.horizontalAdvance(value));
                p->fillRect(region.adjusted(0, 1, 2, -1), QColor("#355780"));
            }
            if (!key.isEmpty()) {
                const int stop = rect.left() + valueOffset(index, opt.rect.width(), metrics);
                draw(key, QColor("#d0d7e0"), selectedKey == index);
                rect.setLeft(stop - valueGap - metrics.horizontalAdvance(separator));
                draw(separator, punctuation);
                rect.setLeft(stop);
            }
            draw(value, expanded ? punctuation : index.data(Qt::ForegroundRole).value<QColor>(), selectedKey != index);
        }
        p->restore();
    }
};
} // namespace

JsonPreview::JsonPreview(QToolBar *bar, QHBoxLayout *row) {
    setObjectName("jsonPreview");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 2, 0, 0);
    const int first = bar->actions().size();
    bar->addSeparator();
    tools = new PreviewTools(tree, bar);
    row->addWidget(tools);
    tools->query->setObjectName("jsonSearch");
    tools->query->setPlaceholderText("搜索键或值");
    tools->select = [this](int id) { select(id); };
    treeActions = bar->actions().mid(first);
    layout->addWidget(pages, 1);
    model = new JsonTree(this);
    tree->setObjectName("jsonTree");
    tree->setModel(model);
    tree->setProperty("role", "panelMain");
    tree->setStyleSheet(QString("QTreeView#jsonTree::item:selected { background:%1; }").arg(theme::content));
    tree->setUniformRowHeights(true);
    tree->setIndentation(22);
    tree->setFrameShape(QFrame::NoFrame);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->setHeaderHidden(true);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    HorizontalScroll::install(tree);
    tree->header()->setStretchLastSection(false);
    tree->header()->setResizeContentsPrecision(-1);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto delegate = new InlineValue(tree);
    tree->setItemDelegate(delegate);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->setExpandsOnDoubleClick(false);
    tree->viewport()->installEventFilter(this);
    connect(model, &QAbstractItemModel::modelReset, delegate, [delegate] { delegate->whole = false; delegate->selection = {}; });
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, delegate,
            [this, delegate](QModelIndex index) {
        delegate->selection = {};
        if (delegate->selectedKey != index) delegate->selectedKey = QModelIndex{};
        if (delegate->whole) {
            delegate->whole = false;
            tree->viewport()->update();
        }
    });
    delegate->commit = [this](QModelIndex index, bool rename, QString text) {
        applyEdit(index, rename, text);
    };
    connect(tree, &QTreeView::doubleClicked, this, [this, delegate](QModelIndex index) {
        if (model->closing(index)) return;
        if (delegate->selectedKey == index) editField(index, true);
        else if (model->doc.nodes[index.internalId()].container())
            tree->setExpanded(index, !tree->isExpanded(index));
        else editField(index, false);
    });
    pages->addWidget(tree);
    error->setObjectName("jsonError");
    error->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    pages->addWidget(error);
    connect(tree, &QTreeView::customContextMenuRequested, this, &JsonPreview::contextMenu);
    connect(error, &QToolButton::clicked, this, [this] {
        if (reveal && model->doc.line >= 0) reveal(model->doc.line, model->doc.column);
    });
    connect(tools->query, &QLineEdit::textChanged, this, &JsonPreview::search);
    for (auto button : {tools->caseSensitive, tools->wholeWord})
        connect(button, &QToolButton::toggled, this, &JsonPreview::search);
    task = new LatestTask<QString, Document>(this, QThreadPool::globalInstance(),
        [](QString text, processes::Cancellation) { return parse(std::move(text)); });
    task->completed = [this](Document doc) { install(std::move(doc)); };
    applyFont();
}

void JsonPreview::showTools(bool visible) {
    tools->setVisible(visible);
    for (auto action : treeActions) action->setVisible(visible);
}

void JsonPreview::applyFont() {
    auto font = appearance::codeFont();
    if (!QFontInfo(font).fixedPitch()) {
        font.setFamilies({"Menlo", "Consolas", "DejaVu Sans Mono"});
        font.setStyleHint(QFont::Monospace);
    }
    tree->setFont(font);
}

void JsonPreview::invalidate() {
    task->invalidate();
    editedId = -1;
    tree->setEnabled(false);
    if (availabilityChanged) availabilityChanged(false);
    error->setEnabled(false);
}
void JsonPreview::render(const QString &, const QString &text) {
    invalidate();
    task->submit(text);
}

void JsonPreview::install(Document doc) {
    // Match siblings locally so a long parent key is never copied into every descendant.
    QVector<int> expanded;
    const bool first = model->doc.nodes.isEmpty();
    auto remember = [&](auto &self, int oldId, int nextId) -> void {
        const auto &oldNode = model->doc.nodes[oldId];
        const auto &nextNode = doc.nodes[nextId];
        if (oldNode.kind != nextNode.kind || !tree->isExpanded(model->at(oldId))) return;
        expanded.append(nextId);
        QHash<QString, int> branches;
        for (int child : oldNode.children)
            if (model->doc.nodes[child].container())
                branches.insert(model->doc.nodes[child].key, child);
        if (branches.isEmpty()) return;
        for (int child : nextNode.children) {
            int previous = child == editedId && editedKey ? child : branches.value(doc.nodes[child].key, -1);
            if (previous >= 0) self(self, previous, child);
        }
    };
    if (!first && !doc.nodes.isEmpty()) remember(remember, 0, 0);
    int scroll = tree->verticalScrollBar()->value();
    model->replace(std::move(doc));
    const auto &data = model->doc;
    bool valid = data.error.isEmpty();
    tree->setEnabled(valid);
    if (availabilityChanged) availabilityChanged(valid);
    if (valid && hasFocus()) tree->setFocus();
    error->setEnabled(data.line >= 0 && bool(reveal));
    if (valid) {
        if (first) tree->expandToDepth(data.nodes.size() <= 500 ? 128 : 1);
        else for (int id : expanded) tree->expand(model->at(id));
        if (editedId >= 0 && editedId < data.nodes.size()) {
            tree->setCurrentIndex(model->at(editedId));
            if (editedKey) static_cast<InlineValue *>(tree->itemDelegate())->selectedKey = model->at(editedId);
        }
        tree->verticalScrollBar()->setValue(scroll);
    } else {
        auto location = data.line < 0 ? QString{} :
            QString("第 %1 行，第 %2 列 · ").arg(data.line + 1).arg(data.column + 1);
        error->setText(location + data.error);
        error->setToolTip(error->isEnabled() ? "点击定位到源码" : data.error);
    }
    pages->setCurrentWidget(valid ? static_cast<QWidget *>(tree) : error);
    search();
}

const Document &JsonPreview::snapshot() const { return model->doc; }

void JsonPreview::resetDocument() {
    invalidate();
    model->replace({});
    tools->query->clear();
    tools->setMatches({});
    pages->setCurrentWidget(tree);
}

void JsonPreview::focusTree() {
    if (tree->isEnabled()) tree->setFocus();
    else setFocus();
}
bool JsonPreview::focusSearch() {
    tools->query->setFocus();
    tools->query->selectAll();
    return true;
}
void JsonPreview::search() {
    QVector<int> matches;
    const auto needle = tools->query->text();
    if (needle.isEmpty()) return tools->setMatches({});
    const auto sensitivity = tools->caseSensitive->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
    const bool wholeWord = tools->wholeWord->isChecked();
    QRegularExpression word;
    if (wholeWord) {
        word.setPattern(R"((?<![\p{L}\p{N}_]))" + QRegularExpression::escape(needle) + R"((?![\p{L}\p{N}_]))");
        if (sensitivity == Qt::CaseInsensitive)
            word.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
    }
    auto contains = [&](const QString &text) {
        return wholeWord ? text.contains(word) : text.contains(needle, sensitivity);
    };
    const auto &nodes = model->doc.nodes;
    for (int id = 0; id < nodes.size(); ++id) {
        const auto &node = nodes[id];
        if ((id && contains(node.key)) || contains(node.value))
            matches.append(id);
    }
    tools->setMatches(std::move(matches));
}

void JsonPreview::select(int id) {
    auto index = model->at(id);
    for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
        tree->expand(parent);
    tree->setCurrentIndex(index);
    tree->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

void JsonPreview::editField(const QModelIndex &index, bool rename) {
    if (!index.isValid() || !tree->isEnabled() || model->closing(index)) return;
    const auto &node = model->doc.nodes[index.internalId()];
    if (rename ? node.keyBegin < 0 : node.container()) return;
    auto delegate = static_cast<InlineValue *>(tree->itemDelegate());
    delegate->whole = false;
    delegate->selectedKey = rename ? index : QModelIndex{};
    delegate->selection = {};
    delegate->rename = rename;
    tree->edit(index);
}

void JsonPreview::applyEdit(const QModelIndex &index, bool rename, const QString &text) {
    if (!index.isValid() || !tree->isEnabled() || model->closing(index)) return;
    const auto &node = model->doc.nodes[index.internalId()];
    if (rename ? node.key == text : !node.container() && node.value == text) return;
    const int id = index.internalId();
    auto change = model->doc.edit(id, rename, text);
    const bool focused = tree->hasFocus() || tree->isAncestorOf(QApplication::focusWidget());
    if (edited) edited(change);
    if (change.error.isEmpty()) {
        editedId = id;
        editedKey = rename;
        if (focused && isVisible()) setFocus();
    }
}

bool JsonPreview::eventFilter(QObject *obj, QEvent *event) {
    if (obj != tree->viewport()) return false;
    if (event->type() == QEvent::Resize)
        tree->header()->setMinimumSectionSize(tree->viewport()->width());
    auto delegate = static_cast<InlineValue *>(tree->itemDelegate());
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
        auto mouse = static_cast<QMouseEvent *>(event);
        pressPoint = mouse->position().toPoint();
        const auto index = tree->indexAt(pressPoint);
        const bool key = delegate->onKey(index, pressPoint);
        const bool keep = mouse->button() == Qt::RightButton && index == tree->currentIndex() &&
                          key == (delegate->selectedKey == index);
        delegate->whole = false;
        if (!keep) delegate->selection = {};
        delegate->selectedKey = key ? index : QModelIndex{};
        pressed = mouse->button() == Qt::LeftButton && event->type() == QEvent::MouseButtonPress
                      ? index : QModelIndex{};
        tree->viewport()->update();
    } else if (event->type() == QEvent::MouseMove && pressed.isValid()) {
        auto mouse = static_cast<QMouseEvent *>(event);
        const auto point = mouse->position().toPoint();
        if (!(mouse->buttons() & Qt::LeftButton) || model->closing(pressed)) return false;
        if (pressed != tree->currentIndex() || !tree->selectionModel()->isSelected(pressed)) return false;
        delegate->drag(pressed, pressPoint.x(), point.x());
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease) pressed = QModelIndex{};
    return false;
}

bool JsonPreview::handleKey(QKeyEvent *key) {
    auto delegate = static_cast<InlineValue *>(tree->itemDelegate());
    if (key->matches(QKeySequence::SelectAll)) {
        delegate->selection = {};
        delegate->whole = true;
        delegate->selectedKey = QModelIndex{};
        tree->viewport()->update();
        return true;
    }
    if (key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete) {
        if (delegate->whole && edited)
            edited({0, int(model->doc.text.size()), {}, {}});
        return true;
    }
    if (delegate->whole) {
        if (key->matches(QKeySequence::Copy)) {
            QApplication::clipboard()->setText(model->doc.text);
            return true;
        }
        if (key->matches(QKeySequence::Paste)) return false;
        if (key->key() == Qt::Key_Escape) {
            delegate->whole = false;
            tree->clearSelection();
            tree->viewport()->update();
            return true;
        }
    }
    const auto index = tree->currentIndex();
    if (!index.isValid() || model->closing(index) || !tree->selectionModel()->isSelected(index)) return false;
    const int id = index.internalId();
    const auto &node = model->doc.nodes[id];
    if (delegate->selection.pair) {
        if (key->matches(QKeySequence::Copy)) {
            QApplication::clipboard()->setText(model->doc.member(id));
            return true;
        }
        if (key->matches(QKeySequence::Paste)) {
            if (edited) edited({0, 0, {}, "请单击键名或值后粘贴"});
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            delegate->selection = {};
            tree->viewport()->update();
            return true;
        }
    }
    const bool rename = delegate->selectedKey == index;
    const auto range = delegate->range(node, rename);
    if (key->matches(QKeySequence::Copy)) {
        auto text = rename ? node.key : node.kind == Kind::String ? node.value : model->doc.raw(id);
        if (range.active()) text = text.mid(range.begin, range.end - range.begin);
        QApplication::clipboard()->setText(text);
    } else if (key->matches(QKeySequence::Paste)) {
        if (auto data = QApplication::clipboard()->mimeData(); data && data->hasText()) {
            applyEdit(index, rename, range.replaced(node, rename, data->text()));
        }
    } else if (key->key() == Qt::Key_Escape && delegate->selection.active()) {
        delegate->selection = {};
        tree->viewport()->update();
    } else if (key->key() == Qt::Key_F2 || key->key() == Qt::Key_Return) {
        // Return from the inline editor can propagate before Qt closes it.
        if (!delegate->field || !delegate->field->isVisible())
            editField(index, rename || node.container());
    } else return false;
    return true;
}

void JsonPreview::contextMenu(QPoint point) {
    auto index = tree->indexAt(point);
    if (!index.isValid() || model->closing(index)) return;
    tree->setCurrentIndex(index);
    const int id = index.internalId();
    auto menu = new QMenu(tree);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const QPersistentModelIndex target(index);
    const auto &node = model->doc.nodes[id];
    if (!node.container())
        menu->addAction("编辑值", this, [this, target] { editField(target, false); });
    if (node.keyBegin >= 0)
        menu->addAction("修改键名", this, [this, target] { editField(target, true); });
    const auto clipboard = QApplication::clipboard()->mimeData();
    auto delegate = static_cast<InlineValue *>(tree->itemDelegate());
    const bool rename = delegate->onKey(index, point);
    const auto range = delegate->range(node, rename);
    if (range.active()) {
        const auto part = (rename ? node.key : node.value).mid(range.begin, range.end - range.begin);
        menu->addAction("复制选中文字", menu, [part] { QApplication::clipboard()->setText(part); });
    }
    const auto label = range.active() ? "替换选中文字" : rename ? "粘贴键名" : "粘贴值";
    menu->addAction(label, this, [this, target, rename, range] {
        if (!target.isValid()) return;
        if (auto data = QApplication::clipboard()->mimeData(); data && data->hasText()) {
            const auto &node = model->doc.nodes[target.internalId()];
            applyEdit(target, rename, range.replaced(node, rename, data->text()));
        }
    })->setEnabled(clipboard && clipboard->hasText());
    menu->addSeparator();
    auto copy = [menu, doc = model->doc, id](QString label, auto extract) {
        menu->addAction(label, menu, [doc, id, extract] {
            QApplication::clipboard()->setText(extract(doc, id));
        });
    };
    if (node.keyBegin >= 0) copy("复制键值对", [](const Document &d, int i) { return d.member(i); });
    if (id) copy("复制键", [](const Document &d, int i) { return d.nodes[i].key; });
    copy("复制值", [](const Document &d, int i) {
        return d.nodes[i].kind == Kind::String ? d.nodes[i].value : d.raw(i);
    });
    copy("复制 JSON", [](const Document &d, int i) { return d.formatted(i); });
    copy("复制路径", [](const Document &d, int i) { return d.path(i); });
    menu->popup(tree->viewport()->mapToGlobal(point));
}

} // namespace previews
