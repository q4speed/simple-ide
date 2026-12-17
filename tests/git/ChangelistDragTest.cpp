// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include "changelists.h"
#include "git/gitui.h"
#include "git/localchangespanel.h"
#include <QtTest>
#include <stdexcept>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
QByteArray git(QString root, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(root);
    p.start("git", args);
    check(p.waitForFinished(10000) && p.exitCode() == 0, "git fixture");
    return p.readAllStandardOutput().trimmed();
}
void put(QString path, QByteArray bytes) {
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "fixture write");
    file.write(bytes);
}
bool await(std::function<bool()> fn) {
    QElapsedTimer timer;
    timer.start();
    while (!fn() && timer.elapsed() < 10000)
        QTest::qWait(10);
    return fn();
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    workbench::applyStyle(app);
    QCoreApplication::setOrganizationName("SimpleIDE.ChangelistDragTest");
    QTemporaryDir preferences, project;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    auto root = QFileInfo(project.path()).canonicalFilePath();
    try {
        git(root, {"init", "-q"});
        git(root, {"config", "user.name", "Fixture"});
        git(root, {"config", "user.email", "fixture@example.invalid"});
        put(root + "/a.cpp", "old\n");
        put(root + "/b.js", "old\n");
        git(root, {"add", "."});
        git(root, {"commit", "-qm", "base"});
        put(root + "/a.cpp", "draft-a\n");
        put(root + "/b.js", "draft-b\n");
        git(root, {"add", "b.js"});
        auto beforeIndex = git(root, {"write-tree"}), beforeDiff = git(root, {"diff"});
        auto store = changelists::Store::acquire(root);
        QString hardware, initial = store->defaultId();
        check(store->observe({"a.cpp", "b.js"}).isEmpty() && store->create("硬件管理", &hardware).isEmpty(),
              "create empty drag target");
        LocalChangesPanel panel(root);
        panel.resize(900, 380);
        panel.show();
        auto view = panel.findChild<ChangedFilesView *>("localChangesFiles");
        check(await([&] { return !view->loading() && view->findPath("a.cpp").isValid(); }),
              "drag view ready");
        auto group = [&](QString id) {
            auto model = view->model();
            for (int row = 0; row < model->rowCount(view->rootIndex()); ++row) {
                auto index = model->index(row, 0, view->rootIndex());
                if (index.data(Qt::UserRole + 2).toString() == id)
                    return index;
            }
            return QModelIndex{};
        };
        auto payload = [&](QSet<QString> paths) {
            view->selectionModel()->clearSelection();
            QModelIndexList indexes;
            for (const auto &path : paths) {
                auto index = view->findPath(path);
                check(index.isValid(), "source path present");
                indexes << index;
                view->selectionModel()->select(index,
                                               QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
            view->selectionModel()->setCurrentIndex(indexes.first(), QItemSelectionModel::NoUpdate);
            return std::unique_ptr<QMimeData>(view->model()->mimeData(indexes));
        };
        auto drop = [&](const QMimeData *mime, QString target, QString bodyPath = {}) {
            auto index = group(target);
            check(index.isValid(), "target heading exists");
            auto hit = bodyPath.isEmpty() ? index : view->findPath(bodyPath);
            view->scrollTo(hit);
            QTest::qWait(10);
            auto point = view->visualRect(hit).center();
            auto before = view->viewport()->grab().toImage();
            QDragEnterEvent enter(point, Qt::MoveAction, mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &enter);
            check(enter.isAccepted(), "drag enter accepted");
            QDragMoveEvent move(point, Qt::MoveAction, mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &move);
            check(move.isAccepted(), "whole category region accepts drag move");
            auto highlighted = view->viewport()->grab().toImage();
            auto row = view->visualRect(index);
            auto scale = highlighted.devicePixelRatio();
            if (row.top() >= 0) {
                auto sample = QPoint(qRound(4 * scale), qRound(row.top() * scale));
                check(highlighted.pixelColor(sample).blue() > before.pixelColor(sample).blue() + 30,
                      "valid target heading shows theme accent border even while hovering a file");
            }
            if (!bodyPath.isEmpty() && argc > 1)
                view->grab().save(QString::fromLocal8Bit(argv[1]) + ".hover.png");
            QDropEvent event(QPointF(point), Qt::MoveAction, mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view->viewport(), &event);
            check(event.isAccepted() && event.dropAction() == Qt::MoveAction,
                  "viewport drop moves classification");
        };
        check(view->model()->flags(view->findPath("a.cpp")).testFlag(Qt::ItemIsDragEnabled) &&
                  view->model()->flags(group(hardware)).testFlag(Qt::ItemIsDropEnabled),
              "only files drag and category headings accept drops");
        auto one = payload({"a.cpp"});
        check(one && !one->hasUrls(), "drag payload contains no filesystem URLs");
        drop(one.get(), hardware);
        check(await([&] {
                  return !view->loading() &&
                         view->findPath("a.cpp").data(Qt::UserRole + 2).toString() == hardware;
              }),
              "single file moves into previously empty category");
        check(store->owner("a.cpp") == hardware && store->defaultId() == initial,
              "drag does not change default");
        check(!view->model()->canDropMimeData(one.get(), Qt::MoveAction, -1, 0, group(hardware)),
              "same-category drag is a no-op");
        auto overFile = payload({"b.js"});
        drop(overFile.get(), hardware, "a.cpp");
        check(await([&] { return !view->loading() && store->owner("b.js") == hardware; }),
              "dropping on a category's existing file moves into that category without aiming at title");
        auto mixed = payload({"a.cpp", "b.js"});
        drop(mixed.get(), initial);
        check(await([&] {
                  return !view->loading() && store->owner("a.cpp") == initial &&
                         store->owner("b.js") == initial;
              }),
              "multi-selection across groups can move together");
        view->collapse(group(hardware));
        auto both = payload({"a.cpp", "b.js"});
        drop(both.get(), hardware);
        check(await([&] {
                  return !view->loading() && store->owner("a.cpp") == hardware &&
                         store->owner("b.js") == hardware;
              }),
              "multiple files move into collapsed group");
        check(view->isExpanded(group(hardware)), "target expands after drop");
        QSet<QString> selected;
        for (auto index : view->selectionModel()->selectedRows())
            selected << index.data(Qt::UserRole).toString();
        check(selected == QSet<QString>{"a.cpp", "b.js"}, "moved files remain selected after async refresh");
        QMimeData outside;
        outside.setUrls({QUrl::fromLocalFile(root + "/a.cpp")});
        check(!view->model()->canDropMimeData(&outside, Qt::MoveAction, -1, 0, group(initial)),
              "external filesystem drops rejected");
        check(!view->model()->canDropMimeData(both.get(), Qt::MoveAction, -1, 0, view->findPath("b.js")) &&
                  !view->model()->canDropMimeData(both.get(), Qt::MoveAction, 0, 0, group(initial)),
              "files and insertion gaps are not category targets");
        check(!view->model()->mimeData({group(hardware)}), "category rows cannot be dragged as files");
        ChangedFilesView readonly;
        check(readonly.dragDropMode() == QAbstractItemView::NoDragDrop,
              "other changed-file views stay read-only");
        check(git(root, {"write-tree"}) == beforeIndex && git(root, {"diff"}) == beforeDiff,
              "drag never stages or changes disk content");
        QFile a(root + "/a.cpp"), b(root + "/b.js");
        check(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly) && a.readAll() == "draft-a\n" &&
                  b.readAll() == "draft-b\n",
              "source files preserved");
        if (argc > 1)
            panel.grab().save(QString::fromLocal8Bit(argv[1]));
        view->clear();
        check(!view->model()->canDropMimeData(both.get(), Qt::MoveAction, -1, 0, {}),
              "stale drag after model clear rejected");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
