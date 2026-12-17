// SPDX-License-Identifier: GPL-3.0-only
#include "editor/imagepreview.h"
#include <QtTest>
#include <stdexcept>
static void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir config;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName("SimpleIDE.ImagePreviewTest");
    try {
        QImage small(16, 16, QImage::Format_ARGB32);
        small.fill(Qt::green);
        auto preview = new ImagePreview(small, "16.png");
        preview->show();
        QTest::qWait(100);
        auto view = preview->findChild<QGraphicsView *>("imageCanvas");
        check(view && qFuzzyCompare(view->transform().m11(), 1.0), "small image must start at 100%");
        check(preview->isWindow() && !(preview->windowFlags() & Qt::FramelessWindowHint),
              "image preview must have independent native window controls");
        preview->resize(500, 400);
        QTest::qWait(50);
        check(preview->size() == QSize(500, 400), "window must shrink independently of image");
        auto action = [&](const char *name) { return preview->findChild<QAction *>(name); };
        action("imageZoomIn")->trigger();
        check(view->transform().m11() > 1, "zoom button must enlarge image");
        action("imageZoomOut")->trigger();
        check(qFuzzyCompare(view->transform().m11(), 1.0), "zoom out must undo zoom in");
        preview->zoomBy(4);
        action("imageActualSize")->trigger();
        check(qFuzzyCompare(view->transform().m11(), 1.0), "actual size must restore 100%");
        preview->zoomBy(4);
        action("imageFit")->trigger();
        check(qFuzzyCompare(view->transform().m11(), 1.0), "fit must not stretch small images");
        QPointer<ImagePreview> guard(preview);
        preview->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        check(!guard, "closing preview must release its image window");

        QImage large(1600, 1200, QImage::Format_ARGB32);
        large.fill(Qt::blue);
        auto largePreview = new ImagePreview(large, "large.png");
        largePreview->show();
        QTest::qWait(100);
        view = largePreview->findChild<QGraphicsView *>("imageCanvas");
        check(view->transform().m11() < 1, "large image must initially fit window");
        const auto before = view->transform().m11();
        largePreview->resize(1100, 850);
        QTest::qWait(100);
        check(view->transform().m11() > before, "fit mode must adapt when window grows");
        largePreview->actualSize();
        QTest::qWait(50);
        check(view->horizontalScrollBar()->maximum() > 0 && view->verticalScrollBar()->maximum() > 0,
              "actual size large image must support scrolling and hand panning");
        largePreview->resize(600, 450);
        QTest::qWait(50);
        check(qFuzzyCompare(view->transform().m11(), 1.0), "resizing must preserve explicit zoom");
        largePreview->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
