// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "changelists.h"
#include "configstore.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void put(const QString &path, QByteArray bytes) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
}
QByteArray read(const QString &path) {
    QFile f(path);
    check(f.open(QIODevice::ReadOnly), "read fixture");
    return f.readAll();
}
bool await(std::function<bool()> done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 6000)
        QTest::qWait(20);
    return done();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.RenameTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    workbench::applyStyle(app);
    const auto workspaceRoot = QFileInfo(root.path()).canonicalFilePath();
    try {
        put(root.filePath("one.txt"), "one");
        put(root.filePath("occupied.txt"), "keep");
        for (const auto &name : {QString("occupied.txt"), QString("../escape"), QString("bad/name"),
                                 QString("CON"), QString()}) {
            const auto result = documents::renamePath(root.path(), "one.txt", name);
            check(!result.changed && !result.error.isEmpty(), "invalid or occupied destination must fail");
            check(read(root.filePath("one.txt")) == "one" && read(root.filePath("occupied.txt")) == "keep",
                  "failed rename preserves both files");
        }
        check(!documents::renamePath(root.path(), "", "other").changed, "cannot rename project root");
        auto result = documents::renamePath(root.path(), "one.txt", "two.txt");
        check(result.changed && result.error.isEmpty() && read(root.filePath("two.txt")) == "one",
              "rename file");
        result = documents::renamePath(root.path(), "two.txt", "TWO.txt");
        check(result.changed && result.error.isEmpty() && read(root.filePath("TWO.txt")) == "one",
              "case-only rename");
        QTemporaryDir outside;
#ifndef Q_OS_WIN
        put(outside.filePath("external.txt"), "outside");
        check(QFile::link(outside.path(), root.filePath("alias")), "create directory symlink fixture");
        check(!documents::renamePath(root.path(), "alias/external.txt", "changed.txt").changed,
              "cannot rename outside project through symlink");
        check(read(outside.filePath("external.txt")) == "outside", "outside file unchanged");
#endif
        put(root.filePath("folder/nested/item.py"), "original\n");
        put(root.filePath("dest/existing.txt"), "keep");
        put(root.filePath("existing.txt"), "conflict");
        put(root.filePath("other/occupied.txt"), "other");
        check(!documents::moveFiles(root.path(), {"TWO.txt", "existing.txt"}, "dest").error.isEmpty() &&
                  read(root.filePath("TWO.txt")) == "one" && read(root.filePath("dest/existing.txt")) == "keep",
              "preflight the entire batch before moving anything");
        check(!documents::moveFiles(root.path(), {"occupied.txt", "other/occupied.txt"}, "dest").error.isEmpty(),
              "reject duplicate destination names");
        check(!documents::moveFiles(root.path(), {"TWO.txt"}, "..").error.isEmpty() &&
                  !documents::moveFiles(root.path(), {"folder"}, "folder").error.isEmpty() &&
                  !documents::moveFiles(root.path(), {"folder"}, "folder/nested").error.isEmpty() &&
                  !documents::moveFiles(root.path(), {"folder", "existing.txt"}, "dest").error.isEmpty() &&
                  QFile::exists(root.filePath("folder/nested/item.py")) &&
                  !documents::moveFiles(root.path(), {"TWO.txt"}, "alias").error.isEmpty(),
              "reject escapes, cycles, conflicting batches and linked destinations");
        QProcess git;
        git.setWorkingDirectory(root.path());
        git.start("git", {"init", "-q"});
        check(git.waitForFinished() && git.exitCode() == 0, "git fixture");
        auto lists = changelists::Store::acquire(root.path());
        QString group;
        check(lists->observe({"folder/nested/item.py"}).isEmpty() &&
                  lists->create("Later", &group).isEmpty() &&
                  lists->move({"folder/nested/item.py"}, group).isEmpty(),
              "prepare category");
        launches::Store configs(workspaceRoot);
        auto local = launches::currentFileConfig("folder/nested/item.py", {});
        local.cwd = "folder/nested";
        local.arguments = {"folder/nested/item.py"};
        auto shared = local;
        shared.id = "team";
        shared.shared = true;
        auto sibling = local;
        sibling.id = "sibling";
        sibling.options["target"] = "folder-other/demo.py";
        check(configs.save(configs.load(), {local, shared, sibling}).isEmpty(), "save run profiles");
        const auto teamBytes = read(configs.projectFile());
        ProjectWindow w(root.path());
        w.show();
        auto treeItem = [&](const QString &path) -> QTreeWidgetItem * {
            for (QTreeWidgetItemIterator it(w.tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole + 1).toString() == path)
                    return *it;
            return nullptr;
        };
        check(await([&] { return treeItem("folder") != nullptr; }), "initial tree loaded");
        treeItem("folder")->setExpanded(true);
        check(await([&] { return treeItem("folder/nested") != nullptr; }), "nested folder loaded");
        treeItem("folder/nested")->setExpanded(true);
        check(await([&] { return treeItem("folder/nested/item.py") != nullptr; }), "file row loaded");
        w.open("folder/nested/item.py");
        auto editor = static_cast<Editor *>(w.tabs->currentWidget());
        check(editor, "open document");
        editor->code->setCursorPosition(1, 0);
        editor->code->beginUndoAction();
        QTest::keyClicks(editor->code, "draft");
        QTest::keyClick(editor->code, Qt::Key_Return);
        editor->code->endUndoAction();
        const auto draft = editor->code->text();
        editor->code->undo();
        check(editor->code->text() == "original\n", "user typing must be undoable before rename");
        editor->code->redo();

        auto tree = static_cast<ProjectTree *>(w.tree);
        check(tree->selectionMode() == QAbstractItemView::ExtendedSelection &&
                  tree->dragEnabled() && tree->viewport()->acceptDrops(), "tree accepts multi-file drags");
        auto click = [&](const QString &path, Qt::KeyboardModifiers modifiers) {
            auto item = treeItem(path);
            check(item, "source item exists");
            tree->scrollToItem(item);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, modifiers, tree->visualItemRect(item).center());
        };
        auto drop = [&](const QString &folder, bool allowed = true) {
            std::unique_ptr<QMimeData> mime(tree->mimeData(tree->selectedItems()));
            auto item = treeItem(folder);
            check(item && mime, "internal file drag");
            tree->scrollToItem(item);
            auto point = tree->visualItemRect(item).center();
            QDragEnterEvent enter(point, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &enter);
            QDragMoveEvent move(point, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &move);
            if (!allowed) {
                check(!move.isAccepted(), "invalid drag target");
                QDragLeaveEvent leave;
                QApplication::sendEvent(tree->viewport(), &leave);
                return;
            }
            if (folder == "dest")
                check(await([&] { return item->isExpanded(); }), "hover expands a collapsed target");
            QDropEvent release(point, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(), &release);
            check(enter.isAccepted() && move.isAccepted() && release.isAccepted(), "folder accepts move");
        };
        click("existing.txt", Qt::NoModifier);
        click("TWO.txt", Qt::ShiftModifier);
        check(tree->selectedItems().size() >= 3, "shift selects a range of files");
        check(!tree->mimeData({treeItem("")}), "project root cannot be dragged");
        click("folder", Qt::NoModifier);
        drop("folder", false);
        drop("folder/nested", false);
        click("folder/nested/item.py", Qt::ControlModifier);
        click("TWO.txt", Qt::ControlModifier);
        check(tree->selectedItems().size() == 3, "mixed drag including a selected descendant");
        drop("dest");
        check(read(root.filePath("dest/folder/nested/item.py")) == "original\n" &&
                  !QFile::exists(root.filePath("dest/item.py")) && read(root.filePath("dest/TWO.txt")) == "one" &&
                  !treeItem("folder") && treeItem("dest/folder") && treeItem("dest/folder/nested/item.py") &&
                  !treeItem("dest/folder")->data(0, Qt::UserRole).isValid(), "move folder as one subtree");
        check(await([&] { return treeItem("dest/folder") && treeItem("dest/folder")->isExpanded() &&
                                  treeItem("dest/folder/nested") && treeItem("dest/folder/nested")->isExpanded(); }),
              "expanded descendants follow folder");
        check(editor->code->text() == draft && w.tabs->tabToolTip(w.tabs->indexOf(editor)) ==
                  "dest/folder/nested/item.py" && lists->owner("dest/folder/nested/item.py") == group,
              "open editor and changelist follow directory move");
        QTest::keySequence(tree, QKeySequence::Undo);
        check(treeItem("folder/nested/item.py") && treeItem("TWO.txt") &&
              QFile::exists(root.filePath("folder/nested/item.py")), "undo mixed drag");
        QTest::keySequence(tree, QKeySequence::Redo);
        check(treeItem("dest/folder/nested/item.py") && treeItem("dest/TWO.txt"), "redo mixed drag");
        click("dest/folder", Qt::NoModifier);
        click("dest/TWO.txt", Qt::ControlModifier);
        drop("");
        check(treeItem("folder/nested/item.py") && treeItem("TWO.txt") && editor->code->text() == draft,
              "drag folder and file back to project root");
        click("folder/nested/item.py", Qt::NoModifier);
        click("TWO.txt", Qt::ControlModifier);
        check(tree->selectedItems().size() == 2, "select files from different folders");
        drop("dest");
        check(read(root.filePath("dest/item.py")) == "original\n" && read(root.filePath("dest/TWO.txt")) == "one" &&
                  !treeItem("TWO.txt") && treeItem("dest/item.py")->parent() == treeItem("dest"),
              "move selection on disk and in tree");
        check(editor->code->isModified() && editor->code->text() == draft &&
                  w.tabs->tabToolTip(w.tabs->indexOf(editor)) == "dest/item.py" &&
                  restoreDraft(draftFile(workspaceRoot, "dest/item.py")).has_value(),
              "preserve unsaved buffer and move draft");
        QTest::keySequence(tree, QKeySequence::Undo);
        check(read(root.filePath("folder/nested/item.py")) == "original\n" &&
              read(root.filePath("TWO.txt")) == "one" && editor->code->text() == draft, "undo move");
        QTest::keySequence(tree, QKeySequence::Redo);
        check(read(root.filePath("dest/TWO.txt")) == "one" && editor->code->text() == draft, "redo move");
        // Wait for a disk scan after the move, not just the immediate UI reparenting.
        put(root.filePath("scan-marker.txt"), "scan");
        check(await([&] { return treeItem("scan-marker.txt") != nullptr; }), "post-move scan");
        auto nestedExpandable = [&] {
            return w.tree->model()->hasChildren(w.tree->indexFromItem(treeItem("folder/nested")));
        };
        check(treeItem("folder/nested") && treeItem("folder/nested")->childCount() == 0 && !nestedExpandable(),
              "empty source folder remains a drop target");
        click("dest/TWO.txt", Qt::NoModifier);
        drop("");
        check(read(root.filePath("TWO.txt")) == "one", "single file moves to project root");
        click("dest/item.py", Qt::NoModifier);
        drop("folder/nested");
        check(nestedExpandable(), "moving a file back restores the arrow");
        check(read(root.filePath("folder/nested/item.py")) == "original\n", "move editor back");
        auto rename = [&](const QString &path, const QString &name) {
            bool seen = false;
            QTimer::singleShot(0, &w, [&] {
                if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    seen = dialog->objectName() == "renameProjectPathDialog";
                    dialog->findChild<QLineEdit *>("renameProjectName")->setText(name);
                    if (argc > 1)
                        dialog->grab().save(QString::fromLocal8Bit(argv[1]));
                    dialog->accept();
                }
            });
            w.renameProjectPath(path);
            check(seen, "rename input dialog");
        };
        {
            std::unique_ptr<QMenu> menu(w.createProjectMenu("folder/nested/item.py"));
            bool found = false;
            for (auto a : menu->actions())
                found |= a->property("commandId") == "renamePath";
            check(found, "tree context menu exposes rename command");
        }
        rename("folder", "renamed");
        auto historyFromMenu = [&](const QString &label) {
            std::unique_ptr<QMenu> menu(w.createProjectMenu("existing.txt"));
            for (auto action : menu->actions()) {
                if (action->text() == label && action->isEnabled()) {
                    action->trigger();
                    return;
                }
            }
            throw std::runtime_error("missing generic tree history action");
        };
        historyFromMenu("撤销");
        check(QFile::exists(root.filePath("folder/nested/item.py")), "undo rename");
        historyFromMenu("重做");
        check(QFile::exists(root.filePath("renamed/nested/item.py")), "redo rename");
        auto migrated = configs.load();
        check(migrated.configs.size() == 3 && migrated.configs[0].cwd == "renamed/nested" &&
                  migrated.configs[0].options["target"] == "renamed/nested/item.py" &&
                  migrated.configs[0].arguments == local.arguments &&
                  migrated.configs[1].options["target"] == "folder-other/demo.py" &&
                  read(configs.projectFile()) == teamBytes,
              "migrate local paths only");
        check(QFileInfo::exists(root.filePath("renamed/nested/item.py")) &&
                  !QFileInfo::exists(root.filePath("folder")),
              "rename directory including children");
        check(w.tabs->currentWidget() == editor && editor->code->isModified() &&
                  editor->code->text() == draft,
              "rename preserves dirty editor instance and content");
        check(w.tabs->tabToolTip(w.tabs->currentIndex()) == "renamed/nested/item.py", "tab follows new path");
        check(editor->property("navigationPath") == QDir(workspaceRoot).filePath("renamed/nested/item.py"),
              "navigation follows new path");
        check(lists->owner("renamed/nested/item.py") == group, "rename preserves changelist membership");
        editor->code->undo();
        check(editor->code->text() == "original\n", "rename preserves undo history");
        editor->code->redo();
        check(editor->code->text() == draft, "rename preserves redo history");
        editor->code->append("later\n");
        check(await([&] {
                  auto d = restoreDraft(draftFile(workspaceRoot, "renamed/nested/item.py"));
                  return d && d->text.endsWith("later\n");
              }),
              "draft timer uses current path");
        check(!QFileInfo::exists(draftFile(workspaceRoot, "folder/nested/item.py")),
              "old draft key retired after successful backup");
        rename("renamed/nested/item.py", "entry.md");
        check(configs.load().configs.first().options["target"] == "renamed/nested/entry.md", "script rename");
        check(editor->hasPreview() && editor->code->text().endsWith("later\n"),
              "extension rename updates presentation without resetting text");
        for (auto action : shortcuts::commands(&w))
            if (action->property("commandId") == "save")
                action->trigger();
        check(!editor->code->isModified() && read(root.filePath("renamed/nested/entry.md")).contains("later"),
              "save writes renamed path");
        check(!QFileInfo::exists(root.filePath("renamed/nested/item.py")),
              "saving does not recreate old file");
        check(await([&] {
                  for (QTreeWidgetItemIterator it(w.tree); *it; ++it)
                      if ((*it)->data(0, Qt::UserRole + 1) == "renamed/nested/entry.md")
                          return true;
                  return false;
              }),
              "tree converges to renamed path after async scan");
        const QString target = "renamed/nested/entry.md";
        check(!documents::trashItem(workspaceRoot, ".").isEmpty() &&
                  !documents::trashItem(workspaceRoot, "..").isEmpty() &&
                  !documents::trashItem(workspaceRoot, "../outside").isEmpty(),
              "deletion rejects root and non-project paths");
        std::unique_ptr<QMenu> menu(w.createProjectMenu(target));
        auto remove = menu->findChild<QAction *>("deleteProjectFile");
        check(remove && remove->isEnabled(), "file context menu offers delete");
        w.tree->setCurrentItem(treeItem(target), 0, QItemSelectionModel::ClearAndSelect);
        auto respond = [&](auto trigger, bool accept, bool dirty = false) {
            bool seen = false;
            QTimer timer;
            QObject::connect(&timer, &QTimer::timeout, &w, [&] {
                auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
                if (!box)
                    return;
                if (dirty) {
                    seen = box->findChild<QLabel *>("dialogQuestion")->text().contains("未保存");
                } else if (box->objectName() == "deleteProjectFileDialog") {
                    seen = box->findChild<QLabel *>("dialogQuestion")->text().contains(target) && box->button(QMessageBox::Cancel)->isDefault() &&
                           box->button(QMessageBox::Cancel)->text() == "取消";
                    if (accept && seen) {
                        for (auto button : box->findChildren<QPushButton *>())
                            if (button == box->button(QMessageBox::Ok) && button->text() == "确认") {
                                button->click();
                                return;
                            }
                    }
                }
                box->reject();
            });
            timer.start(10);
            trigger();
            check(seen, "delete prompts with path and safe default or blocks a dirty buffer");
        };
        respond([&] { QTest::keyClick(w.tree, Qt::Key_Backspace); }, false);
        respond([&] { QTest::keyClick(w.tree, Qt::Key_Delete); }, false);
        check(QFileInfo::exists(root.filePath(target)) && w.tabs->indexOf(editor) >= 0,
              "cancel keeps file and tab");
        QTest::keyClicks(editor->code, "x");
        respond([&] { remove->trigger(); }, false, true);
        check(editor->code->isModified() && QFileInfo::exists(root.filePath(target)), "preserve draft");
        editor->code->undo();
        check(!editor->code->isModified(), "undo restores clean file");
        respond([&] { remove->trigger(); }, true);
        check(!QFileInfo::exists(root.filePath(target)) && !treeItem(target) && w.tabs->indexOf(editor) < 0,
              "confirmed deletion removes file, tree node and clean tab");
        w.close();
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
