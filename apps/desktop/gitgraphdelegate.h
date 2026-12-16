// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "graphmodel.h"
#include <QtWidgets>
class GitGraphDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    gitgraph::Graph graph;
    QString head;
    int graphWidth() const { return qMax(26, graph.lanes * 14 + 12); }
    void paint(QPainter *, const QStyleOptionViewItem &, const QModelIndex &) const override;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override;
};
