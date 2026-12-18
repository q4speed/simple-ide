// SPDX-License-Identifier: GPL-3.0-only
#include "git/changedfilesview.h"
#include "../support/Modal.h"
#include "selectionhistory.h"
#include "blame.h"
#include "editor/editortabs.h"
#include "commitmodel.h"
#include "git/gitlogpanel.h"
#include "logmodel.h"
#include "project/projectwindow_p.h"
#include "common/theme.h"
#include "workspace.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
QByteArray git(QString root, QStringList args) {
    args.prepend("--literal-pathspecs");
    auto r = gitprocess::execute(root, args);
    check(!r.code, r.err.constData());
    return r.out.trimmed();
}
void put(QString path, QByteArray bytes) {
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write");
}
bool await(std::function<bool()> predicate) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < 5000)
        QTest::qWait(20);
    return predicate();
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, storage, config;
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    QCoreApplication::setOrganizationName("SimpleIDE.GitLogTests");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    workbench::applyStyle(app);
    appearance::applyUiFont();
    try {
        git(root.path(), {"init", "-b", "main"});
        git(root.path(), {"config", "user.name", "Fixture"});
        git(root.path(), {"config", "user.email", "fixture@example.invalid"});
        QDir().mkpath(root.filePath("new"));
        put(root.filePath("new/literal[1].txt"), "title: First\nowner: Team\nstatus: Draft\nnotes: Internal\n");
        put(root.filePath("new/literal1.txt"), "other\n");
        Workspace ws(root.path(), storage.path());
        auto scan = ws.scan();
        check(scan.untracked.contains("new/literal[1].txt") && scan.directoryChanges.value("new") == '?',
              "unborn repository distinguishes untracked files and folders");
        check(theme::gitFileColor('?') != theme::gitFileColor('A'), "untracked has separate colour");
        git(root.path(), {"add", "--", "new/literal[1].txt"});
        scan = ws.scan();
        check(!scan.untracked.contains("new/literal[1].txt") && scan.untracked.contains("new/literal1.txt"),
              "add turns only selected file green");
        git(root.path(), {"commit", "-m", "first commit"});
        auto initial = QString::fromLatin1(git(root.path(), {"rev-parse", "HEAD"}));
        put(root.filePath("new/literal[1].txt"), "title: Second\nowner: Team\nstatus: Draft\nnotes: Internal\ncategory: Project\n");
        git(root.path(), {"add", "--", "new/literal[1].txt"});
        for (QString dir : {"src/main", "src/test"}) {
            QDir().mkpath(root.filePath(dir));
            put(root.filePath(dir + "/example.txt"), "example\n");
        }
        git(root.path(), {"add", "--", "src"});
        git(root.path(), {"commit", "-m", "second commit", "-m", "More context\non two lines"});
        auto second = QString::fromLatin1(git(root.path(), {"rev-parse", "HEAD"}));
        git(root.path(), {"tag", "v1"});
        git(root.path(), {"add", "--", "new/literal1.txt"});
        check(!ws.scan().untracked.contains("new/literal1.txt"), "staged new file");
        git(root.path(), {"reset", "HEAD", "--", "new/literal1.txt"});
        check(ws.scan().untracked.contains("new/literal1.txt"), "unstaging restores untracked status");
        auto log = gitlog::read({root.path(), {}, "new/literal[1].txt", 1});
        check(log.error.isEmpty() && log.commits.size() == 1 && log.more && log.commits.first().oid == second,
              "bounded log and literal path");
        auto detail = gitlog::detail(root.path(), initial);
        check(detail.error.isEmpty() && detail.parent.isEmpty() && detail.files.size() == 1,
              "root commit files");
        detail = gitlog::detail(root.path(), second);
        check(detail.parent == initial && detail.files.first().status == 'M',
              "commit compared with first parent");
        auto added = commitmodel::previewTrees(root.path(), {}, initial, "new/literal[1].txt");
        check(added.text && added.before.isEmpty() && added.after == "title: First\nowner: Team\nstatus: Draft\nnotes: Internal\n", "root commit diff");
        auto removed = commitmodel::previewTrees(root.path(), second, initial, "src/test/example.txt");
        check(removed.text && removed.before == "example\n" && removed.after.isEmpty(), "removed file diff");
        auto nested = gitlog::detail(root.filePath("new"), second);
        check(nested.files.size() == 1 && nested.files.first().path == "literal[1].txt",
              "nested workspace uses relative paths");
        check(gitlog::detail(root.path(), "--all").files.isEmpty(), "invalid OID refused");
        GitLogPanel panel(root.path());
        panel.resize(1180, 650);
        panel.show();
        auto commits = panel.findChild<QTreeWidget *>("gitCommits");
        auto files = panel.findChild<ChangedFilesView *>("gitLogFiles");
        check(!panel.findChild<QPlainTextEdit *>("gitLogPatch"), "bottom diff preview removed");
        check(await([&] {
                  return commits->topLevelItemCount() == 2 && !files->loading() &&
                         files->findPath("new/literal[1].txt").isValid();
              }),
              "panel loads changed files asynchronously");
        auto footer = panel.findChild<QLabel *>("gitLogDetails");
        check(footer && footer->text() == second.left(12) + " · More context on two lines" &&
                  footer->toolTip() == second + "\n\nMore context\non two lines",
              "footer omits the subject and keeps a single line with the commit body");
        QString opened;
        auto header = commits->header();
        check(!header->stretchLastSection(), "Git Log has no forced last-column fill");
        for (int column = 0; column < 3; ++column)
            check(header->sectionResizeMode(column) == QHeaderView::Interactive,
                  "Git Log columns are individually draggable");
        int originalCommit = header->sectionSize(0), originalAuthor = header->sectionSize(1),
            originalDate = header->sectionSize(2);
        QTest::mousePress(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(header->sectionViewportPosition(2) + originalDate - 1, 10));
        header->resizeSection(2, originalDate + 40);
        QTest::qWait(20);
        QTest::mouseRelease(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                            QPoint(header->sectionViewportPosition(2) + originalDate + 39, 10));
        QTest::qWait(20);
        check(header->sectionSize(0) == originalCommit && header->sectionSize(1) == originalAuthor,
              "dragging Date cannot shrink Commit or move Author");
        int opens = 0;
        panel.openFile = [&](QString path) {
            opened = path;
            ++opens;
        };
        auto target = files->findPath("new/literal[1].txt");
        check(target.isValid(), "changed files tree populated");
        for (QString dir : {"", "new", "src", "src/main", "src/test"})
            check(files->isExpanded(files->findPath(dir)), "all changed folders expanded by default");
        files->collapse(files->findPath("src"));
        check(!files->isExpanded(files->findPath("src")), "manual collapse remains available");
        auto point = files->visualRect(target).center();
        QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        check(opens == 0, "single click does not open file");
        QTest::mouseDClick(files->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        check(opens == 1 && opened == root.filePath("new/literal[1].txt"),
              "double click opens current workspace file");
        panel.findChild<QLineEdit *>("gitLogFilter")->setText("first");
        check(commits->topLevelItem(0)->isHidden() && !commits->topLevelItem(1)->isHidden(),
              "commit text filter");
        panel.findChild<QLineEdit *>("gitLogFilter")->clear();
        check(await([&] {
                  return footer->text() == initial.left(12) && footer->toolTip() == initial;
              }),
              "selection after filtering loads details");
        ProjectWindow window(root.path());
        window.show();
        QTreeWidgetItem *folder=nullptr;
        check(await([&]{
            for(QTreeWidgetItemIterator it(window.tree);*it;++it)
                if((*it)->data(0,Qt::UserRole+1).toString()=="new")folder=*it;
            return folder!=nullptr;
        }),"project folder loaded");
        check(!folder->isExpanded(),"project does not expand subdirectories by default");
        folder->setExpanded(true);
        auto colour = [&] {
            for (QTreeWidgetItemIterator it(window.tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole).toString() == "new/literal1.txt")
                    return (*it)->foreground(0).color();
            return QColor{};
        };
        check(await([&] { return colour() == theme::gitFileColor('?'); }),
              "tree shows untracked file pale red");
        git(root.path(), {"add", "--", "new/literal1.txt"});
        check(await([&] { return colour() == theme::gitFileColor('A'); }), "tree turns green after add");
        git(root.path(), {"reset", "HEAD", "--", "new/literal1.txt"});
        check(await([&] { return colour() == theme::gitFileColor('?'); }),
              "tree returns pale red after unstage");
        const QString targetPath = "new/literal[1].txt";
        window.open(targetPath);
        auto source = dynamic_cast<Editor *>(window.tabs->currentWidget());
        check(source, "source editor opened");
        auto code = source->code;
        code->insertAt("unsaved\n", 0, 0);
        auto fresh = selectionhistory::read({root.path(), targetPath, second, code->text(), 0, 0}, 0);
        check(fresh.entries.isEmpty() && !fresh.error.isEmpty(), "pure local selection has no history");
        auto shifted = selectionhistory::read({root.path(), targetPath, second, code->text(), 1, 1}, 0);
        check(shifted.entries.size() == 2 && shifted.entries.first().oid == second &&
                  shifted.entries.last().oid == initial, "selection follows local line insertion");
        auto deletedLine = selectionhistory::read({root.path(), targetPath, second,
            "owner: Team\nstatus: Draft\nnotes: Internal\ncategory: Project\n", 0, 0}, 0);
        check(deletedLine.entries.size() == 1 && deletedLine.entries.first().oid == initial &&
              deletedLine.entries.first().patch.contains("+owner: Team"), "selection follows local deletion");
        auto openMenu = [&] {
            auto point = code->viewport()->rect().center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, point, code->viewport()->mapToGlobal(point));
            QApplication::sendEvent(code->viewport(), &event);
            auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            check(menu && menu->findChild<QMenu *>("editorGitMenu"), "editor Git submenu");
            return menu;
        };
        auto invoke = [&](QString label, bool enabled = true) {
            auto menu = openMenu();
            auto gitMenu = menu->findChild<QMenu *>("editorGitMenu");
            for (auto action : gitMenu->actions()) {
                if (action->text() != label)
                    continue;
                check(action->isEnabled() == enabled, "selection availability");
                menu->hide();
                if (enabled)
                    action->trigger();
                menu->deleteLater();
                return;
            }
            check(false, "editor Git command missing");
        };
        auto attribution = gitblame::read(root.path(), targetPath, code->text());
        check(attribution.lines.size() == 6 && attribution.lines[0].oid.isEmpty() &&
              attribution.lines[1].oid == second && attribution.lines[2].oid == initial &&
              attribution.lines[5].summary == "second commit" && attribution.lines[3].author == "Fixture" &&
              !attribution.lines[4].date.isEmpty(), "line attribution with local insertion and repeated commits");
        auto label = [code](int line) {
            QByteArray bytes(512, 0);
            code->SendScintilla(QsciScintilla::SCI_MARGINGETTEXT, (unsigned long)line, bytes.data());
            return QString::fromUtf8(bytes.constData());
        };
        invoke("Git Blame");
        check(await([&] { return code->marginWidth(4) && label(0).contains("未提交") &&
                                label(1).contains(second.left(8)) && label(2).contains("Fixture"); }),
              "annotations visible at matching rows");
        code->insertAt("more\n", 0, 0);
        check(await([&] { return label(1).contains("未提交") && label(2).contains(second.left(8)); }),
              "blame refreshed on edit");
        invoke("Git Blame");
        check(!code->marginWidth(4) && label(1).isEmpty(), "blame disabled");
        code->undo();
        invoke("Show History for Selection…", false);
        code->setSelection(4, 0, 5, 0);
        bool selectionOk = false;
        whenModal("selectionHistory", [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto list = dialog->findChild<QTreeWidget *>("selectionCommits");
            auto patch = dialog->findChild<QPlainTextEdit *>("selectionPatch");
            selectionOk = await([&] { return !patch->toPlainText().isEmpty(); }) &&
                          list->topLevelItemCount() == 1 && list->topLevelItem(0)->text(0).contains("first commit") &&
                          patch->toPlainText().contains("+notes: Internal") && !patch->toPlainText().contains("category:");
            if (argc > 1)
                dialog->grab().save(QString::fromLocal8Bit(argv[1]) + ".selection.png");
            dialog->reject();
        });
        invoke("Show History for Selection…");
        check(selectionOk, "selection history excludes next line and unrelated commit");
        invoke("Show Diff");
        auto local = dynamic_cast<Editor *>(window.tabs->currentWidget());
        check(local && local != source && await([&] { return local->hasChanges(); }) &&
              local->code->text() == code->text() && local->code->isReadOnly() &&
              local->findChild<QsciScintilla *>("originalDocument")->text().startsWith("title: Second"),
              "local diff includes unsaved changes");
        auto tabs = static_cast<EditorTabs *>(window.tabs);
        tabs->closePage(local);
        invoke("Show History");
        auto scoped = window.findChild<QWidget *>("gitLogPanel");
        check(scoped && await([&] {
            auto view = scoped->findChild<ChangedFilesView *>("gitLogFiles");
            return view->findPath(targetPath).isValid() && !view->findPath("src/main/example.txt").isValid();
        }), "file history scoped to editor");
        auto clearScope = scoped->findChild<QToolButton *>("gitLogClearScope");
        check(clearScope && clearScope->isVisible(), "file history offers return to project");
        auto projectHistory = [&] {
            auto view = scoped->findChild<ChangedFilesView *>("gitLogFiles");
            return clearScope->isHidden() && !view->loading() &&
                   view->findPath("src/main/example.txt").isValid();
        };
        clearScope->click();
        check(await(projectHistory), "clear scope restores project files while editor stays open");
        invoke("Show History");
        window.open("src/main/example.txt");
        check(tabs->currentWidget() != source && tabs->closePage(tabs->currentWidget()),
              "close unrelated editor");
        check(clearScope->isVisible(), "unrelated editor does not clear file history");
        code->undo();
        check(tabs->closePage(source), "close clean editor");
        check(await(projectHistory), "closing source restores project history before reopening Git Log");
        check(QFile::remove(root.filePath("new/literal[1].txt")), "remove workspace copy");
        for (auto action : shortcuts::commands(&window))
            if (action->property("commandId") == "gitHistory") {
                action->trigger();
                break;
            }
        auto embedded = window.findChild<QWidget *>("gitLogPanel");
        check(embedded, "project log is visible");
        auto changed = embedded->findChild<ChangedFilesView *>("gitLogFiles");
        auto fileItem = [&] { return changed->findPath("new/literal[1].txt"); };
        check(await([&] { return !changed->loading() && fileItem().isValid(); }),
              "embedded changed files ready");
        check(changed->isExpanded(fileItem().parent()), "embedded tree opens expanded");
        auto position = changed->visualRect(fileItem()).center();
        QTest::mouseClick(changed->viewport(), Qt::LeftButton, Qt::NoModifier, position);
        QTest::mouseDClick(changed->viewport(), Qt::LeftButton, Qt::NoModifier, position);
        check(await([&] {
                  auto page = dynamic_cast<Editor *>(window.tabs->currentWidget());
                  return window.tabs->count() == 1 && page && page->hasChanges() &&
                         window.tabs->tabToolTip(0).contains(second.left(10));
              }),
              "double click opens editor tab through project presenter");
        auto editor = static_cast<Editor *>(window.tabs->currentWidget());
        auto left = editor->findChild<QsciScintilla *>("originalDocument");
        check(left && left->isVisible() && left->isReadOnly() && editor->code->isReadOnly(),
              "both revisions are visible and read only");
        check(left->text() == "title: First\nowner: Team\nstatus: Draft\nnotes: Internal\n" && editor->code->text() == "title: Second\nowner: Team\nstatus: Draft\nnotes: Internal\ncategory: Project\n",
              "historical contents independent of working tree");
        check((left->markersAtLine(0) & (1 << 3)) && (editor->code->markersAtLine(0) & (1 << 3)),
              "changed lines highlighted on both sides");
        check(editor->code->markersAtLine(4) & (1 << 6), "added line highlighted");
        editor->navigate(1);
        int nextLine, nextColumn;
        editor->code->getCursorPosition(&nextLine, &nextColumn);
        check(nextLine == 4, "next difference jumps past unchanged context");
        editor->navigate(-1);
        editor->code->getCursorPosition(&nextLine, &nextColumn);
        check(nextLine == 0, "previous difference returns to first hunk");
        if (argc > 1)
            window.grab().save(QString::fromLocal8Bit(argv[1]));
        editor->code->setCursorPosition(0, 3);
        QTest::mouseDClick(changed->viewport(), Qt::LeftButton, Qt::NoModifier, position);
        int line, column;
        editor->code->getCursorPosition(&line, &column);
        check(window.tabs->count() == 1 && line == 0 && column == 3,
              "reopening keeps existing tab and cursor");
        window.stopProject();
        window.hide();
        auto ephemeral = new GitLogPanel(root.path());
        delete ephemeral;
        QTest::qWait(150);
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
