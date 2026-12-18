// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "textpreview.h"
#include "previewtools.h"
#include "jsondocument.h"
#include "latesttask.h"
#include <QtWidgets>

namespace previews {
class JsonTree;
class JsonPreview final : public TextPreview {
    LatestTask<QString, jsonview::Document> *task;
    JsonTree *model;
    QTreeView *tree = new QTreeView;
    PreviewTools *tools;
    QToolButton *error = new QToolButton;
    QStackedWidget *pages = new QStackedWidget;
    QList<QAction *> treeActions;
    int editedId = -1;
    bool editedKey = false;
    QPoint pressPoint;
    QPersistentModelIndex pressed;
    bool eventFilter(QObject *, QEvent *) override;
    void install(jsonview::Document doc);
    void search();
    void select(int id);
    void editField(const QModelIndex &index, bool rename);
    void applyEdit(const QModelIndex &index, bool rename, const QString &text);
    void contextMenu(QPoint point);
  public:
    JsonPreview(QToolBar *bar, QHBoxLayout *row);
    std::function<void(const jsonview::Edit &)> edited;
    std::function<void(bool)> availabilityChanged;
    const jsonview::Document &snapshot() const;
    bool handleKey(QKeyEvent *key);
    void showTools(bool visible);
    void focusTree();
    void resetDocument();
    void render(const QString &, const QString &text) override;
    void invalidate() override;
    void applyFont() override;
    bool focusSearch() override;
};
} // namespace previews
