// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include <QtTest>

class OpenApiNavigationTest : public QObject {
    Q_OBJECT
  private slots:
    void relativeReference() {
        QTemporaryDir settings, root;
        QCoreApplication::setOrganizationName("SimpleIDE.OpenApiNavigationTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(root.isValid() && QDir(root.path()).mkdir("api"));
        QFile source(root.filePath("api/system.yaml"));
        QVERIFY(source.open(QIODevice::WriteOnly));
        source.write("openapi: 3.0.3\npaths:\n  /test:\n    get:\n      responses:\n"
                     "        default:\n          $ref: '../platform.yaml#/components/schemas/Failure'\n");
        source.close();
        QFile dependency(root.filePath("platform.yaml"));
        QVERIFY(dependency.open(QIODevice::WriteOnly));
        dependency.write("components:\n  responses:\n    Failure: {}\n  schemas:\n    Failure:\n      type: object\n");
        dependency.close();
        ProjectWindow project(root.path());
        project.resize(1200, 750);
        project.show();
        project.open("api/system.yaml");
        auto editor = dynamic_cast<Editor *>(project.tabs->currentWidget());
        QVERIFY(editor && editor->hasPreview());
        auto view = editor->code;
        QCoreApplication::processEvents();
        int pos = view->text().toUtf8().indexOf("../platform");
        QPoint point(view->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0, pos) + 3,
                     view->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0, pos) + 4);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        auto target = dynamic_cast<Editor *>(project.tabs->currentWidget());
        QVERIFY(target && target != editor);
        QCOMPARE(QFileInfo(target->property("navigationPath").toString()).fileName(), QString("platform.yaml"));
        int line, column;
        target->code->getCursorPosition(&line, &column);
        QCOMPARE(line, 4);
        target->code->insertAt("# draft\n", 0, 0);
        project.tabs->setCurrentWidget(editor);
        auto tree = editor->findChild<QTreeWidget *>("openApiOutline");
        QVERIFY(tree && tree->topLevelItemCount());
        auto op = tree->topLevelItem(0)->child(0);
        QVERIFY(op);
        op->setExpanded(true);
        QCOMPARE(op->childCount(), 3);
        QCoreApplication::processEvents();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualItemRect(op->child(2)).center());
        QCOMPARE(project.tabs->currentWidget(), target);
        target->code->getCursorPosition(&line, &column);
        QCOMPARE(line, 5);
        QVERIFY(target->code->text().startsWith("# draft"));
    }
};
QTEST_MAIN(OpenApiNavigationTest)
#include "OpenApiNavigationTest.moc"
