// SPDX-License-Identifier: GPL-3.0-only
#include "project/projectwindow_p.h"
#include "common/dialogui.h"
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
    QCoreApplication::setOrganizationName("SimpleIDE.CopyTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    workbench::applyStyle(app);
    try {
        const auto deep = QString("d/").repeated(48) + ".hidden";
        const QByteArray bytes("ab\0cd", 5);
        put(root.filePath("source/" + deep), bytes);
        put(root.filePath("source/one.txt"), "one");
        put(root.filePath("target/keep.txt"), "keep");
        put(root.filePath("keep.txt"), "other");
        QDir(root.path()).mkpath("source/empty");
        const QStringList sources{root.filePath("source")};
        check(!documents::copyPaths(root.path(), sources, "source/d").error.isEmpty(), "recursive paste");
        std::atomic_bool cancel{true};
        check(!documents::copyPaths(root.path(), sources, "target", &cancel).error.isEmpty(), "cancel");
        check(!QFile::exists(root.filePath("target/source")), "no partial directory");

        ProjectWindow w(root.path());
        w.show();
        auto treeItem = [&](const QString &path) -> QTreeWidgetItem * {
            for (QTreeWidgetItemIterator it(w.tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole + 1).toString() == path)
                    return *it;
            return nullptr;
        };
        check(await([&] { return treeItem("source") && treeItem("target"); }), "initial tree");
        auto tree = w.tree;
        treeItem("source")->setExpanded(true);
        check(await([&] { return treeItem("source/one.txt") != nullptr; }), "child");
        tree->setFocus();
        tree->setCurrentItem(treeItem("source"), 0, QItemSelectionModel::ClearAndSelect);
        treeItem("source/one.txt")->setSelected(true);
        treeItem("keep.txt")->setSelected(true);
        QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier);
        const auto mime = app.clipboard()->mimeData();
        check(mime && mime->urls().size() == 2, "selected descendants copied once");
        tree->setCurrentItem(treeItem("target"), 0, QItemSelectionModel::ClearAndSelect);
        QTest::keyClick(tree, Qt::Key_V, Qt::ControlModifier);
        check(await([&] { return treeItem("target/source") != nullptr; }), "tree refresh");
        treeItem("target/source")->setExpanded(true);
        check(await([&] { return treeItem("target/source/empty") != nullptr; }), "empty folder visible");
        check(read(root.filePath("target/source/" + deep)) == bytes, "nested hidden file");
        check(QFileInfo(root.filePath("target/source/empty")).isDir(), "empty folder");
        check(read(root.filePath("target/keep.txt")) == "keep" &&
              read(root.filePath("target/keep 副本.txt")) == "other", "keep both files");

        auto trigger = [&](const QString &path, const QString &label) {
            tree->setCurrentItem(treeItem(path), 0, QItemSelectionModel::ClearAndSelect);
            std::unique_ptr<QMenu> menu(w.createProjectMenu(path));
            for (auto action : menu->actions())
                if (action->text() == label && action->isEnabled()) {
                    action->trigger();
                    return;
                }
            throw std::runtime_error("missing menu action");
        };
        trigger("source", "复制");
        trigger("target/keep.txt", "粘贴");
        check(read(root.filePath("target/source 副本/one.txt")) == "one", "paste on file");
        check(read(root.filePath("source/one.txt")) == "one", "source untouched");
        auto confirm = [&](auto trigger) {
            bool seen = false;
            QTimer timer;
            QObject::connect(&timer, &QTimer::timeout, &w, [&] {
                if (auto dialog = dynamic_cast<dialogui::Prompt *>(app.activeModalWidget())) {
                    if (dialog->objectName() == "deleteProjectFileDialog") {
                        seen = true;
                        dialog->button(QMessageBox::Ok)->click();
                    } else {
                        qWarning() << dialog->findChild<QLabel *>("dialogQuestion")->text();
                        dialog->reject();
                    }
                }
            });
            timer.start(10);
            trigger();
            check(seen, "confirm destructive operation");
        };
        auto undo = [&] { QTest::keySequence(tree, QKeySequence::Undo); };
        auto redo = [&] { QTest::keySequence(tree, QKeySequence::Redo); };
        bool prompted = false;
        QTimer unexpected;
        QObject::connect(&unexpected, &QTimer::timeout, &w, [&] {
            if (auto dialog = dynamic_cast<dialogui::Prompt *>(app.activeModalWidget())) {
                prompted = true;
                dialog->reject();
            }
        });
        put(root.filePath("target/source 副本/one.txt"), "two");
        unexpected.start(10);
        trigger("target", "撤销");
        unexpected.stop();
        check(prompted && read(root.filePath("target/source 副本/one.txt")) == "two",
              "a later edit blocks undo without removing the edited folder");
        put(root.filePath("target/source 副本/one.txt"), "one");
        prompted = false;
        unexpected.start(10);
        undo();
        unexpected.stop();
        check(!prompted, "undo paste skips confirmation");
        check(!QFileInfo::exists(root.filePath("target/source 副本")), "undo paste");
        app.clipboard()->clear();
        trigger("target", "重做");
        check(read(root.filePath("target/source 副本/one.txt")) == "one", "redo independent of clipboard");
        check(await([&] { return treeItem("target/source") && treeItem("target/keep 副本.txt"); }), "tree ready");
        tree->setCurrentItem(treeItem("target/source"), 0, QItemSelectionModel::ClearAndSelect);
        treeItem("target/keep 副本.txt")->setSelected(true);
        check(tree->selectedItems().size() == 2, "two targets selected");
        confirm([&] { QTest::keyClick(tree, Qt::Key_Delete); });
        check(!QFileInfo::exists(root.filePath("target/source")) &&
              !QFileInfo::exists(root.filePath("target/keep 副本.txt")), "delete mixed selection");
        undo();
        check(read(root.filePath("target/source/" + deep)) == bytes &&
              read(root.filePath("target/keep 副本.txt")) == "other", "restore mixed selection");
        check(await([&] { return treeItem("target/source") != nullptr; }), "tree restored");
        confirm(redo);
        check(!QFileInfo::exists(root.filePath("target/source")), "redo delete");
        put(root.filePath("target/keep 副本.txt"), "new");
        QTimer conflict;
        bool warned = false;
        QObject::connect(&conflict, &QTimer::timeout, &w, [&] {
            if (auto dialog = dynamic_cast<dialogui::Prompt *>(app.activeModalWidget())) {
                warned = dialog->findChild<QLabel *>("dialogQuestion")->text().contains("未覆盖");
                dialog->reject();
            }
        });
        conflict.start(10);
        undo();
        conflict.stop();
        check(warned, "conflict notice");
        check(read(root.filePath("target/keep 副本.txt")) == "new" &&
              !QFileInfo::exists(root.filePath("target/source")), "restore conflict preserves both");
        check(QFile::remove(root.filePath("target/keep 副本.txt")), "remove fixture");
        undo();
        check(read(root.filePath("target/keep 副本.txt")) == "other", "retry undo");
        trigger("source", "复制");
        trigger("target", "粘贴");
        check(await([&] { return w.statusBar()->currentMessage().contains("无法重做"); }),
              "new operation explains lost redo");
        redo();
        check(w.statusBar()->currentMessage().contains("没有可重做") && QFile::exists(root.filePath("target/source")),
              "redo stays invalid after new operation");
        trigger("target", "撤销");
        check(!QFileInfo::exists(root.filePath("target/source 副本 2")), "new operation is undoable");
#ifndef Q_OS_WIN
        QTemporaryDir external;
        check(QFile::link(".", external.filePath("loop")), "create link");
        auto result = documents::copyPaths(root.path(), {external.path()}, {});
        check(result.copied.size() == 1 && QFileInfo(root.filePath(result.copied.first() + "/loop")).isSymLink(),
              "external folder links not traversed");
#endif
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
