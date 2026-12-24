// SPDX-License-Identifier: GPL-3.0-only
#include "openapipreview.h"
#include "textpreview.h"
#include "common/horizontalscroll.h"
#include "common/appearance.h"
#include <QtWidgets>

namespace previews {
namespace {
// A read-only outline of block mappings. Never resolve tags, aliases or external references.
struct Field {
    QString key, value;
    int indent, line;
};
QString unquote(QString text) {
    if (text.size() >= 2 && (text.front() == '"' || text.front() == '\'') && text.front() == text.back())
        return text.mid(1, text.size() - 2);
    return text;
}
std::optional<Field> field(QStringView line, int number) {
    auto text = line.trimmed();
    if (text.isEmpty() || text.startsWith('#')) return {};
    const int indent = int(text.data() - line.data());
    QChar quote;
    qsizetype colon = -1;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        if (!quote.isNull()) {
            if (c == '\\' && quote == '"') ++i;
            else if (c == quote) quote = {};
        } else if (c == '#' && (!i || text[i - 1].isSpace())) {
            text = text.first(i);
            break;
        } else if ((c == '\'' || c == '"') && (!i || text[i - 1].isSpace())) {
            quote = c;
        } else if (c == ':' && colon < 0 && (i + 1 == text.size() || text[i + 1].isSpace())) {
            colon = i;
        }
    }
    if (colon <= 0) return {};
    return Field{unquote(text.first(colon).trimmed().toString()),
                 unquote(text.sliced(colon + 1).trimmed().toString()), indent, number};
}

struct Entry {
    QString name, method, summary;
    int start, end;
};
struct Outline {
    QString title, version, spec;
    QList<Entry> operations, schemas;
};
// Resolve JSON Pointer segments against their parent mapping, including forward references.
class References {
    QHash<QPair<int, QString>, int> children;
    QList<Field> refs;
  public:
    void add(int parent, const Field &f) {
        if ((f.key == "$ref" || f.key == "- $ref") && f.value.contains("#/"))
            refs.append(f);
        auto key = qMakePair(parent, f.key);
        children.insert(key, children.contains(key) ? -1 : f.line);
    }
    int locate(const QString &fragment) const {
        if (!fragment.startsWith("#/")) return -1;
        int target = -1;
        const auto pointer = QUrl::fromPercentEncoding(fragment.mid(2).toUtf8());
        for (auto part : QStringTokenizer(pointer, u'/')) {
            auto key = part.toString().replace("~1", "/").replace("~0", "~");
            target = children.value({target, key}, -1);
            if (target < 0) break;
        }
        return target;
    }
    SourceLinks resolve(const QStringList &lines) const {
        SourceLinks result;
        for (const auto &ref : refs) {
            const auto hash = ref.value.indexOf('#');
            const auto fragment = ref.value.mid(hash);
            if (!fragment.startsWith("#/")) continue;
            const auto file = QUrl::fromPercentEncoding(ref.value.left(hash).toUtf8());
            int target = -1;
            if (file.isEmpty()) {
                target = locate(fragment);
                if (target < 0) continue;
            } else {
                const auto ext = QFileInfo(file).suffix().toLower();
                if ((ext != "yaml" && ext != "yml") || file.contains(':') || file.contains('\\') ||
                    file.contains(QChar::Null) || file.startsWith('/') || QDir::isAbsolutePath(file))
                    continue;
            }
            const auto &line = lines[ref.line];
            const int offset = line.indexOf(ref.value);
            if (offset >= 0)
                result.insert(ref.line, {int(line.left(offset).toUtf8().size()),
                                         int(ref.value.toUtf8().size()), target, file, fragment});
        }
        return result;
    }
};

Outline outline(const QStringList &lines, References &references) {
    static const QSet<QString> methods{"get", "post", "put", "patch", "delete", "head", "options", "trace"};
    Outline result;
    QList<Field> parents;
    Entry *current = nullptr;
    int entryIndent = 0;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i] == "---" && !result.spec.isEmpty()) {
            if (current) current->end = i;
            break;
        }
        auto f = field(lines[i], i);
        if (!f) continue;
        while (!parents.isEmpty() && parents.last().indent >= f->indent) parents.removeLast();
        if (current && f->indent <= entryIndent) {
            current->end = i;
            current = nullptr;
        }
        if (!parents.isEmpty() && (parents.last().value.startsWith('|') || parents.last().value.startsWith('>')))
            continue;
        references.add(parents.isEmpty() ? -1 : parents.last().line, *f);
        const auto &key = f->key;
        if (parents.isEmpty()) {
            if (key == "openapi" || key == "swagger") result.spec = f->value;
        } else if (parents.size() == 1 && parents[0].key == "info") {
            if (key == "title") result.title = f->value;
            if (key == "version") result.version = f->value;
        } else if (parents.size() == 2 && parents[0].key == "paths" &&
                   parents[1].key.startsWith('/') && methods.contains(key)) {
            result.operations.append(Entry{parents[1].key, key.toUpper(), f->value, i, int(lines.size())});
            current = &result.operations.last();
            entryIndent = f->indent;
        } else if ((parents.size() == 2 && parents[0].key == "components" && parents[1].key == "schemas") ||
                   (parents.size() == 1 && parents[0].key == "definitions")) {
            result.schemas.append(Entry{key, {}, f->value, i, int(lines.size())});
            current = &result.schemas.last();
            entryIndent = f->indent;
        } else if (current && parents.last().indent == entryIndent &&
                   (key == "summary" || (key == "operationId" && current->summary.isEmpty()))) {
            current->summary = f->value;
        }
        parents.append(*f);
    }
    return result;
}

QColor methodColor(const QString &method) {
    if (method == "GET") return QColor("#61afff");
    if (method == "POST") return QColor("#49cc90");
    if (method == "PUT") return QColor("#fca130");
    if (method == "DELETE") return QColor("#f16b69");
    return QColor("#b59af4");
}

constexpr int Method = Qt::UserRole + 3, Destination = Qt::UserRole + 4;
class OutlineDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        auto size = QStyledItemDelegate::sizeHint(option, index);
        const bool action = index.data(Method).isValid();
        return size + QSize(action ? 90 : 12, action ? 22 : index.parent().isValid() ? 7 : 16);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const auto method = index.data(Method).toString();
        if (index.data(Destination).isValid()) {
            auto opt = option;
            initStyleOption(&opt, index);
            const auto text = opt.text;
            opt.text.clear();
            auto style = opt.widget ? opt.widget->style() : QApplication::style();
            style->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
            const auto value = index.data(Destination).toString();
            const auto start = text.indexOf(value);
            QTextLayout layout(text, opt.font);
            QTextCharFormat link;
            link.setForeground(QColor("#70bc80"));
            link.setFontUnderline(true);
            layout.setFormats({{int(start), int(value.size()), link}});
            layout.beginLayout();
            auto line = layout.createLine();
            line.setLineWidth(opt.rect.width());
            layout.endLayout();
            p->save();
            p->setPen(QColor("#c2c9d2"));
            layout.draw(p, QPointF(opt.rect.left() + 3, opt.rect.center().y() - line.height() / 2));
            p->restore();
            return;
        }
        if (method.isEmpty()) return QStyledItemDelegate::paint(p, option, index);
        auto opt = option;
        initStyleOption(&opt, index);
        const auto color = methodColor(method);
        auto tint = color;
        tint.setAlpha(opt.state & QStyle::State_Selected ? 64 : opt.state & QStyle::State_MouseOver ? 46 : 25);
        const auto box = opt.rect.adjusted(1, 3, -2, -3);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(color.darker(125));
        p->setBrush(tint);
        p->drawRoundedRect(box, 4, 4);
        const auto width = opt.fontMetrics.horizontalAdvance("OPTIONS") + 18;
        const QRect badge(box.left() + 7, box.top() + 5, width, box.height() - 10);
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawRoundedRect(badge, 3, 3);
        p->setFont(opt.font);
        p->setPen(QColor("#14202c"));
        p->drawText(badge, Qt::AlignCenter, method);
        p->setPen(QColor("#dce3ec"));
        p->drawText(box.adjusted(width + 18, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                    opt.text.mid(method.size()).trimmed());
        p->restore();
    }
};

class ApiPane final : public TextPreview {
    QLabel *heading = new QLabel;
    QTreeWidget *tree = new QTreeWidget;
    QStringList lines;
    SourceLinks links;
    enum { Start = Qt::UserRole, End, Identity };
    void populate(QTreeWidgetItem *item) {
        if (item->childCount() || !item->data(0, End).isValid()) return;
        const int start = item->data(0, Start).toInt();
        const int end = item->data(0, End).toInt();
        int base = -1;
        const auto font = appearance::codeFont();
        for (int i = start + 1; i < end; ++i) {
            auto text = QStringView(lines[i]).trimmed();
            if (text.isEmpty() || text.startsWith('#')) continue;
            if (base < 0) base = int(text.data() - lines[i].constData());
            auto row = new QTreeWidgetItem(item, {lines[i].mid(qMin(base, int(text.data() - lines[i].constData())))});
            row->setData(0, Start, i);
            row->setFont(0, font);
            row->setForeground(0, QColor("#c2c9d2"));
            if (links.contains(i)) {
                const auto link = links.value(i);
                row->setData(0, Destination, QString::fromUtf8(lines[i].toUtf8().mid(link.startByte, link.byteCount)));
                row->setToolTip(0, link.relativePath.isEmpty() ? "单击跳转到当前文件中的定义"
                                                              : "单击跳转到 " + link.relativePath);
            }
        }
    }
  public:
    const SourceLinks *sourceLinks() const override { return &links; }
    ApiPane() {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(12, 10, 12, 8);
        layout->setSpacing(10);
        heading->setTextFormat(Qt::PlainText);
        heading->setWordWrap(true);
        layout->addWidget(heading);
        layout->addWidget(tree);
        tree->setObjectName("openApiOutline");
        tree->setFrameShape(QFrame::NoFrame);
        tree->setHeaderHidden(true);
        tree->setItemDelegate(new OutlineDelegate(tree));
        tree->setMouseTracking(true);
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        HorizontalScroll::install(tree);
        tree->setIndentation(16);
        tree->setExpandsOnDoubleClick(false);
        tree->setToolTip("点击展开或折叠，双击定位到源码");
        connect(tree, &QTreeWidget::itemExpanded, this, &ApiPane::populate);
        connect(tree, &QTreeWidget::entered, this, [this](const QModelIndex &index) {
            tree->viewport()->setCursor(index.data(Destination).isValid() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        });
        connect(tree, &QTreeWidget::viewportEntered, this, [this] { tree->viewport()->unsetCursor(); });
        connect(tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
            if (activateLink && item->data(0, Destination).isValid()) {
                activateLink(item->data(0, Start).toInt());
                return;
            }
            if (item->childCount() || item->data(0, End).isValid())
                item->setExpanded(!item->isExpanded());
        });
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
            if (jumpToLine && item->data(0, Start).isValid() && !item->data(0, Destination).isValid())
                jumpToLine(item->data(0, Start).toInt());
        });
        applyFont();
    }
    void applyFont() override {
        const auto codeFont = appearance::codeFont();
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Start).isValid() && !(*it)->data(0, Identity).isValid())
                (*it)->setFont(0, codeFont);
        auto font = tree->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() + 3);
        heading->setFont(font);
    }
    void render(const QString &path, const QString &text) override {
        QHash<QString, bool> expanded;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Identity).isValid())
                expanded.insert((*it)->data(0, Identity).toString(), (*it)->isExpanded());
        const int scroll = tree->verticalScrollBar()->value();
        tree->clear();
        lines.clear();
        links.clear();
        if (text.size() > 2 * 1024 * 1024 || text.count('\n') > 50000) {
            heading->setText("文档过大，请使用源码视图。");
            return;
        }
        lines = text.split('\n');
        References references;
        const auto api = outline(lines, references);
        links = references.resolve(lines);
        const auto title = api.title.isEmpty() ? QFileInfo(path).fileName() : api.title;
        heading->setText(title + "   " + api.version + "    ·    OAS " + api.spec);
        auto section = [&](const QString &label, const QList<Entry> &entries) {
            if (entries.isEmpty()) return;
            auto group = new QTreeWidgetItem(tree, {label + "   " + QString::number(entries.size())});
            group->setData(0, Identity, label);
            QFont bold = tree->font();
            bold.setBold(true);
            group->setFont(0, bold);
            for (const auto &entry : entries) {
                auto name = entry.method.isEmpty() ? entry.name : entry.method + "    " + entry.name;
                auto item = new QTreeWidgetItem(group, {name + (entry.summary.isEmpty() ? QString{} : "     " + entry.summary)});
                item->setData(0, Identity, name);
                item->setData(0, Start, entry.start);
                if (!entry.method.isEmpty()) {
                    item->setData(0, Method, entry.method);
                    item->setFont(0, bold);
                }
                if (entry.end > entry.start + 1) {
                    item->setData(0, End, entry.end);
                    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                    item->setExpanded(expanded.value(name));
                }
            }
            group->setExpanded(expanded.value(label, true));
        };
        section("接口", api.operations);
        section("Schemas", api.schemas);
        if (!tree->topLevelItemCount()) new QTreeWidgetItem(tree, {"未找到块格式的接口或模型定义"});
        tree->verticalScrollBar()->setValue(scroll);
    }
};
} // namespace

int yamlPointerLine(const QString &text, const QString &pointer) {
    References references;
    outline(text.split('\n'), references);
    return references.locate(pointer);
}

bool isOpenApiYaml(const QString &text) {
    if (text.size() > 2 * 1024 * 1024) return false;
    for (auto line : QStringTokenizer(text, u'\n')) {
        if (line.isEmpty() || line.front().isSpace() || line.startsWith('#')) continue;
        auto root = field(line, 0);
        if (root && ((root->key == "openapi" && root->value.startsWith("3.")) ||
                     (root->key == "swagger" && root->value.startsWith("2.")))) return true;
    }
    return false;
}
TextPreview *createOpenApiPreview() { return new ApiPane; }
} // namespace previews
