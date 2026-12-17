// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <memory>
namespace changelists {
struct List {
    QString id, name;
};
class Store final : public QObject {
    Q_OBJECT
    struct State {
        QList<List> lists;
        QString defaultId;
        QMap<QString, QString> owners;
    } state;
    QString key, loadError;
    explicit Store(QString root);
    QString write(State);

  public:
    static std::shared_ptr<Store> acquire(const QString &root);
    QList<List> lists() const { return state.lists; }
    QString defaultId() const { return state.defaultId; }
    QString owner(const QString &path) const { return state.owners.value(path, state.defaultId); }
    QString error() const { return loadError; }
    bool contains(const QString &id) const;
    QString observe(const QSet<QString> &changedPaths);
    QString create(QString name, QString *id = nullptr);
    QString rename(const QString &id, QString name);
    QString setDefault(const QString &id);
    QString remove(const QString &id);
    QString move(const QSet<QString> &paths, const QString &id);
    QString renamedPaths(const QString &before, const QString &after);
  signals:
    void changed();
};
} // namespace changelists
