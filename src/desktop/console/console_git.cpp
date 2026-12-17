// SPDX-License-Identifier: GPL-3.0-only
#include "console.h"
#include "git/gitlogpanel.h"
#include "git/localchangespanel.h"
namespace {
QString projectPath(const QString &root) {
    auto path = QFileInfo(root).canonicalFilePath();
    return path.isEmpty() ? QDir(root).absolutePath() : path;
}
} // namespace
bool Console::gitViewActive() const {
    auto page = tabs->currentWidget();
    return page && !page->property("gitPage").toString().isEmpty();
}
void Console::ensureGit(const QString &directory) {
    auto root = projectPath(directory);
    if (gitRoot == root)
        return;
    QScopedValueRollback<bool> guard(restoringGit, true);
    for (int i = tabs->count() - 1; i >= 0; --i) {
        auto page = tabs->widget(i);
        if (!page->property("gitPage").toString().isEmpty()) {
            tabs->removeTab(i);
            page->deleteLater();
        }
    }
    gitRoot = root;
    gitSelectionKey = "git/view/v1/" +
                      QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex()) +
                      "/tab";
    auto local = new LocalChangesPanel(root, tabs);
    local->setProperty("gitPage", "changes");
    local->openFile = [this](QString path) {
        if (openLocation)
            openLocation(path, 0);
    };
    local->commitRequested = [this] {
        if (commitRequested)
            commitRequested();
        refreshGitLog();
    };
    auto log = new GitLogPanel(root, {}, tabs);
    log->beforeChange = [this](QString action) { return !beforeGitChange || beforeGitChange(action); };
    log->repositoryChanged = [this] { refreshLocalChanges(); if (repositoryChanged) repositoryChanged(); };
    log->setObjectName("gitLogPanel");
    log->setProperty("gitPage", "log");
    log->openRevisionDiff = openRevisionDiff;
    log->openFile = [this](QString path) {
        if (openLocation)
            openLocation(path, 0);
    };
    tabs->insertTab(0, local, "Local Changes");
    tabs->insertTab(1, log, "Log");
    for (auto page : {static_cast<QWidget *>(local), static_cast<QWidget *>(log)}) {
        auto index = tabs->indexOf(page);
        for (auto side : {QTabBar::LeftSide, QTabBar::RightSide}) {
            auto button = tabs->tabBar()->tabButton(index, side);
            tabs->tabBar()->setTabButton(index, side, nullptr);
            if (button)
                button->deleteLater();
        }
    }
}
void Console::showGit(const QString &root) {
    ensureGit(root);
    auto selected = QSettings().value(gitSelectionKey, "changes").toString();
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->widget(i)->property("gitPage").toString() == selected) {
            const bool alreadySelected = tabs->currentIndex() == i;
            tabs->setCurrentIndex(i);
            show();
            if (alreadySelected) {
                if (auto log = dynamic_cast<GitLogPanel *>(tabs->widget(i))) log->refresh();
                if (auto local = dynamic_cast<LocalChangesPanel *>(tabs->widget(i))) local->refresh();
            }
            return;
        }
    showLocalChanges(root);
}
void Console::showLocalChanges(const QString &root) {
    ensureGit(root);
    for (int i = 0; i < tabs->count(); ++i)
        if (auto panel = dynamic_cast<LocalChangesPanel *>(tabs->widget(i))) {
            tabs->setCurrentWidget(panel);
            QSettings().setValue(gitSelectionKey, "changes");
            show();
            panel->refresh();
            return;
        }
}
void Console::showGitLog(const QString &root, const QString &path) {
    ensureGit(root);
    for (int i = 0; i < tabs->count(); ++i)
        if (auto panel = dynamic_cast<GitLogPanel *>(tabs->widget(i))) {
            panel->setPath(path);
            tabs->setCurrentWidget(panel);
            show();
            return;
        }
}
void Console::clearFileHistory(const QString &path) {
    if (path.isEmpty())
        return;
    for (int i = 0; i < tabs->count(); ++i) {
        auto log = dynamic_cast<GitLogPanel *>(tabs->widget(i));
        if (log && log->scopePath() == path)
            log->setPath({});
    }
}
void Console::refreshGitLog() {
    for (int i = 0; i < tabs->count(); ++i)
        if (auto panel = dynamic_cast<GitLogPanel *>(tabs->widget(i)))
            panel->refresh();
    refreshLocalChanges();
}
void Console::refreshLocalChanges() {
    for (int i = 0; i < tabs->count(); ++i)
        if (auto panel = dynamic_cast<LocalChangesPanel *>(tabs->widget(i)); panel && panel->isVisible())
            panel->refresh();
}
