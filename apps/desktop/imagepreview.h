// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>

// Independent image window; zoom never modifies the source file.
class ImagePreview final : public QMainWindow {
  public:
    ImagePreview(QImage image, QString title, QWidget *parent = nullptr);
    void actualSize();
    void fitImage();
    void zoomBy(double multiplier);

  private:
    QGraphicsView *view;
    QGraphicsPixmapItem *item;
    QLabel *zoomLabel;
    bool fitting = true, adjusting = false;
    double factor = 1;
    void applyScale(double value);
};
