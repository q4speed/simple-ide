// SPDX-License-Identifier: GPL-3.0-only
#include "common/horizontalscroll.h"
#include "imagepreview.h"
#include "layout/layoutstate.h"
#include "common/theme.h"
#include <cmath>
namespace {
class ImageCanvas final : public QGraphicsView {
  public:
    std::function<void()> resized;
    std::function<void(double)> zoom;
    using QGraphicsView::QGraphicsView;

  protected:
    void resizeEvent(QResizeEvent *event) override {
        QGraphicsView::resizeEvent(event);
        if (resized)
            resized();
    }
    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
            if (zoom && event->angleDelta().y())
                zoom(std::pow(1.2, event->angleDelta().y() / 120.0));
            event->accept();
        } else
            QGraphicsView::wheelEvent(event);
    }
};
QIcon fitIcon() {
    QPixmap pixmap(48, 48);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.scale(2, 2);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(theme::text), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (auto corner : {QPointF(4, 4), QPointF(20, 4), QPointF(4, 20), QPointF(20, 20)}) {
        p.drawLine(corner, corner + QPointF(corner.x() == 4 ? 5 : -5, 0));
        p.drawLine(corner, corner + QPointF(0, corner.y() == 4 ? 5 : -5));
    }
    return QIcon(pixmap);
}
} // namespace
ImagePreview::ImagePreview(QImage image, QString title, QWidget *parent) : QMainWindow(parent) {
    setObjectName("imagePreview");
    setWindowTitle(std::move(title));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(800, 600);
    setMinimumSize(360, 240);
    auto toolbar = addToolBar("图片预览");
    toolbar->setObjectName("imagePreviewToolbar");
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setIconSize(QSize(18, 18));
    auto action = [&](QString label, QString name, QString tip, auto invoke) {
        auto a = toolbar->addAction(label);
        a->setObjectName(name);
        a->setToolTip(tip);
        connect(a, &QAction::triggered, this, invoke);
        return a;
    };
    auto minus =
        action("−", "imageZoomOut", "缩小（Cmd/Ctrl+-，或按住 Cmd/Ctrl 滚轮）", [this] { zoomBy(1 / 1.25); });
    minus->setShortcut(QKeySequence::ZoomOut);
    zoomLabel = new QLabel("100%");
    zoomLabel->setMinimumWidth(60);
    zoomLabel->setAlignment(Qt::AlignCenter);
    toolbar->addWidget(zoomLabel);
    auto plus =
        action("+", "imageZoomIn", "放大（Cmd/Ctrl++，或按住 Cmd/Ctrl 滚轮）", [this] { zoomBy(1.25); });
    plus->setShortcut(QKeySequence::ZoomIn);
    toolbar->addSeparator();
    auto actual = action("1:1", "imageActualSize", "实际大小 · 100%（Cmd/Ctrl+0）", [this] { actualSize(); });
    actual->setShortcut(QKeySequence("Ctrl+0"));
    auto fit = action("", "imageFit", "适应窗口（小图保持原尺寸）", [this] {
        fitting = true;
        fitImage();
    });
    fit->setIcon(fitIcon());
    auto spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    auto dimensions = new QLabel(QString("%1 × %2 px").arg(image.width()).arg(image.height()));
    dimensions->setContentsMargins(8, 0, 12, 0);
    toolbar->addWidget(dimensions);
    auto canvas = new ImageCanvas(this);
    HorizontalScroll::install(canvas);
    view = canvas;
    view->setObjectName("imageCanvas");
    view->setFrameShape(QFrame::NoFrame);
    view->setBackgroundBrush(QColor(theme::canvas));
    view->setDragMode(QGraphicsView::ScrollHandDrag);
    view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    auto scene = new QGraphicsScene(view);
    view->setScene(scene);
    item = scene->addPixmap(QPixmap::fromImage(image));
    scene->setSceneRect(item->boundingRect());
    setCentralWidget(view);
    canvas->resized = [this] {
        if (fitting)
            fitImage();
    };
    canvas->zoom = [this](double multiplier) { zoomBy(multiplier); };
    layoutstate::window(this, "imagePreview");
    QTimer::singleShot(0, this, [this] {
        if (fitting)
            fitImage();
    });
}
void ImagePreview::applyScale(double value) {
    factor = qBound(0.000001, value, 64.0);
    const auto current = view->transform().m11();
    view->scale(factor / current, factor / current);
    item->setTransformationMode(factor < 1 ? Qt::SmoothTransformation : Qt::FastTransformation);
    zoomLabel->setText(QString::number(factor * 100, 'f', factor < .1 ? 1 : 0) + "%");
}
void ImagePreview::actualSize() {
    fitting = false;
    applyScale(1);
    view->centerOn(item);
}
void ImagePreview::zoomBy(double multiplier) {
    fitting = false;
    applyScale(factor * multiplier);
}
void ImagePreview::fitImage() {
    fitting = true;
    if (adjusting)
        return;
    QScopedValueRollback<bool> guard(adjusting, true);
    const auto size = item->boundingRect().size();
    if (size.isEmpty())
        return;
    applyScale(std::min({1.0, qMax(1, view->viewport()->width() - 32) / size.width(),
                         qMax(1, view->viewport()->height() - 32) / size.height()}));
    view->centerOn(item);
}
