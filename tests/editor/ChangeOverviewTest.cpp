// SPDX-License-Identifier: GPL-3.0-only
#include "editor/changeoverview.h"
#include "editor/editor.h"
#include "common/theme.h"
#include <QTest>
#include <stdexcept>

static void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QCoreApplication::setOrganizationName("SimpleIDE.OverviewTests");
    try {
        ChangeOverview overview;
        overview.resize(12, 408);
        overview.show();
        overview.setChanges({{0, 0, {"removed"}}, {50, 1, {"old"}}, {99, 1, {}}}, 100);
        app.processEvents();
        auto pixels = overview.grab().toImage();
        const auto scale = overview.devicePixelRatioF();
        auto color = [&](int y) { return pixels.pixelColor(qRound(6 * scale), qRound(y * scale)); };
        check(color(5) == QColor(theme::diffRemoved), "first-line deletion must be visible");
        check(color(205) == QColor(theme::diffModified), "replacement must be blue");
        check(color(401) == QColor(theme::diffAdded), "last-line insertion must be green");
        int clicked = -1;
        overview.activated = [&](int index) { clicked = index; };
        QTest::mouseClick(&overview, Qt::LeftButton, Qt::NoModifier, QPoint(6, 205));
        check(clicked == 1, "click must select matching hunk");
        clicked = -1;
        QTest::mouseClick(&overview, Qt::LeftButton, Qt::NoModifier, QPoint(6, 100));
        check(clicked == -1, "blank area must not navigate");
        overview.setChanges({{1, 0, {"last"}}}, 1);
        QTest::mouseClick(&overview, Qt::LeftButton, Qt::NoModifier, QPoint(6, 8));
        check(clicked == 0, "empty document deletion must remain clickable");

        Editor editor;
        editor.resize(900, 550);
        editor.show();
        QStringList before;
        for (int i = 0; i < 1000; ++i)
            before << QString("int value%1 = %1;").arg(i);
        auto after = before;
        after[800] = "int changed = 42;";
        editor.load("file.cpp", after.join('\n'), false);
        editor.setBaseline(before.join('\n'));
        auto *bar = dynamic_cast<ChangeOverview *>(editor.findChild<QWidget *>("changeOverview"));
        check(bar, "editor must install overview");
        QElapsedTimer timer;
        timer.start();
        while (!editor.hasChanges() && timer.elapsed() < 4000)
            QTest::qWait(20);
        check(editor.hasChanges(), "diff must complete");
        app.processEvents();
        const QPoint target(6, qRound(4 + (bar->height() - 8) * .8));
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, target);
        QTest::qWait(50);
        int line, column;
        editor.code->getCursorPosition(&line, &column);
        check(line == 800 && editor.code->firstVisibleLine() > 700,
              "overview click must move caret and viewport to distant change");

        const int gutterX = editor.code->marginWidth(0) + 2;
        const int changedY = editor.code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0,
                                                       editor.code->positionFromLineIndex(800, 0)) + 4;
        QTest::mouseMove(editor.code->viewport(), QPoint(gutterX, changedY));
        QTest::qWait(50);
        check(editor.code->viewport()->cursor().shape() == Qt::PointingHandCursor,
              "clickable modification gutter must show hand cursor");
        const int unchangedY = editor.code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0,
                                                         editor.code->positionFromLineIndex(801, 0)) + 4;
        QTest::mouseMove(editor.code->viewport(), QPoint(gutterX, unchangedY));
        QTest::qWait(50);
        check(editor.code->viewport()->cursor().shape() != Qt::PointingHandCursor,
              "unchanged gutter must not advertise a click");
        QTest::mouseMove(editor.code->viewport(), QPoint(gutterX + 80, unchangedY));
        QTest::qWait(50);
        check(editor.code->viewport()->cursor().shape() != Qt::PointingHandCursor,
              "code text must restore normal cursor");
        editor.clearBaseline();
        editor.code->setCursorPosition(0, 0);
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, target);
        editor.code->getCursorPosition(&line, &column);
        check(line == 0, "cleared baseline must remove click targets");
        editor.setBaseline(before.join('\n'));
        QTest::qWait(400);
        editor.code->insertAt("// draft\n", 0, 0);
        editor.code->setCursorPosition(0, 0);
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, target);
        editor.code->getCursorPosition(&line, &column);
        check(line == 0, "pending recomputation must not navigate using stale hunks");

        editor.load("file.cpp", "void update() {\n    load();\n    validate();\n    save();\n"
                    "    refresh();\n    notify();\n    finish();\n    return;\n}", false);
        editor.setBaseline("void update() {\n    refresh();\n    report();\n    exit();\n    return;\n    reset();\n}");
        timer.restart();
        while (!editor.hasChanges() && timer.elapsed() < 4000)
            QTest::qWait(20);
        check(editor.hasChanges(), "multi-line changes computed");
        app.processEvents();
        auto viewport = editor.code->viewport();
        const int height = editor.code->SendScintilla(QsciScintilla::SCI_TEXTHEIGHT, 0);
        const auto image = viewport->grab().toImage();
        if (argc > 1)
            editor.grab().save(QString::fromLocal8Bit(argv[1]));
        auto pixel = [&](int y) {
            return image.pixelColor(qRound(gutterX * image.devicePixelRatio()),
                                    qRound(y * image.devicePixelRatio()));
        };
        auto continuous = [&](int first, int end, const QColor &color) {
            for (int y = first * height + 4; y < end * height - 4; ++y)
                check(pixel(y) == color, "gutter must not break between adjacent lines");
            check(pixel(first * height) != color && pixel(end * height - 1) != color,
                  "only outer ends retain insets");
        };
        continuous(1, 4, QColor(theme::diffAdded));
        continuous(5, 7, QColor(theme::diffModified));
        continuous(8, 9, QColor(theme::diffRemoved));
        for (int row : {1, 2, 3, 5, 6, 8}) {
            QTest::mouseMove(viewport, QPoint(gutterX, row * height + height / 2));
            check(viewport->cursor().shape() == Qt::PointingHandCursor,
                  "each row of added, modified and deleted bars must show a hand");
        }
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, QPoint(gutterX, 2 * height));
        check(editor.code->selectedText() == editor.code->text(1) + editor.code->text(2) + editor.code->text(3),
              "clicking the middle of a green bar selects the complete insertion");
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, QPoint(gutterX, 6 * height + 1));
        check(editor.findChild<QFrame *>("changeReview")->isVisible(), "whole blue bar opens original");
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
