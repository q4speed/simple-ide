// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QWheelEvent>

// Install on pixel-scrolling views only. Let the native widget handle vertical
// gestures, zoom shortcuts and wrapping when there is no horizontal overflow.
class HorizontalScroll final : public QObject {
    QAbstractScrollArea *view;
    explicit HorizontalScroll(QAbstractScrollArea *area) : QObject(area), view(area) {}

    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() != QEvent::Wheel) return false;
        auto wheel = static_cast<QWheelEvent *>(event);
        auto bar = view->horizontalScrollBar();
        if (bar->maximum() <= bar->minimum() ||
            (wheel->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier)))
            return false;

        const bool pixels = !wheel->pixelDelta().isNull();
        auto delta = pixels ? wheel->pixelDelta() : wheel->angleDelta();
        const bool shift = wheel->modifiers().testFlag(Qt::ShiftModifier);
        if (!shift && qAbs(delta.x()) <= qAbs(delta.y())) return false;
        int distance = qAbs(delta.x()) >= qAbs(delta.y()) ? delta.x() : delta.y();
        if (!distance) return false;
        if (!pixels) distance = qRound(distance * view->fontMetrics().height() / 40.0);
        bar->setValue(bar->value() - distance);
        wheel->accept();
        return true;
    }

  public:
    static void install(QAbstractScrollArea *area) {
        area->viewport()->installEventFilter(new HorizontalScroll(area));
    }
};
