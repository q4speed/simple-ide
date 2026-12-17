// SPDX-License-Identifier: GPL-3.0-only
#include "layout/layoutstate.h"
#include "editor/editor.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void settle() { QTest::qWait(50); }
std::unique_ptr<QSplitter> split(QString id = "test.columns", QString scope = "", int width = 1000) {
    auto s = std::make_unique<QSplitter>();
    s->resize(width, 500);
    s->addWidget(new QWidget);
    s->addWidget(new QWidget);
    layoutstate::splitter(s.get(), id, [](const QSplitter &) { return QList<int>{1, 1}; }, scope);
    s->show();
    settle();
    return s;
}
double ratio(QSplitter *s) {
    auto v = s->sizes();
    return double(v[0]) / qMax(1, v[0] + v[1]);
}
void move(QSplitter *s, int a, int b) {
    s->setSizes({a, b});
    QMetaObject::invokeMethod(s, "splitterMoved", Qt::DirectConnection, Q_ARG(int, a), Q_ARG(int, 1));
    settle();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("SimpleIDE.LayoutTest");
    QCoreApplication::setApplicationName("LayoutState");
    QTemporaryDir config;
    QString directory = argc > 2 ? QString::fromLocal8Bit(argv[2]) : config.path();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory);
    try {
        if (argc > 1 && QString(argv[1]) == "--probe") {
            auto s = split("test.columns", "", 1500);
            check(qAbs(ratio(s.get()) - .3) < .02, "cold process restores scaled ratio");
            return 0;
        }
        {
            auto s = split();
            check(qAbs(ratio(s.get()) - .5) < .02, "defaults applied after actual geometry");
            move(s.get(), 300, 700);
            check(layoutstate::customized(s.get()), "user drag marks customized");
            s->widget(1)->hide();
            settle();
            s->widget(1)->show();
            settle();
            check(qAbs(ratio(s.get()) - .3) < .02, "hide and show restore last expanded ratio");
        }
        QProcess cold;
        cold.start(app.applicationFilePath(), {"--probe", directory});
        check(cold.waitForFinished(10000) && cold.exitCode() == 0, "cold restart restores persisted drag");
        {
            auto isolated = split("test.columns", "/other/project");
            check(qAbs(ratio(isolated.get()) - .5) < .02, "project layouts isolated");
        }
        {
            auto isolated = split("editor.other");
            check(qAbs(ratio(isolated.get()) - .5) < .02, "different roles isolated");
        }
        {
            auto passive = split("programmatic");
            passive->setSizes({200, 800});
            settle();
        }
        {
            auto passive = split("programmatic");
            check(qAbs(ratio(passive.get()) - .5) < .02, "programmatic resize does not overwrite preference");
        }
        QSettings().setValue(
            "layout/v1/global/splitter/corrupt",
            QVariantMap{{"orientation", int(Qt::Horizontal)}, {"sizes", QVariantList{-5, 0}}});
        {
            auto corrupt = split("corrupt");
            check(qAbs(ratio(corrupt.get()) - .5) < .02, "invalid storage falls back to defaults");
        }
        {
            QSplitter changed;
            changed.resize(900, 400);
            for (int i = 0; i < 3; ++i)
                changed.addWidget(new QWidget);
            layoutstate::splitter(&changed, "test.columns",
                                  [](const QSplitter &) { return QList<int>{1, 1, 1}; });
            changed.show();
            settle();
            check(!layoutstate::customized(&changed), "topology mismatch ignores old sizes");
        }
        {
            Editor editor;
            editor.resize(1000, 450);
            editor.show();
            editor.load("test.md", "# Title\ntext\n", false);
            editor.setMarkdownMode(2);
            settle();
            auto s = editor.findChild<QSplitter *>("layout/editor.markdown");
            check(s && s->sizes().size() == 2, "editor uses shared layout component");
            move(s, 650, 350);
            editor.setMarkdownMode(0);
            settle();
            editor.setMarkdownMode(2);
            settle();
            check(qAbs(ratio(s) - .65) < .03, "Markdown mode switch preserves drag");
        }
        {
            QTreeWidget tree;
            tree.resize(800, 250);
            tree.setHeaderLabels({"Name", "Author", "Hash"});
            tree.header()->setStretchLastSection(false);
            tree.header()->setSectionResizeMode(QHeaderView::Interactive);
            tree.setColumnWidth(0, 300);
            tree.setColumnWidth(1, 140);
            tree.hideColumn(2);
            layoutstate::header(tree.header(), "columns");
            tree.show();
            settle();
            auto h = tree.header();
            QTest::mousePress(h->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(300, 10));
            h->resizeSection(0, 410);
            QTest::mouseRelease(h->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(410, 10));
            settle();
            check(layoutstate::customized(h), "header resize captured");
        }
        {
            QTreeWidget tree;
            tree.resize(1000, 250);
            tree.setHeaderLabels({"Name", "Author", "Hash"});
            tree.header()->setStretchLastSection(false);
            tree.header()->setSectionResizeMode(QHeaderView::Interactive);
            tree.hideColumn(2);
            layoutstate::header(tree.header(), "columns");
            tree.show();
            settle();
            check(tree.columnWidth(0) == 410 && tree.isColumnHidden(2),
                  "column widths and hidden columns restored");
        }
        {
            QTreeWidget old;
            old.resize(900, 250);
            old.setHeaderLabels({"Commit", "Author", "Date"});
            old.header()->setSectionResizeMode(0, QHeaderView::Stretch);
            old.show();
            settle();
            QSettings().setValue("layout/v1/global/header/legacy.columns",
                                 QVariantMap{{"count", 3}, {"state", old.header()->saveState()}});
            QTreeWidget tree;
            tree.resize(1000, 250);
            tree.setHeaderLabels({"Commit", "Author", "Date"});
            auto h = tree.header();
            h->setStretchLastSection(false);
            h->setSectionResizeMode(QHeaderView::Interactive);
            layoutstate::header(h, "legacy.columns", {}, 0);
            tree.show();
            settle();
            check(!h->stretchLastSection() && h->sectionResizeMode(0) == QHeaderView::Interactive,
                  "old persisted Stretch policy cannot restore coupling");
            int commit = h->sectionSize(0), author = h->sectionSize(1), date = h->sectionSize(2),
                authorStart = h->sectionPosition(1);
            QTest::mousePress(h->viewport(), Qt::LeftButton, Qt::NoModifier,
                              QPoint(h->sectionViewportPosition(2) + date - 1, 10));
            h->resizeSection(2, date + 60);
            settle();
            QTest::mouseRelease(h->viewport(), Qt::LeftButton, Qt::NoModifier,
                                QPoint(h->sectionViewportPosition(2) + date + 59, 10));
            settle();
            check(h->sectionSize(0) == commit && h->sectionSize(1) == author &&
                      h->sectionPosition(1) == authorStart,
                  "Date drag leaves Commit width and Author position unchanged");
            check(h->sectionSize(2) == date + 60, "Date keeps manually chosen width");
            QTest::mousePress(h->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(commit - 1, 10));
            h->resizeSection(0, commit + 40);
            QTest::mouseRelease(h->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(commit + 39, 10));
            settle();
            check(h->sectionSize(0) == commit + 40 && h->sectionSize(1) == author &&
                      h->sectionSize(2) == date + 60,
                  "Commit boundary is independently resizable");
        }
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
