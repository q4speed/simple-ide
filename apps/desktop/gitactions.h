// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitui.h"

namespace gitui {
struct Branch {
    QString name, ref, upstream;
    bool remote = false, current = false, unborn = false;
    QString remoteName;
};
struct Branches {
    QList<Branch> items;
    QString error;
};
Branches readBranches(const QString &root);
bool stagePath(QWidget *, const QString &root, const QString &path);
bool fetch(QWidget *, const QString &root);
bool push(QWidget *, const QString &root);
bool createBranch(QWidget *, const QString &root, const std::function<bool()> &beforeChange,
                  const QString &startRef = {});
bool deleteBranch(QWidget *, const QString &root, const Branch &);
bool checkout(QWidget *, const QString &root, const Branch &, const std::function<bool()> &beforeChange);
void history(QWidget *, const QString &root, const QString &path, std::function<void(QString)> openFile = {});
} // namespace gitui

class GitBranchMenu final : public QMenu {
    struct Row {
        gitui::Branch branch;
        QAction *action;
    };
    QList<Row> rows;
    QList<QAction *> dynamicActions, commands;
    QHash<QString, QAction *> groups;
    QHash<QString, QToolButton *> groupButtons;
    QSet<QString> collapsed;
    QLineEdit *filter;
    QAction *noMatches = nullptr;
    QString root;
    quint64 generation = 0;
    std::function<bool()> beforeChange;
    std::function<void()> changed;
    void refresh();
    void applyFilter();
    void addGroup(const QString &id, const QString &label, int indent = 0);
    QMenu *branchActions(const gitui::Branch &, const QString &directory);

  public:
    GitBranchMenu(QWidget *parent, QList<QAction *> commands, std::function<bool()> before,
                  std::function<void()> after);
    void setWorkspace(QString directory) {
        root = std::move(directory);
        ++generation;
    }
};
