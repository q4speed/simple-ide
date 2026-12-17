// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QTcpSocket>
#include <QtCore>
#include <functional>

class DebugSession : public QObject {
  public:
    explicit DebugSession(QObject *parent = nullptr);
    void start(QString adapter, QStringList arguments, QString root, QString program, QString adapterId);
    void startConfigured(QString adapter, QStringList arguments, QString root, QString adapterId,
                         QJsonObject launch, QProcessEnvironment environment = {},
                         QString transport = "stdio");
    QProcess *processHandle() const { return process; }
    void setBreakpoints(const QString &path, const QList<int> &lines);
    void resume(bool step);
    void evaluate(const QString &expression);
    bool running() const;
    bool paused() const;
    void stop();
    std::function<void(QString)> output;
    std::function<void(QString, int)> location;
    std::function<void()> ended;
    std::function<void()> stateChanged;

  private:
    using Reply = std::function<void(QJsonObject)>;
    void request(const QString &command, QJsonObject arguments, Reply reply = {});
    void dispatch(QJsonObject packet);
    void drain();
    void initialize(QString adapterId, QJsonObject launch);
    void openChannel(QJsonObject launch);
    void writePacket(QJsonObject packet);
    DebugSession *owner = nullptr;
    QPointer<DebugSession> activeSession;
    QTcpSocket *socket = nullptr;
    QTimer *startup = nullptr;
    quint16 port = 0;
    QString protocol, adapterType;
    QList<DebugSession *> children;
    QByteArray announcement;
    void sendBreakpoints(const QString &path);
    QProcess *process;
    QByteArray buffer;
    QHash<int, Reply> replies;
    QHash<QString, QList<int>> breakpoints;
    int sequence = 0, thread = 0, frame = 0;
    bool configured = false, stopping = false, endedNotified = false, paused_ = false;
};
