// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "../support/Modal.h"
#include "common/appearance.h"
#include "git/gitactions.h"
#include <QtTest>
#include <stdexcept>
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
QByteArray git(QString root, QStringList args) {
    auto r = gitprocess::execute(root, args);
    check(!r.code, r.err.constData());
    return r.out;
}
void put(QString path, QByteArray text) {
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(), "write fixture");
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir root, config;
    QCoreApplication::setOrganizationName("SimpleIDE.GitAddPreviewTest");
    QStandardPaths::setTestModeEnabled(true);
    workbench::applyStyle(app);
    appearance::applyUiFont();
    qputenv("GIT_CONFIG_GLOBAL", QFile::encodeName(config.filePath("gitconfig")));
    qputenv("GIT_CONFIG_NOSYSTEM", "1");
    auto names = [](QWidget *dialog) {
        auto view = dialog->findChild<QTreeView *>("gitAddFiles");
        check(view && view->model(), "file list model");
        QStringList result;
        for (int row = 0; row < view->model()->rowCount(); ++row)
            result << view->model()->index(row, 0).data().toString();
        return result;
    };
    auto indexState = [&] { return git(root.path(), {"ls-files", "--stage", "-z"}); };
    auto review = [&](QStringList expected, bool accept, std::function<void()> change = {}) {
        whenModal("gitAddPreview", [&, expected, accept, change] {
            auto dialog = QApplication::activeModalWidget();
            auto cancel = dialog->findChild<QPushButton *>("dialogCancel");
            auto submit = dialog->findChild<QPushButton *>("gitAddConfirm");
            check(cancel && submit && cancel->isDefault() && submit->x() - cancel->geometry().right() == 9 &&
                      dialog->width() - submit->geometry().right() == 21 &&
                      dialog->height() - submit->geometry().bottom() == 21,
                  "preview shares confirmation geometry and order");
            auto actual = names(dialog);
            actual.sort();
            auto sorted = expected;
            sorted.sort();
            check(actual == sorted, "preview includes exactly scoped untracked files");
            if (argc > 1)
                dialog->grab().save(QString::fromLocal8Bit(argv[1]));
            if (change)
                change();
            if (accept)
                dialog->findChild<QPushButton *>("gitAddConfirm")->click();
            else
                qobject_cast<QDialog *>(dialog)->reject();
        });
    };
    try {
        git(root.path(), {"init", "-b", "main"});
        git(root.path(), {"config", "user.name", "Fixture"});
        git(root.path(), {"config", "user.email", "fixture@example.invalid"});
        QDir().mkpath(root.filePath("folder/ignored"));
        put(root.filePath(".gitignore"), "ignored/\n");
        put(root.filePath("folder/a.txt"), "first\n");
        put(root.filePath("folder/literal [1]\nfile.txt"), "special\n");
        put(root.filePath("folder/ignored/skip.txt"), "ignored\n");
        put(root.filePath("outside.txt"), "outside\n");
        put(root.filePath("folder/.gitkeep"), "");
        QDir().mkpath(root.filePath("folder/deep/empty"));
        put(root.filePath("folder/deep/empty/.gitkeep"), "");
        QStringList initial{"folder/a.txt", "folder/literal [1]\nfile.txt"};
        auto before = indexState();
        review(initial, false);
        check(!gitui::stagePath(nullptr, root.path(), "folder") && indexState() == before,
              "cancel leaves index unchanged");
        review(initial, true, [&] { put(root.filePath("folder/deep/.gitkeep"), ""); });
        check(gitui::stagePath(nullptr, root.path(), "folder"), "confirm stages directory files");
        auto tracked = git(root.path(), {"ls-files", "-z"}).split('\0');
        tracked.removeAll({});
        check(tracked.size() == 2 && tracked.contains("folder/literal [1]\nfile.txt") &&
                  !tracked.contains("outside.txt"),
              "literal paths and ignored files remain scoped");
        git(root.path(), {"commit", "-m", "base"});
        put(root.filePath("folder/a.txt"), "changed\n");
        QFile::remove(root.filePath("folder/literal [1]\nfile.txt"));
        put(root.filePath("folder/already-staged.txt"), "staged\n");
        git(root.path(), {"add", "--", "folder/already-staged.txt"});
        put(root.filePath("folder/already-staged.txt"), "modified after add\n");
        put(root.filePath("folder/new.txt"), "new file\n");
        const QStringList additions{"folder/new.txt"};
        before = indexState();
        bool changedWarning = false;
        QTimer warnings;
        QObject::connect(&warnings, &QTimer::timeout, &app, [&] {
            if (auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget())) {
                check(box->findChild<QLabel *>("dialogQuestion")->text().contains("列表已变化"), "changed list warning");
                changedWarning = true;
                box->accept();
            }
        });
        warnings.start(10);
        review(additions, true, [&] { put(root.filePath("folder/appeared-later.txt"), "later\n"); });
        check(!gitui::stagePath(nullptr, root.path(), "folder") && changedWarning && indexState() == before,
              "changed preview never adds unseen files");
        warnings.stop();
        QFile::remove(root.filePath("folder/appeared-later.txt"));
        review(additions, true, [&] { put(root.filePath("folder/a.txt"), "modified during review\n"); });
        check(gitui::stagePath(nullptr, root.path(), "folder"),
              "only new file added, tracked edits do not invalidate review");
        check(git(root.path(), {"show", ":folder/new.txt"}) == "new file\n", "new file staged");
        check(git(root.path(), {"show", ":folder/a.txt"}) == "first\n", "tracked modification not staged");
        check(git(root.path(), {"show", ":folder/already-staged.txt"}) == "staged\n",
              "new edits after earlier add not staged");
        check(git(root.path(), {"ls-files", "-z"}).contains("folder/literal [1]\nfile.txt"),
              "tracked deletion not staged");
        before = indexState();
        whenModal("dialogPrompt", [] {
            auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            check(box && box->findChild<QLabel *>("dialogQuestion")->text().contains("没有尚未跟踪的新文件"), "explain empty new-file list");
            box->accept();
        });
        check(!gitui::stagePath(nullptr, root.path(), "folder") && indexState() == before,
              "tracked-only changes do not open add preview or change index");
        put(root.filePath("folder/nested-new.txt"), "nested project\n");
        put(root.filePath("folder/.gitkeep.txt"), "ordinary file");
        review({"nested-new.txt", ".gitkeep.txt"}, true);
        check(gitui::stagePath(nullptr, root.filePath("folder"), ""),
              "nested project adds only new relative paths");
        check(git(root.path(), {"show", ":folder/nested-new.txt"}) == "nested project\n",
              "nested project staged correct file");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
