// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include <QtTest>

class EditorCommentTest final : public QObject {
    Q_OBJECT
    QTemporaryDir settings;
  private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("SimpleIDE.CommentTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        QStandardPaths::setTestModeEnabled(true);
    }
    void shortcut() {
        QTemporaryDir root;
        QFile js(root.filePath("contracts.js"));
        QVERIFY(js.open(QIODevice::WriteOnly));
        js.write("const x = 1;\nexport default x;\n");
        js.close();
        ProjectWindow window(root.path());
        window.show();
        window.open("contracts.js");
        auto editor = dynamic_cast<Editor *>(window.tabs->currentWidget());
        QVERIFY(editor);
        auto view = editor->code;
        window.activateWindow();
        view->setFocus();
        QTRY_VERIFY(view->hasFocus());
        view->setCursorPosition(0, 3);
        const auto original = view->text();
        QTest::keyClick(view, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(view->text(), "// " + original);
        QTest::keyClick(view, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(view->text(), original);
        view->selectAll();
        QTest::keyClick(view, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(view->text(), QString("// const x = 1;\n// export default x;\n"));
        view->undo();
        QCOMPARE(view->text(), original);
        view->redo();
        QCOMPARE(view->text(), QString("// const x = 1;\n// export default x;\n"));
        view->undo();
        auto actions = view->actions();
        auto comment = std::find_if(actions.begin(), actions.end(), [](QAction *action) {
            return action->property("commandId") == "toggleComment";
        });
        QVERIFY(comment != actions.end());
        (*comment)->setShortcut(QKeySequence("Ctrl+Alt+/"));
        view->setCursorPosition(0, 0);
        QTest::keyClick(view, Qt::Key_Slash, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(view->text(), "// " + original);
    }
    void selection() {
        Editor editor;
        auto view = editor.code;
        const QString text = "  const 中文 = {\n    // note\n\n    x: 1\n  };\nnext";
        editor.load("test.ts", text, false);
        view->setSelection(5, 0, 0, 2);
        editor.toggleComment();
        QCOMPARE(view->text(), QString("  // const 中文 = {\n  //   // note\n\n  //   x: 1\n  // };\nnext"));
        editor.toggleComment();
        QCOMPARE(view->text(), text);
        QVERIFY(view->hasSelectedText());
        view->setReadOnly(true);
        editor.toggleComment();
        QCOMPARE(view->text(), text);
    }
    void languages() {
        Editor editor;
        auto view = editor.code;
        for (const auto &ext : {"yaml", "py", "sh", "cmake", "sql", "cpp", "css", "html"}) {
            const QString name(ext);
            const auto expected = name == "css" ? "/* 内容 */" : name == "html" ? "<!-- 内容 -->"
                : name == "sql" ? "-- 内容" : name == "cpp" ? "// 内容" : "# 内容";
            editor.load("file." + name, "内容", false);
            editor.toggleComment();
            QCOMPARE(view->text(), QString::fromUtf8(expected));
            editor.toggleComment();
            QCOMPARE(view->text(), QString("内容"));
        }
        editor.load("page.vue", "<template>\n  <div/>\n</template>\n<script setup>\n  test()\n</script>", false);
        view->setCursorPosition(1, 2);
        editor.toggleComment();
        QVERIFY(view->text(1).contains("<!-- <div/> -->"));
        view->setCursorPosition(4, 2);
        editor.toggleComment();
        QVERIFY(view->text(4).contains("// test()"));
    }
};
QTEST_MAIN(EditorCommentTest)
#include "EditorCommentTest.moc"
