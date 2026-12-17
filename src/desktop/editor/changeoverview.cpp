// SPDX-License-Identifier: GPL-3.0-only
#include "changeoverview.h"
#include "common/theme.h"
#include <QMouseEvent>
#include <QPainter>

ChangeOverview::ChangeOverview(QWidget *parent) : QWidget(parent) {
    setObjectName("changeOverview");
    setAccessibleName("文件改动概览");
    setFixedWidth(12);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}
void ChangeOverview::setChanges(const QList<Hunk> &hunks, int lineCount) {
    changes = hunks;
    lines = qMax(1, lineCount);
    unsetCursor();
    setToolTip({});
    update();
}
QRectF ChangeOverview::markerRect(int index) const {
    const auto &h = changes[index];
    const double available = qMax(0, height() - 8);
    const double top = 4 + available * qBound(0, h.line, lines - 1) / lines;
    const double size = qMin<double>(available, qMax(3.0, available * qMax(1, h.count) / lines));
    return QRectF(3, qMin(top, height() - 4.0 - size), width() - 6, size);
}
void ChangeOverview::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(theme::canvas));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < changes.size(); ++i) {
        const auto &h = changes[i];
        painter.setBrush(QColor(h.old.isEmpty() ? theme::diffAdded
                                : h.count == 0  ? theme::diffRemoved
                                                : theme::diffModified));
        painter.drawRoundedRect(markerRect(i), 1.5, 1.5);
    }
}
int ChangeOverview::hit(QPointF position) const {
    int found = -1;
    double distance = 6;
    for (int i = 0; i < changes.size(); ++i) {
        const auto marker = markerRect(i);
        const double d = qMax(qMax(marker.top() - position.y(), position.y() - marker.bottom()), 0.0);
        if (d < distance) {
            distance = d;
            found = i;
        }
    }
    return found;
}
void ChangeOverview::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        const int index = hit(event->position());
        if (index >= 0 && activated) {
            activated(index);
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}
void ChangeOverview::mouseMoveEvent(QMouseEvent *event) {
    const int index = hit(event->position());
    if (index < 0) {
        unsetCursor();
        setToolTip({});
        return;
    }
    setCursor(Qt::PointingHandCursor);
    const auto &h = changes[index];
    setToolTip(QString("%1 · 第 %2 行 · 点击跳转")
                   .arg(h.old.isEmpty() ? "新增"
                        : h.count == 0  ? "删除"
                                        : "修改")
                   .arg(qBound(0, h.line, lines - 1) + 1));
}
void ChangeOverview::leaveEvent(QEvent *event) {
    unsetCursor();
    QWidget::leaveEvent(event);
}
