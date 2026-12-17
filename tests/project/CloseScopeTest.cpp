// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "../support/Modal.h"
#include "project/projecthost.h"
#include "common/appearance.h"
#include <QtTest>
#include <stdexcept>
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
struct State {
    bool allow = true, running = true, valid = true;
    int projectChecks = 0, exitChecks = 0, stops = 0;
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setPalette(theme::palette());
    app.setStyleSheet(theme::stylesheet());
    QTemporaryDir root, settings;
    QCoreApplication::setOrganizationName("SimpleIDE.CloseScopeTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    appearance::applyUiFont();
    QHash<QString, std::shared_ptr<State>> states;
    auto factory = [&](QString path, QWidget *parent) {
        auto state = std::make_shared<State>();
        states[path] = state;
        auto view = new QWidget(parent);
        view->setWindowTitle(path);
        return ProjectHost::Page{view,
                                 nullptr,
                                 [state] {
                                     ++state->projectChecks;
                                     return state->allow;
                                 },
                                 [state] {
                                     ++state->stops;
                                     state->running = false;
                                 },
                                 {},
                                 [state] {
                                     ++state->exitChecks;
                                     return state->allow;
                                 },
                                 [state] { return state->running; },
                                 [state] { return state->valid; }};
    };
    auto a = root.filePath("a"), b = root.filePath("b");
    QDir().mkpath(a);
    QDir().mkpath(b);
    a = QFileInfo(a).canonicalFilePath();
    b = QFileInfo(b).canonicalFilePath();
    int prompts = 0;
    auto answer = [&](QMessageBox::StandardButton choice) {
        whenModal("confirmApplicationExit", [&, choice] {
            auto box = dynamic_cast<dialogui::Prompt *>(QApplication::activeModalWidget());
            check(box && box->objectName() == "confirmApplicationExit", "application-specific dialog");
            check(box->findChild<QLabel *>("dialogEffect")->text().contains("所有项目") && box->findChild<QLabel *>("dialogQuestion")->text().contains("确认退出"),
                  "application-specific scope");
            check(box->button(QMessageBox::Ok)->text() == "确认" &&
                      box->button(QMessageBox::Cancel)->text() == "取消",
                  "explicit action labels");
            check(box->button(QMessageBox::Cancel)->isDefault(), "cancel remains default");
            check(box->findChild<QLabel *>("dialogQuestion")->textFormat() == Qt::PlainText &&
                      box->button(QMessageBox::Ok)->property("primary").toBool(),
                  "plain text, explicit primary and safe Escape");
            auto cancel = box->button(QMessageBox::Cancel);
            auto ok = box->button(QMessageBox::Ok);
            auto question = box->findChild<QLabel *>("dialogQuestion");
            check(question->x() == 20 && question->y() == 20 &&
                      box->width() - ok->x() - ok->width() == 20 &&
                      box->height() - ok->y() - ok->height() == 20 &&
                      ok->x() - cancel->x() - cancel->width() == 8 && cancel->y() == ok->y(),
                  "consistent insets, cancel before primary and 8 px gap");
            auto effect = box->findChild<QLabel *>("dialogEffect");
            check(ok->y() - effect->geometry().bottom() - 1 == dialogui::spacing,
                  "wrapped body has no excess whitespace above actions");
            if (argc > 1 && prompts == 0)
                box->grab().save(QString::fromLocal8Bit(argv[1]));
            ++prompts;
            box->button(choice)->click();
        });
    };
    try {
        ProjectHost host(factory);
        host.openProject(a);
        host.openProject(b);
        host.show();
        auto first = states[a], second = states[b];
        answer(QMessageBox::Cancel);
        check(!host.close() && prompts == 1, "application cancel");
        check(first->stops == 0 && second->stops == 0 && first->exitChecks == 0 && second->exitChecks == 0,
              "cancel stops nothing and preserves project context");
        first->allow = false;
        answer(QMessageBox::Ok);
        check(!host.close() && prompts == 2 && first->stops == 0 && second->stops == 0,
              "draft cancel after exit confirmation stops nothing");
        first->allow = true;
        second->allow = false;
        answer(QMessageBox::Ok);
        check(!host.close() && prompts == 3 && first->stops == 0 && second->stops == 0,
              "later project guard cannot partially stop earlier projects");
        second->allow = true;
        first->running = second->running = false;
        first->valid = false;
        check(!host.close() && !first->stops && !second->stops, "recheck earlier drafts before final exit");
        first->valid = first->running = second->running = true;
        answer(QMessageBox::Ok);
        check(host.close() && prompts == 4 && first->stops == 1 && second->stops == 1,
              "one application confirmation then stop all");
        check(first->projectChecks == 0 && second->projectChecks == 0,
              "application exit never repeats project task confirmations");
        ProjectHost singleScope(factory);
        singleScope.openProject(a);
        singleScope.openProject(b);
        singleScope.show();
        first = states[a];
        second = states[b];
        check(singleScope.closeProject(0) && singleScope.projectCount() == 1, "close one project");
        check(first->projectChecks == 1 && first->exitChecks == 0 && first->stops == 1 && second->stops == 0,
              "project close scope affects only requested project");
        second->allow = false;
        check(!singleScope.closeProject(0) && second->stops == 0, "last project cancel uses project guard");
        second->allow = true;
        check(singleScope.closeProject(0) && second->projectChecks == 2 && second->exitChecks == 0 &&
                  second->stops == 1,
              "closing last project retains project intent");
        check(prompts == 4, "no application prompts when closing project tabs");
        ProjectHost oneProjectExit(factory);
        oneProjectExit.openProject(a);
        oneProjectExit.show();
        answer(QMessageBox::Ok);
        check(oneProjectExit.close() && prompts == 5 && states[a]->projectChecks == 0 &&
                  states[a]->exitChecks == 1,
              "window close with a single project still means application exit");
        ProjectHost noTasks(factory);
        noTasks.openProject(a);
        states[a]->running = false;
        noTasks.show();
        check(noTasks.close() && states[a]->exitChecks == 1,
              "no-task exit still checks drafts without extra confirmation");
        return 0;
    } catch (const std::exception &e) {
        qCritical() << e.what();
        return 1;
    }
}
