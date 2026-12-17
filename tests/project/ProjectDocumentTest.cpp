// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "../support/Modal.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <stdexcept>
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void put(QString path, QByteArray bytes) {
    QSaveFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
          "write fixture");
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("SimpleIDE.HealthTests");
    QTemporaryDir settings, root;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    try {
        put(root.filePath("code.py"), "value = 1\n");
        QDir().mkpath(root.filePath("one/two/three"));
        put(root.filePath("one/two/three/deep.py"), "pass\n");
        ProjectWindow window(root.path());
        window.show();
        QTimer::singleShot(0, &window, [&] {
            if (auto progress = window.findChild<QProgressDialog *>("backgroundWork"))
                progress->canceled();
        });
        auto ignored = background::read(&window, "cancel", [] {
            QThread::msleep(50);
            return 1;
        });
        check(!ignored, "discard read after cancel");
        auto accepted = background::read(&window, "read", [] { return 7; });
        check(accepted && *accepted == 7, "normal completion delivers read");
        const auto draftPath = draftFile(QDir(root.path()).canonicalPath(), "code.py");
        check(storeDraft(draftPath, {"value = 1\n", "unsaved"}), "create recovery copy");
        whenModal("dialogPrompt", [] {
            auto prompt = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            check(prompt && prompt->button(QMessageBox::Cancel)->isDefault(),
                  "draft recovery defaults to cancel");
            auto discard = prompt->button(QMessageBox::Discard);
            auto cancel = prompt->button(QMessageBox::Cancel);
            auto restore = prompt->button(QMessageBox::Yes);
            check(discard->x() < cancel->x() && cancel->x() < restore->x(),
                  "secondary, cancel, primary order");
            QTest::keyClick(prompt, Qt::Key_Escape);
        });
        window.open("code.py");
        check(window.tabs->count() == 0 && restoreDraft(draftPath) &&
                  restoreDraft(draftPath)->text == "unsaved",
              "escape keeps the recovery copy and cancels open");
        whenModal("dialogPrompt", [] {
            auto prompt = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            prompt->button(QMessageBox::Discard)->click();
        });
        window.open("code.py");
        check(!restoreDraft(draftPath), "only explicit discard removes recovery copy");
        auto editor = static_cast<Editor *>(window.tabs->currentWidget());
        check(editor && !editor->code->isReadOnly(), "valid document editable");
        QTest::qWait(500);
        window.tree->findChild<QToolButton *>("expandAll")->click();
        QTest::qWait(200);
        bool deep = false;
        for (QTreeWidgetItemIterator it(window.tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == "one/two/three/deep.py")
                deep = true;
        check(deep, "expand all traverses lazily loaded tracked directories");
        put(root.filePath("code.py"), QByteArray::fromHex("76616c7565203d20ff0a"));
        QTest::qWait(2800);
        check(editor->code->isReadOnly(), "external invalid UTF8 reload stays readonly");
        put(root.filePath("code.py"), "value = 2\n");
        QTest::qWait(2800);
        check(!editor->code->isReadOnly() && editor->code->text().contains("2"),
              "valid UTF8 reload restores editing");
        editor->code->append("# draft\n");
        put(root.filePath("code.py"), "value = 3\n");
        QTest::qWait(2800);
        check(editor->code->isModified() && editor->code->text().contains("draft") &&
                  !editor->code->text().contains("3"),
              "external reload preserves dirty draft");
        window.open("one/two/three/deep.py");
        auto second = static_cast<Editor *>(window.tabs->currentWidget());
        second->code->append("# more");
        QTest::qWait(1200);
        auto backup = [&](QString path) {
            return restoreDraft(draftFile(QDir(root.path()).canonicalPath(), path));
        };
        QTimer responder;
        int prompts = 0;
        QObject::connect(&responder, &QTimer::timeout, [&] {
            if (auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget()))
                box->button(++prompts == 2 ? QMessageBox::Cancel : QMessageBox::Discard)->click();
        });
        responder.start(20);
        check(!window.prepareApplicationExit() && prompts == 2, "cancel second discard");
        check(backup("code.py") && backup("one/two/three/deep.py"), "cancel preserves both backups");
        check(window.prepareApplicationExit(), "accept both discards");
        check(backup("code.py") && backup("one/two/three/deep.py"), "defer until all projects approve");
        second->code->append("# changed again");
        check(!window.closeStillValid(), "edits invalidate prior decision");
        check(window.prepareApplicationExit(), "reconfirm changed draft");
        responder.stop();
        window.stopProject();
        check(!backup("code.py") && !backup("one/two/three/deep.py"), "discard after final approval");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
