// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "comparison.h"
#include <QWidget>
#include <functional>

// A document-line overview, independent of wrapping, folds and scrollbar range.
class ChangeOverview : public QWidget {
  public:
    explicit ChangeOverview(QWidget *parent = nullptr);
    void setChanges(const QList<Hunk> &hunks, int lineCount);
    std::function<void(int)> activated;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;

  private:
    QRectF markerRect(int index) const;
    int hit(QPointF position) const;
    QList<Hunk> changes;
    int lines = 1;
};
