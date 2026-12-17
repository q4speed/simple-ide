// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <optional>
namespace history {
struct Record {
    qint64 id;
    QString path, kind;
    qint64 time;
};
struct Version {
    QByteArray before, after;
    bool available = false;
    QString error;
};
struct Content {
    bool exists = false;
    QByteArray bytes;
};
struct Event {
    QString path, kind;
    Content before, after;
};
struct BaselineFile {
    QByteArray revision, bytes;
};
using BaselineFiles = QHash<QString, BaselineFile>;
struct Baseline {
    QString id, error;
    BaselineFiles files;
};
struct WriteResult {
    QString capturedId, error;
};
struct Policy {
    qint64 retentionSeconds = 72 * 60 * 60, payloadBytes = 128 * 1024 * 1024;
    int maximumEvents = 10000;
};
class Repository {
    QString filename;
    Policy policy;

  public:
    explicit Repository(QString path, Policy policy = {}) : filename(std::move(path)), policy(policy) {}
    WriteResult publish(const QList<Event> &, const std::optional<BaselineFiles> &capture = {}) const;
    Baseline baseline() const;
    QByteArray original(const QString &id, const QString &path, bool &ok) const;
    QList<Record> page(const QString &, qint64 before) const;
    Version version(qint64 id) const;
};
} // namespace history
