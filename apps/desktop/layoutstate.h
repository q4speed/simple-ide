// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include <functional>
// UI-only persistence. Domain services must not depend on this module.
namespace layoutstate {
using Defaults = std::function<QList<int>(const QSplitter &)>;
// -1 preserves proportions. An elastic section consumes remaining space, preserving other panes in pixels.
void splitter(QSplitter *, const QString &id, Defaults defaults, const QString &scope = {}, int elasticSection = -1);
void window(QMainWindow *, const QString &id);
void header(QHeaderView *, const QString &id, const QString &scope = {}, int initialFillSection = -1);
bool customized(const QObject *);
void renamedTreePaths(QObject *binding, const QString &before, const QString &after);
// Suppress automatic restore/persistence during a temporary layout transition.
void setSuspended(QWidget *, bool);
void dock(QDockWidget *, const QString &id);
// Directory items expose a stable relative path through pathRole. Restores lazy children as they arrive.
// Delete the returned binding before rebinding the same view to a different project.
QObject *tree(QTreeWidget *, const QString &id, const QString &scope, int pathRole = Qt::UserRole + 1);
} // namespace layoutstate
