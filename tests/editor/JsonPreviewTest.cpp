// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include "jsondocument.h"
#include "common/appearance.h"
#include <QAbstractItemModelTester>
#include <QTest>
#include <stdexcept>

namespace {
void check(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}
void core() {
    using namespace jsonview;
    const auto doc = parse(R"({"users":[{"name":"\u4e2d文","a.b":18446744073709551619}],"ok":true})");
    check(doc.error.isEmpty() && doc.nodes.size() == 6, "parse nested keys");
    check(doc.path(3) == "users[0].name" && doc.nodes[3].value == "中文", "decode and locate string");
    check(doc.path(4) == R"(users[0]["a.b"])" && doc.raw(4) == "18446744073709551619", "lossless number");
    check(doc.formatted().contains("18446744073709551619") &&
          compare(doc, parse(doc.formatted())).isEmpty(), "format round trip");
    auto keyed = parse(R"({"a\u002Eb" : "abc","ok":true})");
    auto rename = keyed.edit(1, true, "x\"y");
    check(keyed.text.mid(rename.begin, rename.end - rename.begin) == R"("a\u002Eb")" &&
          rename.replacement == R"("x\"y")", "rename escaped key only");
    check(!keyed.edit(1, true, "ok").error.isEmpty() && !keyed.edit(2, false, "1,2").error.isEmpty(),
          "reject duplicate key and invalid replacement");
    auto other = parse(R"({"ok": true, "users": [{"a.b":18446744073709551619, "name":"中文"}]})");
    check(compare(doc, other).isEmpty(), "ignore order and escapes");
    auto diff = compare(parse(R"({"x":[1,2],"gone":42})"), parse(R"({"x":[2,1],"new":true})"));
    check(diff.size() == 4 && diff[2].before == -1 && diff[3].after == -1, "array order, additions and removals");
    for (const auto *value : {"false", "null", "-1.2e-3", "\"\"", "[]", "{}"})
        check(parse(value).error.isEmpty(), "valid JSON root");
    for (const auto *value : {"", "[1,]", "[01]", "1.", "true false", "{\"a\":1,\"a\":2}", "\"\\x\""})
        check(!parse(value).error.isEmpty(), "reject invalid or ambiguous input");
    check(!parse(QString(130, '[') + QString(130, ']')).error.isEmpty(), "bound recursion");
    check(!parse(QString(maxBytes + 1, ' ')).error.isEmpty(), "bound input");
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir settings, project;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QCoreApplication::setOrganizationName("SimpleIDE.PreviewTests");
    try {
        core();
        app.setStyle("Fusion");
        app.setPalette(theme::palette());
        appearance::applyUiFont();
        ProjectWindow main(project.path());
        main.show();
        QAction *global = nullptr;
        for (auto action : main.findChildren<QAction *>())
            if (action->property("commandId") == "jsonViewer") global = action;
        auto quick = main.findChild<QToolButton *>("viewCurrentJson");
        check(global && quick && !quick->isVisible(), "global entry without an open document");
        global->trigger();
        auto window = main.tabs->currentWidget();
        check(window && window->objectName() == "jsonTab" && !window->isWindow(), "editor tab");
        auto input = window->findChild<QPlainTextEdit *>("jsonInput");
        check(input && input->toPlainText().isEmpty(), "no implicit clipboard read");
        auto mode = window->findChild<QAction *>("jsonTreeMode");
        auto checkEmptyMode = [&] {
            check(mode && mode->isChecked() && mode->isEnabled(), "empty tree mode stays active");
            check(!window->findChild<QAction *>("jsonCompare")->isEnabled(), "empty comparison disabled");
            mode->trigger();
            check(input->isVisible() && window->focusWidget() == input, "empty tree returns focus to input");
        };
        checkEmptyMode();
        main.resize(1350, 780);
        const QString text = R"({"name":"demo","scripts":{"dev":"vite user_id","build":"vite build","CNY":"2544598739368542612","IDR":"2544598739368542616","履行完毕":"2544598739368542618"},"users":[{"name":"中文","JPY":"2544598739368542617"}],"enabled":true,"timeout":300,"disabled":null})";
        const auto sample = jsonview::parse(text).formatted();
        QApplication::clipboard()->setText(sample);
        QTest::keySequence(input, QKeySequence::Paste);
        check(input->toPlainText() == sample, "paste into empty window");
        auto tree = window->findChild<QTreeView *>("jsonTree");
        check(tree, "standalone JSON tree");
        auto model = tree->model();
        QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::Fatal);
        check(QTest::qWaitFor([&] { return model->rowCount() == 1 && tree->isVisible(); }), "load async");
        auto root = model->index(0, 0);
        check(!input->isVisible() && tree->isHeaderHidden() && model->columnCount() == 1, "inline single pane");
        tree->collapse(root);
        check(!tree->isExpanded(root), "fold inline");
        tree->expand(root);
        auto textMode = window->findChild<QAction *>("jsonTextMode");
        check(textMode && textMode->isEnabled(), "formatted mode available");
        check(model->rowCount(root) == 7 && root.data().toString().isEmpty() &&
              model->index(6, 0, root).data() == "}" && model->index(0, 0, root).data() == "name", "original order");
        // The same value prefix must start at the same pixel for mixed-width sibling keys.
        auto scripts = model->index(1, 0, root);
        auto valueStart = [&](int row) {
            QImage image(640, 48, QImage::Format_RGB32);
            image.fill(Qt::black);
            QStyleOptionViewItem option;
            option.widget = tree;
            option.rect = image.rect();
            QPainter painter(&image);
            tree->itemDelegate()->paint(&painter, option, model->index(row, 0, scripts));
            painter.end();
            for (int x = 0; x < image.width(); ++x)
                for (int y = 0; y < image.height(); ++y) {
                    auto pixel = image.pixelColor(x, y);
                    if (pixel.green() - pixel.red() > 30) return x;
                }
            return -1;
        };
        auto start = valueStart(2);
        check(start > 0 && start == valueStart(3) && start == valueStart(4), "align sibling values");
        const auto currency = model->index(2, 0, scripts);
        auto bounds = tree->visualRect(currency);
        auto left = QPoint(bounds.left() + start, bounds.center().y());
        auto right = left + QPoint(QFontMetrics(tree->font()).horizontalAdvance("2544"), 0);
        QTest::mousePress(tree->viewport(), Qt::LeftButton, Qt::NoModifier, right);
        QTest::mouseMove(tree->viewport(), left);
        QTest::mouseRelease(tree->viewport(), Qt::LeftButton, Qt::NoModifier, left);
        QTest::keySequence(tree, QKeySequence::Copy);
        check(QApplication::clipboard()->text() == "2544" && !tree->findChild<QLineEdit *>("jsonField"),
              "reverse drag within value only selects");
        tree->customContextMenuRequested(left);
        auto selectionMenu = tree->findChild<QMenu *>();
        check(selectionMenu, "selection context menu");
        QApplication::clipboard()->clear();
        for (auto action : selectionMenu->actions())
            if (action->text() == "复制选中文字") action->trigger();
        selectionMenu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        check(QApplication::clipboard()->text() == "2544", "copy selection from menu");
        auto search = window->findChild<QLineEdit *>("jsonSearch");
        auto bar = qobject_cast<QToolBar *>(mode->parent());
        check(bar && qAbs(search->mapTo(window, search->rect().center()).y() -
                          bar->mapTo(window, bar->rect().center()).y()) <= 3, "one toolbar row");
        auto sensitive = window->findChild<QToolButton *>("jsonCaseSensitive");
        auto word = window->findChild<QToolButton *>("jsonWholeWord");
        auto count = window->findChild<QLabel *>("jsonMatchCount");
        check(sensitive && word && count && !sensitive->isChecked() && !word->isChecked(), "search defaults");
        search->setText("jpy");
        check(count->text() == "1/1", "ignore case by default");
        sensitive->click();
        check(count->text() == "0", "refresh case sensitive keys");
        search->setText("VITE");
        word->click();
        check(count->text() == "0", "case sensitive whole values");
        sensitive->click();
        check(count->text() == "1/2", "whole word inside values");
        QTest::keyClick(search, Qt::Key_Return);
        check(count->text() == "2/2", "filtered navigation");
        for (auto part : {"中", "2544", "user", "v.te", "buil"}) {
            search->setText(part);
            check(count->text() == "0", "literal Unicode whole word boundaries");
        }
        search->setText("中文");
        check(count->text() == "1/1", "whole Chinese value");
        word->click();
        check(tree->currentIndex().data() == "name" && tree->isExpanded(tree->currentIndex().parent()),
              "search reveals nested value");
        search->setText("build");
        check(tree->currentIndex().data() == "build", "search keys");
        search->setText("JPY");
        check(tree->currentIndex().data(Qt::UserRole) == "2544598739368542617", "string digits preserved");
        QTest::keyClick(search, Qt::Key_Escape);
        check(search->text().isEmpty(), "escape clears search");
        QTest::qWait(100);
        if (argc > 1) window->grab().save(QString::fromLocal8Bit(argv[1]));
        check(!window->findChild<QAction *>("jsonFormat"), "no manual format button");
        check(word->mapTo(window, word->rect().topRight()).x() == tree->mapTo(window, tree->rect().topRight()).x(),
              "search flush with content");
        QFile baseline(settings.filePath("before.json"));
        check(baseline.open(QIODevice::WriteOnly), "write comparison fixture");
        baseline.write(text.toUtf8().replace("300", "200"));
        baseline.close();
        window->findChild<QAction *>("jsonCompare")->trigger();
        auto choose = window->findChild<QPushButton *>("jsonChooseComparison");
        check(choose && choose->isVisible() && !window->findChild<QFileDialog *>(), "non-modal comparison drop target");
        if (argc > 1) { QTest::qWait(50); window->grab().save(QString::fromLocal8Bit(argv[1]) + "-compare.png"); }
        choose->click();
        auto picker = window->findChild<QFileDialog *>();
        check(picker, "comparison chooser");
        picker->fileSelected(baseline.fileName());
        picker->close();
        auto changes = window->findChild<QTreeView *>("jsonDifferences");
        check(changes && QTest::qWaitFor([&] { return changes->model()->rowCount() == 1; }),
              "compare file asynchronously");
        check(changes->model()->index(0, 0).data() == "timeout" &&
              changes->model()->index(0, 1).data() == "200" &&
              changes->model()->index(0, 2).data() == "300", "comparison columns");
        if (argc > 1) window->grab().save(QString::fromLocal8Bit(argv[1]) + "-diff.png");
        check(changes->isVisible() && changes->window() == window->window(), "inline comparison");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        window->findChild<QAction *>("jsonOpenFile")->trigger();
        auto external = window->findChild<QFileDialog *>();
        check(external, "external file picker");
        external->fileSelected(baseline.fileName());
        external->close();
        auto newFileOpened = [&] {
            auto page = main.tabs->currentWidget();
            return page != window && page->findChild<QPlainTextEdit *>("jsonInput")->toPlainText().contains("200");
        };
        auto tabs = static_cast<EditorTabs *>(main.tabs);
        check(QTest::qWaitFor(newFileOpened) && input->toPlainText() == sample, "open file in separate tab");
        tabs->closePage(tabs->currentWidget());
        auto firstField = [&] { return model->index(0, 0, model->index(0, 0)); };
        for (auto action : bar->actions()) check(action->text() != "清空", "no clear button");
        for (auto key : {Qt::Key_Backspace, Qt::Key_Delete}) {
            tree->setCurrentIndex(firstField());
            QTest::keyClick(tree, key);
            check(input->toPlainText() == sample, "single field cannot clear document");
            tree->collapse(model->index(0, 0));
            QTest::keySequence(tree, QKeySequence::SelectAll);
            QTest::keyClick(tree, key);
            check(input->isVisible() && input->document()->isEmpty(), "delete folded selection");
            checkEmptyMode();
            QTest::keySequence(input, QKeySequence::Undo);
            check(input->toPlainText() == sample, "undo clear restores original text");
            check(QTest::qWaitFor([&] { return tree->isVisible() && tree->isEnabled() && firstField().data() == "name"; }),
                  "tree restored after clear");
        }
        tree->collapse(model->index(0, 0));
        QTest::keySequence(tree, QKeySequence::SelectAll);
        QTest::keySequence(tree, QKeySequence::Copy);
        auto clipboard = QApplication::clipboard();
        check(clipboard->text() == sample && !clipboard->mimeData()->hasHtml(), "copy all plain even folded");
        clipboard->setText(R"({"other":42})");
        QTest::keySequence(tree, QKeySequence::Paste);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data() == "other"; }),
              "paste replaces entire selected JSON");
        QTest::keySequence(tree, QKeySequence::Undo);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data() == "name"; }),
              "undo whole replacement");
        tree->expand(model->index(0, 0));
        auto keyPoint = [&] {
            auto rect = tree->visualRect(firstField());
            return QPoint(rect.left() + 5, rect.center().y());
        };
        auto viewport = tree->viewport();
        for (bool reverse : {false, true}) {
            auto a = keyPoint(), b = tree->visualRect(firstField()).center();
            if (reverse) std::swap(a, b);
            QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, a);
            QTest::mouseMove(viewport, b);
            QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, b);
            QTest::keySequence(tree, QKeySequence::Copy);
            check(clipboard->text() == R"("name": "demo")" && !clipboard->mimeData()->hasHtml(), "copy pair");
        }
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, keyPoint());
        QTest::keySequence(tree, QKeySequence::Copy);
        check(clipboard->text() == "name", "click key copies key alone");
        textMode->trigger();
        auto view = window->findChild<QPlainTextEdit *>("jsonFormatted");
        check(view && view->toPlainText() == sample, "formatted before rename");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        clipboard->setText("description");
        QTest::keySequence(tree, QKeySequence::Paste);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data() == "description"; }) &&
              firstField().data(Qt::UserRole) == "demo", "paste targets the key");
        textMode->trigger();
        check(view->toPlainText() == jsonview::parse(input->toPlainText()).formatted() &&
              view->toPlainText().contains("description"), "formatted after rename");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, keyPoint());
        auto finish = keyPoint() + QPoint(QFontMetrics(tree->font()).horizontalAdvance("desc"), 0);
        QTest::mouseMove(viewport, finish);
        QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, finish);
        check(!tree->findChild<QLineEdit *>("jsonField") && firstField().data() == "description",
              "drag selects without editor");
        QTest::keySequence(tree, QKeySequence::Copy);
        check(clipboard->text() == "desc", "copy dragged substring");
        clipboard->setText("test");
        QTest::keySequence(tree, QKeySequence::Paste);
        check(QTest::qWaitFor([&] { return firstField().data() == "testription"; }), "paste into selection");
        QTest::keySequence(tree, QKeySequence::Undo);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data() == "description"; }),
              "undo partial paste");
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, keyPoint());
        QTest::mouseDClick(viewport, Qt::LeftButton, Qt::NoModifier, keyPoint());
        auto name = tree->findChild<QLineEdit *>("jsonField");
        check(name && name->text() == "description", "double-click edits key");
        QTest::keySequence(name, QKeySequence::SelectAll);
        QTest::keyClicks(name, "name");
        QTest::keyClick(name, Qt::Key_Return);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data() == "name"; }) &&
              input->toPlainText() == sample, "edit key independently");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, tree->visualRect(firstField()).center());
        QTest::keySequence(tree, QKeySequence::Copy);
        check(QApplication::clipboard()->text() == "demo", "copy selected string");
        QApplication::clipboard()->setText("00123");
        QTest::keySequence(tree, QKeySequence::Paste);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data(Qt::UserRole) == "00123"; }) &&
              input->toPlainText() == QString(sample).replace("demo", "00123"), "paste only one string");
        check(tree->currentIndex() == firstField(), "selection follows edited value");
        auto point = tree->visualRect(firstField()).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        auto field = tree->findChild<QLineEdit *>("jsonField");
        check(field && field->isVisible(), "edit inline");
        QTest::keyClicks(field, "hello");
        QTest::keyClick(field, Qt::Key_Return);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data(Qt::UserRole) == "hello"; }),
              "commit inline value");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::keyClick(tree, Qt::Key_F2);
        field = tree->findChild<QLineEdit *>("jsonField");
        check(field && field->isVisible(), "F2 edits selection");
        QTest::keyClicks(field, "discard");
        QTest::keyClick(field, Qt::Key_Escape);
        check(input->toPlainText().contains("hello"), "cancel inline edit");
        QTest::keySequence(tree, QKeySequence::Undo);
        check(QTest::qWaitFor([&] { return tree->isEnabled() && firstField().data(Qt::UserRole) == "00123"; }),
              "undo tree edit");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        tree->customContextMenuRequested(tree->visualRect(firstField()).center());
        auto fieldMenu = tree->findChild<QMenu *>();
        check(fieldMenu, "field context menu");
        fieldMenu->close();
        for (auto action : fieldMenu->actions())
            if (action->text() == "修改键名") action->trigger();
        field = tree->findChild<QLineEdit *>("jsonField");
        check(field && field->text() == "name", "rename selected key");
        QTest::keyClicks(field, "title");
        QTest::keyClick(field, Qt::Key_Return);
        check(QTest::qWaitFor([&] { return firstField().data() == "title"; }) &&
              firstField().data(Qt::UserRole) == "00123", "rename keeps value");
        input->setPlainText("{\n  \"bad\": }");
        auto error = window->findChild<QToolButton *>("jsonError");
        check(QTest::qWaitFor([&] { return error->isVisible() && error->isEnabled(); }), "locatable error");
        error->click();
        check(input->textCursor().blockNumber() == 1 && input->textCursor().positionInBlock() == 9,
              "locate error in temporary input");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        input->setPlainText("[1]");
        input->setPlainText("{\"latest\":true}");
        check(QTest::qWaitFor([&] {
            return model->index(0, 0, model->index(0, 0)).data() == "latest";
        }), "latest snapshot wins");
        global->trigger();
        check(tabs->count() == 2 && tabs->currentWidget() != window && tabs->tabText(0) != tabs->tabText(1) &&
              input->toPlainText().contains("latest"), "global entry opens independent scratch tab");
        tabs->closePage(tabs->currentWidget());
        QFile file(project.filePath("package.JSON"));
        check(file.open(QIODevice::WriteOnly) && file.write("{}") == 2, "project fixture");
        file.close();
        QSettings().setValue("editor/jsonMode", 1);
        main.open("package.JSON");
        auto editor = static_cast<Editor *>(main.tabs->currentWidget());
        check(editor && !editor->hasPreview() && editor->code->isVisible() && quick->isVisible(),
              "project JSON always opens as code");
        editor->code->setText(text);
        editor->code->setModified(true);
        quick->click();
        check(tabs->currentWidget() != window && input->toPlainText().contains("latest"), "quick entry isolated");
        tabs->closePage(window);
        window = tabs->currentWidget();
        input = window->findChild<QPlainTextEdit *>("jsonInput");
        tree = window->findChild<QTreeView *>("jsonTree");
        model = tree->model();
        check(input->toPlainText() == text, "quick entry includes unsaved changes");
        textMode = window->findChild<QAction *>("jsonTextMode");
        check(QTest::qWaitFor([&] { return textMode->isEnabled(); }), "compact JSON ready");
        textMode->trigger();
        auto formatted = window->findChild<QPlainTextEdit *>("jsonFormatted");
        check(formatted && formatted->isVisible() && formatted->isReadOnly(), "formatted view");
        QTest::keySequence(formatted, QKeySequence::SelectAll);
        QTest::keySequence(formatted, QKeySequence::Copy);
        check(clipboard->text() == sample && !clipboard->mimeData()->hasHtml() &&
              input->toPlainText() == text, "formatted plain copy preserves source");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        input->clear();
        check(editor->code->text() == text && editor->code->isModified(), "scratch changes isolated");
        check(file.open(QIODevice::ReadOnly) && file.readAll() == "{}", "no write to project");
        file.close();
        editor->code->setModified(false);
        Editor other;
        other.load("readme.md", "# heading", false);
        check(other.hasPreview() && other.previewMode() == 2, "Markdown still embedded");
        other.setFilePath("renamed.json");
        check(!other.hasPreview() && other.code->text() == "# heading", "rename to JSON keeps source");
        auto projectTree = static_cast<ProjectTree *>(main.tree);
        QTreeWidgetItem item;
        item.setData(0, Qt::UserRole, "package.JSON");
        std::unique_ptr<QMimeData> mime(projectTree->mimeData({&item}));
        check(mime && main.tabs->currentWidget() == window, "quick button creates tab");
        auto drop = [&](const QMimeData *data) {
            auto target = window->childAt(window->rect().center());
            if (!target) target = window;
            QDragEnterEvent enter(QPoint(10, 10), Qt::MoveAction | Qt::CopyAction, data,
                                  Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(target, &enter);
            check(enter.isAccepted() && enter.dropAction() == Qt::CopyAction, "accept copy only");
            QDropEvent release(QPointF(10, 10), Qt::MoveAction | Qt::CopyAction, data,
                               Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(target, &release);
            check(release.isAccepted() && release.dropAction() == Qt::CopyAction, "drop copies content");
        };
        drop(mime.get());
        check(QTest::qWaitFor([&] { return input->toPlainText() == "{}" && tree->isVisible(); }),
              "tree file drops into JSON tab");
        check(QFile::exists(file.fileName()), "drop never moves project file");
        QApplication::clipboard()->setText(sample);
        QTest::keySequence(tree, QKeySequence::Paste);
        check(input->toPlainText() == sample, "paste from tree replaces the previous document");
        check(QTest::qWaitFor([&] { return model->rowCount() == 1 && tree->isEnabled(); }), "new tree");
        window->findChild<QAction *>("jsonCompare")->trigger();
        editor->code->setText(text.toUtf8().replace("300", "100"));
        editor->code->setModified(true);
        drop(mime.get());
        auto diff = window->findChild<QTreeView *>("jsonDifferences");
        check(QTest::qWaitFor([&] { return diff->isVisible() && diff->model()->rowCount() == 1; }) &&
              diff->model()->index(0, 1).data() == "100" && main.tabs->currentWidget() == window &&
              input->toPlainText() == sample && QFile::exists(file.fileName()), "compare project draft by drop");
        editor->code->setModified(false);
        QMimeData urls;
        urls.setUrls({QUrl::fromLocalFile(baseline.fileName())});
        drop(&urls);
        check(QTest::qWaitFor([&] { return diff->model()->index(0, 1).data() == "200"; }),
              "compare external drop over results");
        window->findChild<QAction *>("jsonTreeMode")->trigger();
        drop(&urls);
        check(QTest::qWaitFor(newFileOpened) && input->toPlainText() == sample, "external drop isolated");
        tabs->closePage(tabs->currentWidget());
        static_cast<EditorTabs *>(main.tabs)->closePage(window);
        check(main.tabs->currentWidget() == editor && main.tabs->count() == 1, "close tool, keep file");
        global->trigger();
        check(main.tabs->currentWidget()->findChild<QPlainTextEdit *>("jsonInput")->toPlainText().isEmpty(),
              "reopen without stale text");
        auto widePage = main.tabs->currentWidget();
        auto wideTree = widePage->findChild<QTreeView *>("jsonTree");
        auto wideMode = widePage->findChild<QAction *>("jsonTextMode");
        const auto longValue = QString(2400, 'M') + "END";
        QApplication::clipboard()->setText("{\"key\":\"" + longValue + "\"}");
        QTest::keySequence(widePage->findChild<QPlainTextEdit *>("jsonInput"), QKeySequence::Paste);
        check(QTest::qWaitFor([&] { return wideTree->isVisible() &&
            wideTree->horizontalScrollBar()->maximum() > 10000; }), "tree includes full value in width");
        auto key = wideTree->model()->index(0, 0, wideTree->model()->index(0, 0));
        check(key.data(Qt::UserRole) == longValue, "long JSON value not truncated");
        auto pan = [](QAbstractScrollArea *area) {
            QWheelEvent event(QPointF(40, 40), QPointF(40, 40), QPoint(-80, 0), {}, Qt::NoButton,
                              Qt::NoModifier, Qt::ScrollUpdate, false);
            QApplication::sendEvent(area->viewport(), &event);
            check(area->horizontalScrollBar()->value() == 80, "viewer trackpad horizontal pan");
        };
        pan(wideTree);
        auto horizontal = wideTree->horizontalScrollBar();
        horizontal->setValue(horizontal->maximum());
        check(wideTree->visualRect(key).left() < -10000, "tree moves content to the left");
        wideTree->collapseAll();
        check(QTest::qWaitFor([&] { return horizontal->maximum() == 0; }), "collapsed tree resets range");
        wideTree->expandAll();
        check(QTest::qWaitFor([&] { return horizontal->maximum() > 10000; }), "expanded tree restores range");
        wideMode->trigger();
        pan(widePage->findChild<QPlainTextEdit *>("jsonFormatted"));
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
