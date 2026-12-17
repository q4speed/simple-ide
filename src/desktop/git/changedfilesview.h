// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "filehierarchy.h"
#include <QtWidgets>
#include <functional>
#include <memory>
// Shared lightweight adapter: hierarchical data is built off-thread; Qt indexes are created on demand.
class ChangedFilesView final : public QTreeView {
    Q_OBJECT
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit ChangedFilesView(int columns = 1, QWidget *parent = nullptr);
    ~ChangedFilesView() override;
    void setEntries(QString title, QList<filetree::Entry>, bool checkable = false, QSet<QString> checked = {},
                    QString preferred = {}, QList<filetree::Group> groups = {});
    void clear();
    void setHeaderLabel(QString);
    bool loading() const;
    QModelIndex findPath(const QString &) const;
    QString currentPath() const;
    QSet<QString> checkedPaths() const;
    void checkPath(const QString &, bool);
    // Opt-in metadata moves, never filesystem drops. Other changed-file views stay read-only.
    using GroupMove = std::function<bool(QSet<QString>, QString)>;
    void setGroupMoveHandler(GroupMove);

  protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void paintEvent(QPaintEvent *) override;
  signals:
    void ready();
    void checksChanged(QSet<QString>);
};
