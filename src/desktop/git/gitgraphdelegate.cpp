// SPDX-License-Identifier: GPL-3.0-only
#include "gitgraphdelegate.h"
#include "common/theme.h"
namespace {
QColor laneColor(int color) {
    static const QStringList colors{theme::diffModified, theme::diffAdded, "#ac88cd",
                                    "#c9a66a",           "#6bb5bd",        "#cb9399"};
    return QColor(colors[color % colors.size()]);
}
} // namespace
QSize GitGraphDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const {
    auto size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(qMax(size.height(), option.fontMetrics.height() + 8));
    return size;
}
void GitGraphDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                             const QModelIndex &index) const {
    auto text = option;
    text.rect.adjust(graphWidth(), 0, 0, 0);
    // Draw the row background across graph and text, then normal text with a graph inset.
    auto background = option;
    initStyleOption(&background, index);
    background.text.clear();
    auto style = option.widget ? option.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &background, painter, option.widget);
    QStyledItemDelegate::paint(painter, text, index);
    auto it = graph.rows.constFind(index.data(Qt::UserRole).toString());
    if (it == graph.rows.cend())
        return;
    const auto &row = it.value();
    painter->save();
    painter->setClipRect(option.rect.adjusted(0, 0, -(qMax(0, option.rect.width() - graphWidth())), 0));
    painter->setRenderHint(QPainter::Antialiasing);
    const qreal middle = option.rect.center().y() + .5;
    auto x = [&](int lane) { return option.rect.left() + 12.0 + lane * 14; };
    auto edge = [&](const gitgraph::Edge &e, bool above) {
        const qreal top = above ? option.rect.top() : middle;
        const qreal bottom = above ? middle : option.rect.bottom() + 1.0;
        QPainterPath path;
        path.moveTo(x(e.from), top);
        if (e.from == e.to)
            path.lineTo(x(e.to), bottom);
        else
            path.cubicTo(x(e.from), top + (bottom - top) * .55, x(e.to), bottom - (bottom - top) * .55,
                         x(e.to), bottom);
        painter->setPen(QPen(laneColor(e.color), 1.4));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(path);
    };
    for (const auto &e : row.above)
        edge(e, true);
    for (const auto &e : row.below)
        edge(e, false);
    const auto c = laneColor(row.color);
    const bool current = index.data(Qt::UserRole).toString() == head;
    const auto publication = gitlog::Publication(index.data(Qt::UserRole + 2).toInt());
    painter->setPen(QPen(c, current ? 2.0 : 1.5));
    painter->setBrush(publication == gitlog::Publication::LocalOnly ? QColor(theme::content) : c);
    painter->drawEllipse(QPointF(x(row.lane), middle), current ? 5.0 : 3.5, current ? 5.0 : 3.5);
    if (current) {
        painter->setBrush(c);
        painter->setPen(Qt::NoPen);
        painter->drawEllipse(QPointF(x(row.lane), middle), 1.6, 1.6);
    }
    painter->restore();
}
