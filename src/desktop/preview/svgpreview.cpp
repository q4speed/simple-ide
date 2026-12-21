// SPDX-License-Identifier: GPL-3.0-only
#include "svgpreview.h"
#include "textpreview.h"
#include "common/horizontalscroll.h"
#include <QSvgRenderer>
#include <QtWidgets>

namespace previews {
namespace {
QString validate(const QString &text) {
    if (text.size() > 4 * 1024 * 1024)
        return "SVG 过大，请使用源码视图。";
    QXmlStreamReader xml(text);
    bool root = true;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) continue;
        if (root && xml.name() != u"svg") return "未找到 SVG 根元素。";
        root = false;
        if (xml.name() == u"a") continue; // Links are inert in the static preview.
        for (const auto &attr : xml.attributes()) {
            if (attr.name() != u"href" && attr.name() != u"src") continue;
            auto ref = attr.value().trimmed();
            if (!ref.isEmpty() && !ref.startsWith(u'#') && !ref.startsWith(u"data:image/"))
                return "预览不支持外部资源，请使用内嵌图片或文档内引用。";
        }
    }
    if (xml.hasError())
        return QString("第 %1 行，第 %2 列 · %3").arg(xml.lineNumber()).arg(xml.columnNumber()).arg(xml.errorString());
    return {};
}

class Canvas final : public QGraphicsView {
    bool fitting = true;
    void resizeEvent(QResizeEvent *event) override {
        QGraphicsView::resizeEvent(event);
        if (fitting) fit();
    }
    void drawBackground(QPainter *painter, const QRectF &area) override {
        painter->fillRect(area, light ? Qt::white : QColor("#20242a"));
        if (renderer.isValid()) renderer.render(painter, sceneRect());
    }

  public:
    QSvgRenderer renderer;
    bool light = true;
    Canvas() {
        setScene(new QGraphicsScene(this));
        setFrameShape(QFrame::NoFrame);
        setDragMode(ScrollHandDrag);
        setRenderHint(QPainter::Antialiasing);
        HorizontalScroll::install(this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        renderer.setOptions(QtSvg::DisableAnimations);
#endif
    }
    void fit() {
        fitting = true;
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        if (!sceneRect().isEmpty()) fitInView(sceneRect(), Qt::KeepAspectRatio);
    }
    void zoom(double factor) {
        fitting = false;
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        const double scale = factor ? qBound(0.000001, transform().m11() * factor, 1024.0) : 1;
        setTransform(QTransform::fromScale(scale, scale));
    }
    void updateBounds(QSizeF size) {
        setSceneRect(QRectF(QPointF(), size));
        if (fitting) fit();
        viewport()->update();
    }
};

class SvgPreview final : public TextPreview {
    Canvas *canvas = new Canvas;
    QLabel *error = new QLabel;
    QToolBar *tools = new QToolBar;

  public:
    SvgPreview() {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        tools->addAction("−", this, [this] { canvas->zoom(0.8); })->setToolTip("缩小");
        tools->addAction("100%", this, [this] { canvas->zoom(0); })->setToolTip("原始大小");
        tools->addAction("+", this, [this] { canvas->zoom(1.25); })->setToolTip("放大");
        tools->addAction("适应窗口", canvas, &Canvas::fit);
        auto dark = tools->addAction("深色背景");
        dark->setCheckable(true);
        connect(dark, &QAction::toggled, this, [this](bool enabled) {
            canvas->light = !enabled;
            canvas->viewport()->update();
        });
        error->setAlignment(Qt::AlignCenter);
        error->setTextFormat(Qt::PlainText);
        error->setWordWrap(true);
        error->setMargin(16);
        layout->addWidget(tools);
        layout->addWidget(canvas, 1);
        layout->addWidget(error, 1);
    }

    void render(const QString &, const QString &text) override {
        QString message = validate(text);
        auto &renderer = canvas->renderer;
        if (message.isEmpty() && !renderer.load(text.toUtf8()))
            message = "无法解析 SVG，请检查源码。";
        QSizeF size = renderer.defaultSize();
        if (size.isEmpty()) size = renderer.viewBoxF().size();
        if (message.isEmpty() && size.isEmpty()) message = "请为 SVG 设置尺寸或 viewBox。";
        error->setText(message);
        error->setVisible(!message.isEmpty());
        tools->setEnabled(message.isEmpty());
        canvas->setVisible(message.isEmpty());
        if (message.isEmpty()) canvas->updateBounds(size);
    }
};
} // namespace

TextPreview *createSvgPreview() { return new SvgPreview; }
} // namespace previews
