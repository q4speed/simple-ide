// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "workspace.h"
#include <QTreeWidget>

class ProjectFileTree final : public QObject {
  public:
    explicit ProjectFileTree(QTreeWidget *view);
    void reset(const QString &directory);
    void apply(const Snapshot &next);
    void removeFile(const QString &path);
    void saved(const QString &path, const QByteArray &bytes);
    void renameTreeItems(const QString &path, const QString &destination);
    void refreshColors(QSet<QString> dirty);
    QTreeWidgetItem *node(const QString &path) const { return treeNodes.value(path); }

  private:
    void populateIgnored(QTreeWidgetItem *item);
    void populateTracked(QTreeWidgetItem *item);
    void drawTree();
    QTreeWidget *tree;
    QObject *treeState = nullptr;
    QString root;
    Snapshot snapshot;
    QHash<QString, QTreeWidgetItem *> treeNodes;
    QHash<QString, QByteArray> pendingSavedColors;
};
