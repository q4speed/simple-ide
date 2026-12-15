// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <atomic>
#include <memory>
namespace filetree {
struct Entry {
    QString path;
    char status = 'M';
    QString detail;
    QString group;
};
struct Group {
    QString id, title;
};
struct Node {
    QString name, path, detail;
    char status = 'M';
    int parent = -1, row = 0, leaves = 0, checked = 0;
    bool file = false;
    QVector<int> children;
    QString group;
    bool category = false;
};
struct Input {
    QString title;
    QList<Entry> files;
    QSet<QString> selected;
    QList<Group> groups;
};
struct Tree {
    QVector<Node> nodes;
    QHash<QString, int> paths;
    QSet<QString> selected;
};
using TreePtr = std::shared_ptr<Tree>;
TreePtr build(Input, std::shared_ptr<std::atomic_bool> cancel = {});
} // namespace filetree
