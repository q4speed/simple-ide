// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
namespace extensionmanager {
struct Entry {
    QString kind, id, name, version, directory, error, effective;
    bool builtin = false, enabled = true;
    QString identity() const { return builtin ? id : directory; }
};
QList<Entry> entries();
QString installDirectory(const QString &);
QString setEnabled(const Entry &, bool);
void remove(const Entry &);
void reload();
class Dialog final : public QDialog {
    QTreeWidget *list;
    QLabel *details, *feedback;
    QPushButton *toggle, *removeButton;
    void fill(QString selection = {});
    void select();
    Entry current() const;
    QList<Entry> rows;

  public:
    explicit Dialog(QWidget *parent = nullptr);
    QString install(const QString &);
};
} // namespace extensionmanager
