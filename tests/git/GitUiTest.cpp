#include "common/dialogui.h"
#include "git/gitui.h"
#include "git/gitlogactions.h"
#include "../support/Modal.h"
#include "git/changedfilesview.h"
#include "common/shortcuts.h"
#include <stdexcept>
#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#endif
namespace {
QByteArray git(QString dir, QStringList args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start("git", args);
    if (!p.waitForFinished(5000) || p.exitCode())
        throw std::runtime_error("git fixture failed");
    return p.readAllStandardOutput().trimmed();
}
void write(QString path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write("new\n") != 4)
        throw std::runtime_error("fixture write");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    workbench::applyStyle(app);
    QTemporaryDir config;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    QCoreApplication::setOrganizationName("SimpleIDE.Tests");
    QWidget owner;
    auto find = new QAction("查找", &owner);
    find->setShortcut(QKeySequence::Find);
    shortcuts::bind(find, "find", "编辑");
    QSettings().setValue("shortcuts/projectSearch", "Ctrl+Shift+F"); // legacy single-string settings
    auto search = new QAction("项目搜索", &owner);
    search->setShortcut(QKeySequence("Ctrl+Shift+F"));
    shortcuts::bind(search, "projectSearch", "编辑");
    auto save = new QAction("保存", &owner);
    save->setShortcut(QKeySequence::Save);
    shortcuts::bind(save, "save", "文件");
    QTemporaryDir temp;
    QString root = temp.path(), peer = root + "/peer";
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(root + "/test.gitconfig"));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    git(root, {"init", "-b", "main"});
    git(root, {"config", "user.name", "Fixture"});
    git(root, {"config", "user.email", "fixture@example.invalid"});
    git(root, {"commit", "--allow-empty", "-m", "base"});
    git(root, {"clone", ".", peer});
    write(root + "/include.txt");
    write(root + "/skip.txt");
    whenModal("uiFont", [&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (argc > 1)
            dlg->grab().save(QString::fromLocal8Bit(argv[1]));
#ifdef Q_OS_MACOS
        auto nav = dlg->findChild<QListWidget *>();
        const auto original = GetSymbolicHotKeyMode();
        nav->setCurrentRow(2);
        auto lookup = dlg->findChild<QKeySequenceEdit *>("shortcutKeyFilter");
        dlg->activateWindow();
        lookup->setFocus();
        QApplication::processEvents();
        if (!lookup->hasFocus() || GetSymbolicHotKeyMode() != kHIHotKeyModeAllDisabledExceptUniversalAccess)
            throw std::runtime_error("hotkey mode not scoped to search");
        auto text = dlg->findChild<QLineEdit *>("shortcutTextFilter");
        text->setFocus();
        if (GetSymbolicHotKeyMode() != original)
            throw std::runtime_error("hotkey mode not restored");
        nav->setCurrentRow(0);
#endif
        auto ui = dlg->findChild<QComboBox *>("uiFont");
        auto code = dlg->findChild<QComboBox *>("codeFont");
        if (ui->count() < 2 || code->count() < 2)
            throw std::runtime_error("font choices missing");
        ui->setCurrentIndex(1);
        code->setCurrentIndex(1);
        dlg->findChild<QDoubleSpinBox *>("lineSpacing")->setValue(1.6);
        dlg->findChild<QKeySequenceEdit *>("projectSearch")->setKeySequence(QKeySequence("Ctrl+Alt+F"));
        auto fields = dlg->findChildren<QLineEdit *>();
        for (auto field : fields)
            if (field->text() == "Fixture") {
                field->setText("IDE Author");
                field->setModified(true);
            }
        dlg->findChild<QPushButton *>("dialogPrimary")->click();
    });
    workbench::settings(&owner, gitui::settingsPage(root), [](int) {});
    if (git(root, {"config", "--local", "user.name"}) != "IDE Author")
        return 3;
    if (QSettings().value("appearance/uiFamily").toString().isEmpty() ||
        QSettings().value("appearance/codeFamily").toString().isEmpty())
        return 4;
    if (QSettings().value("editor/lineSpacing").toDouble() != 1.6 ||
        search->shortcut() != QKeySequence("Ctrl+Alt+F"))
        return 5;
    whenModal("uiFont", [&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        for (auto key : {"uiFont", "codeFont"})
            if (dlg->findChild<QComboBox *>(key)->currentIndex() != 1)
                throw std::runtime_error("font not restored");
        if (dlg->findChild<QDoubleSpinBox *>("lineSpacing")->value() != 1.6 ||
            dlg->findChild<QKeySequenceEdit *>("projectSearch")->keySequence() != QKeySequence("Ctrl+Alt+F"))
            throw std::runtime_error("editor settings not restored");
        dlg->findChild<QDoubleSpinBox *>("lineSpacing")->setValue(1.1);
        dlg->findChild<QKeySequenceEdit *>("projectSearch")->setKeySequence(QKeySequence("Ctrl+Alt+G"));
        dlg->reject();
    });
    workbench::settings(&owner, gitui::settingsPage(root), [](int) {});
    if (QSettings().value("editor/lineSpacing").toDouble() != 1.6 ||
        search->shortcut() != QKeySequence("Ctrl+Alt+F"))
        return 6;
    {
        shortcuts::SettingsEditor editor(&owner);
        auto searchEdit = editor.findChild<QKeySequenceEdit *>("projectSearch");
        auto findEdit = editor.findChild<QKeySequenceEdit *>("find");
        searchEdit->setKeySequence(save->shortcut());
        if (editor.validationError().isEmpty())
            return 7;
        searchEdit->setKeySequence(QKeySequence("Ctrl+K"));
        findEdit->setKeySequence(QKeySequence("Ctrl+K, Ctrl+L"));
        if (editor.validationError().isEmpty())
            return 8;
        searchEdit->setKeySequence(QKeySequence::Copy);
        if (editor.validationError().isEmpty())
            return 9;
        searchEdit->clear();
        editor.findChild<QKeySequenceEdit *>("projectSearch.alternate")->clear();
        findEdit->setKeySequence(QKeySequence::Find);
        if (!editor.validationError().isEmpty())
            return 10;
        editor.save();
        if (!search->shortcuts().isEmpty())
            return 11;
        auto reloaded = new QAction("项目搜索", &owner);
        reloaded->setShortcut(QKeySequence("Ctrl+Shift+F"));
        shortcuts::bind(reloaded, "projectSearch", "编辑");
        if (!reloaded->shortcuts().isEmpty())
            return 12;
        delete reloaded;
        editor.findChild<QPushButton *>()->click();
        if (!editor.validationError().isEmpty())
            return 13;
        editor.save();
        if (search->shortcut() != QKeySequence("Ctrl+Shift+F"))
            return 14;
    }
    auto answerConflict = [&](bool replace, QString expected) {
        QTimer::singleShot(0, &app, [replace, expected] {
            auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            if (!box || box->objectName() != "shortcutConflict" || !box->findChild<QLabel *>("dialogEffect")->text().contains(expected))
                throw std::runtime_error("missing conflict prompt or command name");
            if (!qEnvironmentVariable("SHORTCUT_CONFLICT_SCREENSHOT").isEmpty())
                box->grab().save(qEnvironmentVariable("SHORTCUT_CONFLICT_SCREENSHOT"));
            for (auto button : box->findChildren<QPushButton *>())
                if (button->text() == (replace ? "确认" : "取消")) {
                    button->click();
                    return;
                }
            throw std::runtime_error("conflict decision buttons missing");
        });
    };
    auto finish = [](QKeySequenceEdit *input) {
        if (!QMetaObject::invokeMethod(input, "editingFinished", Qt::DirectConnection))
            throw std::runtime_error("editing signal missing");
    };
    QWidget conflictOwner;
    auto add = [&](QString id, QString name, QList<QKeySequence> keys) {
        auto action = new QAction(name, &conflictOwner);
        action->setShortcuts(keys);
        shortcuts::bind(action, "conflicts." + id, "编辑");
        return action;
    };
    auto old = add("save", "保存", {QKeySequence("Ctrl+S"), QKeySequence("Ctrl+Alt+S")});
    auto hidden = add("hidden", "隐藏的光标操作", {QKeySequence("Ctrl+Alt+K"), QKeySequence("Ctrl+S")});
    hidden->setProperty("commandAdvanced", true);
    auto target = add("target", "项目搜索", {QKeySequence("Ctrl+Shift+F")});
    auto chord = add("chord", "组合操作", {QKeySequence("Ctrl+K, Ctrl+L"), QKeySequence("Ctrl+Alt+P")});
    auto clipboard = add("copy", "复制", {QKeySequence::Copy});
    clipboard->setProperty("editorCommand", 1);
    auto external = new QAction("外部操作", &conflictOwner);
    external->setShortcuts({QKeySequence("Ctrl+Alt+Z"), QKeySequence("Ctrl+Alt+Y")});
    {
        shortcuts::SettingsEditor editor(&conflictOwner);
        auto incoming = editor.findChild<QKeySequenceEdit *>("conflicts.target");
        auto oldPrimary = editor.findChild<QKeySequenceEdit *>("conflicts.save");
        auto hiddenAlternate = editor.findChild<QKeySequenceEdit *>("conflicts.hidden.alternate");
        auto lookup = editor.findChild<QKeySequenceEdit *>("shortcutKeyFilter");
        auto tree = editor.findChild<QTreeWidget *>("shortcutCommands");
        auto visible = [&] {
            int count = 0;
            for (int i = 0; i < tree->topLevelItemCount(); ++i)
                count += !tree->topLevelItem(i)->isHidden();
            return count;
        };
        lookup->setKeySequence(QKeySequence("Ctrl+S"));
        if (visible() != 2 || oldPrimary->keySequence() != hiddenAlternate->keySequence()) return 71;
        lookup->setKeySequence(QKeySequence("Ctrl+Alt+S"));
        if (visible() != 1) return 72;
        lookup->clear();
        if (visible() != 4) return 73;
        incoming->setKeySequence(QKeySequence("Ctrl+S"));
        answerConflict(false, "保存");
        finish(incoming);
        if (incoming->keySequence() != QKeySequence("Ctrl+Shift+F") ||
            oldPrimary->keySequence() != QKeySequence("Ctrl+S"))
            return 15;
        incoming->setKeySequence(QKeySequence("Ctrl+S"));
        answerConflict(true, "隐藏的光标操作");
        finish(incoming);
        if (!oldPrimary->keySequence().isEmpty() || !hiddenAlternate->keySequence().isEmpty() ||
            editor.findChild<QKeySequenceEdit *>("conflicts.save.alternate")->keySequence() !=
                QKeySequence("Ctrl+Alt+S"))
            return 16;
        if (old->shortcuts().size() != 2 || target->shortcut() != QKeySequence("Ctrl+Shift+F") ||
            QSettings().contains("shortcuts/conflicts.target"))
            return 17;
        if (!editor.validationError().isEmpty() || !editor.save())
            return 18;
        if (old->shortcuts() != QList<QKeySequence>{QKeySequence("Ctrl+Alt+S")} ||
            target->shortcut() != QKeySequence("Ctrl+S"))
            return 19;
        auto alternate = editor.findChild<QKeySequenceEdit *>("conflicts.target.alternate");
        alternate->setKeySequence(QKeySequence("Ctrl+S"));
        answerConflict(true, "项目搜索");
        finish(alternate);
        if (!incoming->keySequence().isEmpty() || alternate->keySequence() != QKeySequence("Ctrl+S"))
            return 20;
        incoming->setKeySequence(QKeySequence("Ctrl+K"));
        answerConflict(true, "组合操作");
        finish(incoming);
        if (!editor.findChild<QKeySequenceEdit *>("conflicts.chord")->keySequence().isEmpty() ||
            editor.findChild<QKeySequenceEdit *>("conflicts.chord.alternate")->keySequence() !=
                QKeySequence("Ctrl+Alt+P"))
            return 21;
        incoming->setKeySequence(QKeySequence::Copy);
        answerConflict(true, "复制");
        finish(incoming);
        if (!editor.findChild<QKeySequenceEdit *>("conflicts.copy")->keySequence().isEmpty() ||
            !editor.validationError().isEmpty())
            return 22;
        // Saving also resolves conflicts if recording has not yet emitted editingFinished.
        incoming->setKeySequence(QKeySequence("Ctrl+Alt+Z"));
        answerConflict(true, "外部操作");
        if (!editor.save() || external->shortcuts() != QList<QKeySequence>{QKeySequence("Ctrl+Alt+Y")} ||
            !clipboard->shortcuts().isEmpty())
            return 23;
    }
    auto targetBefore = target->shortcuts(), oldBefore = old->shortcuts();
    {
        shortcuts::SettingsEditor discarded(&conflictOwner);
        auto incoming = discarded.findChild<QKeySequenceEdit *>("conflicts.target");
        incoming->setKeySequence(QKeySequence("Ctrl+Alt+S"));
        answerConflict(true, "保存");
        finish(incoming);
        // Closing/cancelling settings discards even confirmed draft replacements.
    }
    if (target->shortcuts() != targetBefore || old->shortcuts() != oldBefore)
        return 24;
    QTemporaryDir publish;
    git(publish.path(), {"init", "--bare"});
    git(root, {"remote", "add", "publish", publish.path()});
    int phase = 0;
    QTimer commitFlow;
    QObject::connect(&commitFlow, &QTimer::timeout, &app, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        if (dialog->objectName() == "gitPush") {
            for (auto button : dialog->findChildren<QPushButton *>())
                if (button->text() == "push" && button->isEnabled()) {
                    button->click();
                    phase = 3;
                    return;
                }
        }
        if (dialog->objectName() != "commitDialog")
            return;
        auto files = dialog->findChild<ChangedFilesView *>("commitFiles");
        if (phase == 0 && !files->loading()) {
            auto include = files->findPath("include.txt");
            if (!include.isValid())
                return;
            files->checkPath("", false);
            files->checkPath("include.txt", true);
            files->setCurrentIndex(include);
            phase = 1;
            QTimer::singleShot(0, &app, [] {
                auto builder = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!builder || builder->objectName() != "commitMessageBuilder")
                    throw std::runtime_error("message builder missing");
                auto type = builder->findChild<QComboBox *>("commitType");
                type->setCurrentIndex(type->findData("fix"));
                builder->findChild<QComboBox *>("commitScope")->setCurrentText("ui");
                builder->findChild<QLineEdit *>("commitSummary")->setText("from IDE");
                builder->findChild<QPlainTextEdit *>("commitBody")->setPlainText("Details");
                builder->findChild<QLineEdit *>("commitIssues")->setText("123");
                if (builder->findChild<QPlainTextEdit *>("commitMessagePreview")->toPlainText() !=
                    "fix(ui): from IDE\n\nDetails\n\nCloses #123")
                    throw std::runtime_error("generated preview mismatch");
                builder->findChild<QPushButton *>("dialogPrimary")->click();
            });
            dialog->findChild<QToolButton *>("commitCompose")->click();
        } else if (phase == 1) {
            auto submit = dialog->findChild<QToolButton *>("commitSubmit");
            if (!submit->isEnabled())
                return;
            phase = 2;
            submit->menu()->actions().first()->trigger();
        }
    });
    commitFlow.start(10);
    gitui::commit(&owner, root);
    commitFlow.stop();
    if (phase != 3 || git(root, {"log", "-1", "--format=%s"}) != "fix(ui): from IDE" ||
        git(root, {"ls-tree", "--name-only", "HEAD"}) != "include.txt")
        return 1;
    if (git(publish.path(), {"rev-parse", "refs/heads/main"}) != git(root, {"rev-parse", "HEAD"}))
        return 25;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &app, [] {
        if (auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget()))
            box->accept();
    });
    timer.start(20);
    if (!gitui::pull(nullptr, peer) || git(peer, {"rev-parse", "HEAD"}) != git(root, {"rev-parse", "HEAD"}))
        return 2;
    timer.stop();
    for (const QString op : {"merge", "cherry-pick", "revert"}) {
        QTemporaryDir fixture;
        auto repo = fixture.path();
        git(repo, {"init", "-b", "main"});
        git(repo, {"config", "user.name", "Fixture"});
        git(repo, {"config", "user.email", "fixture@example.invalid"});
        auto change = [&](QString value) {
            QFile f(fixture.filePath("file[1]"));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("fixture");
            f.write(value.toUtf8());
            f.close();
        };
        auto record = [&](QString value) {
            change(value);
            git(repo, {"add", "."});
            git(repo, {"commit", "-m", value});
        };
        record("base");
        git(repo, {"switch", "-c", "side"});
        record("side");
        if (op != "revert")
            git(repo, {"switch", "main"});
        record("local");
        if (!gitprocess::execute(repo, {op, op == "revert" ? "HEAD~1" : "side"}).code)
            return 30;
        change("resolved");
        int steps = 0;
        QTimer resolve;
        QObject::connect(&resolve, &QTimer::timeout, [&] {
            auto dlg = QApplication::activeModalWidget();
            if (!dlg || dlg->objectName() != "gitConflictDialog")
                return;
            auto list = dlg->findChild<QListWidget *>();
            auto submit = dlg->findChild<QPushButton *>("gitConflictSubmit");
            if (list->count() != 1 || list->item(0)->text() != "file[1]")
                throw std::runtime_error("conflict paths");
            if (steps++ == 0) {
                if (submit->isEnabled())
                    throw std::runtime_error("must explicitly select paths");
                list->item(0)->setCheckState(Qt::Checked);
            } else if (!dlg->windowTitle().contains(op + " --continue") || submit->text() != "确认")
                throw std::runtime_error("continue command");
            submit->click();
        });
        resolve.start(20);
        if (op == "revert") {
            auto menu = std::unique_ptr<QMenu>(gitlogui::contextMenu(&owner, repo, {}, {}, true));
            for (auto action : menu->actions())
                if (action->text().startsWith("revert --continue"))
                    action->trigger();
        } else {
            gitui::commit(&owner, repo);
        }
        resolve.stop();
        if (steps != 2 || git(repo, {"show", "HEAD:file[1]"}) != "resolved" ||
            !git(repo, {"status", "--porcelain"}).isEmpty())
            return 31;
    }
    return 0;
}
