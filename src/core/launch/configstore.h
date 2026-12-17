// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "launchtypes.h"
namespace launches {
struct Stored {
    QList<Config> configs;
    QHash<QString, QByteArray> originals;
    QString error;
};
class Store {
    QString root, local, shared;
    QString saveFiles(const Stored &, const QList<Config> &, bool localOnly) const;

  public:
    explicit Store(QString root, QString storageDirectory = {});
    Stored load() const;
    QString save(const Stored &, const QList<Config> &) const;
    QString saveLocal(const Stored &, const QList<Config> &) const;
    QString projectFile() const { return shared; }
};
} // namespace launches
