#pragma once
#include "historyrepository.h"
#include <QtCore>
#include <memory>

struct Snapshot {
    QStringList paths;
    QHash<QString, QByteArray> revisions;
    QHash<QString, char> changes, directoryChanges;
    QHash<QString, QStringList> children;
    bool canceled = false;
    QSet<QString> ignored, directories, expandableIgnored;
    bool isIgnored(QString path) const {
        while (!path.isEmpty()) {
            if (ignored.contains(path))
                return true;
            auto slash = path.lastIndexOf('/');
            if (slash < 0)
                break;
            path.truncate(slash);
        }
        return false;
    }
    bool gitRepository = false;
    QString branch, gitHead;
    QByteArray gitRefs;
    QSet<QString> staged, gitAdded, untracked;
    QString head;
    QString error;
};
using Record = history::Record;
using HistoryVersion = history::Version;
class Workspace {
  public:
    explicit Workspace(QString directory, QString storageDirectory = {});
    Snapshot scan(std::shared_ptr<std::atomic_bool> cancel = {}); // Invoked serially on a worker.
    QList<Record> history(const QString &path, qint64 beforeId = std::numeric_limits<qint64>::max()) const;
    HistoryVersion record(qint64 id) const;
    QByteArray original(const QString &head, const QString &path, bool &ok) const;
    qint64 cachedBytes() const { return retainedBytes.load(); }
    QString root;
    std::atomic_bool captureRequested{false};
    std::atomic_bool useSnapshot{false};

  private:
    struct Entry {
        qint64 size, stamp;
        QByteArray digest, bytes;
    };
    std::atomic<qint64> retainedBytes{0};
    QHash<QString, Entry> previous;
    bool initialized = false;
    QHash<QString, QByteArray> sessionBaseline;
    std::shared_ptr<history::Repository> repository;
};
