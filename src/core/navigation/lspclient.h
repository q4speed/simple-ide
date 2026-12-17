// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <functional>
#include <optional>
namespace navigation {
struct Location {
    QString path;
    int line = 0, column = 0;
};
struct Server {
    QString id, language, program;
    QStringList arguments;
    QJsonObject initialization, settings;
    QJsonObject dependencyChangeOptions;
    bool waitForRefreshDiagnostics = false;
    QString configurationError;
    QJsonObject setupCommand;
    QStringList restartOnChange;
};
struct Reply {
    QList<Location> locations;
    QString error;
};
class Client final : public QObject {
    QProcess *process;
    Server server;
    QString root;
    QByteArray buffer, errors;
    int nextId = 0, initializeId = 0, requestId = 0, syncKind = 0, shutdownId = 0, setupId = 0;
    bool initialized = false, stopping = false, definition = false, typeDefinition = false;
    QTimer deadline, idle;
    struct Document {
        QString text, language;
        int version = 1;
        bool opened = false;
    };
    QHash<QString, Document> documents;
    QHash<QString, int> pendingFiles;
    QHash<QString, int> refreshVersions;
    struct Query {
        QString file;
        int line = 0, column = 0;
        bool type = false;
    };
    std::optional<Query> queued;
    std::function<void(Reply)> completion;
    void send(QJsonObject);
    void notify(QString, QJsonObject = {});
    void drain();
    void receive(QJsonObject);
    void flush();
    void fail(QString);
    void finish(Reply);

  public:
    explicit Client(Server, QString root, QObject *parent = nullptr);
    ~Client() override;
    void update(const QString &file, const QString &text, const QString &language = {},
                bool forceRefresh = false);
    void prepare();
    void closeDocument(const QString &file);
    void filesChanged(const QHash<QString, int> &changes);
    bool restartRequired(const QHash<QString, int> &changes) const;
    void query(QString file, int line, int column, bool type, std::function<void(Reply)>);
    void cancel();
    void stop();
    bool running() const;
};
QString uri(const QString &);
QList<Location> locations(const QJsonValue &);
} // namespace navigation
