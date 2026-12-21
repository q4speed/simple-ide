// SPDX-License-Identifier: GPL-3.0-only
#include "preview/previewhost.h"
#include <QtTest>
#include <QtWidgets>

class SvgPreviewTest : public QObject {
    Q_OBJECT
  private slots:
    void preview() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QCoreApplication::setOrganizationName("SvgPreviewTest");
        QString text = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 40 20"><rect width="40" height="20" fill="red"/></svg>)";
        previews::Host host;
        host.read = [&] { return text; };
        host.resize(800, 500);
        host.bind("icon.SVG");
        host.show();
        QCOMPARE(host.currentMode(), 2);
        auto view = host.findChild<QGraphicsView *>();
        QVERIFY(view);
        auto center = [view] {
            auto image = view->viewport()->grab().toImage();
            return image.pixelColor(image.rect().center());
        };
        QTRY_COMPARE(center(), QColor(Qt::red));
        QVERIFY(view->transform().m11() > 1);
        auto toolbar = host.findChild<QToolBar *>();
        QVERIFY(toolbar);
        for (auto action : toolbar->actions())
            if (action->text() == "100%") action->trigger();
        QCOMPARE(view->transform().m11(), 1.);
        text.replace("red", "blue");
        host.changed();
        QTRY_COMPARE(center(), QColor(Qt::blue));
        QCOMPARE(view->transform().m11(), 1.);
        text.chop(6);
        host.changed();
        QTRY_VERIFY(view->isHidden());
        text += "</svg>";
        host.changed();
        QTRY_VERIFY(view->isVisible());
        host.setMode(0);
        text.replace("blue", "red");
        host.changed();
        host.setMode(1);
        QTRY_COMPARE(center(), QColor(Qt::red));
        QVERIFY(host.source->isHidden());
        host.bind("icon.xml");
        QVERIFY(!host.available());
        host.bind("icon.svg");
        QCOMPARE(host.currentMode(), 1);
        text = R"(<svg><image href="external.png"/></svg>)";
        host.changed();
        QTRY_VERIFY(host.findChild<QGraphicsView *>()->isHidden());
    }
};
QTEST_MAIN(SvgPreviewTest)
#include "SvgPreviewTest.moc"
