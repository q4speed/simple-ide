// SPDX-License-Identifier: GPL-3.0-only
#include "debugsession.h"
#include "processsupervisor.h"
#include <QHostAddress>
DebugSession::DebugSession(QObject *parent) : QObject(parent), process(processes::create(this)) {}
bool DebugSession::running() const { return processes::active(process); }
bool DebugSession::paused() const {
    if (activeSession && activeSession != this)
        return activeSession->paused();
    return paused_ && !stopping;
}

void DebugSession::start(QString adapter, QStringList arguments, QString root, QString program,
                         QString adapterId) {
    QJsonObject launch{{"name", "Simple IDE"}, {"type", adapterId}, {"request", "launch"},
                       {"program", program},   {"cwd", root},       {"console", "internalConsole"},
                       {"stopOnEntry", true}};
    if (adapterId == "python")
        launch.insert("python", adapter);
    startConfigured(adapter, arguments, root, adapterId, launch);
}
void DebugSession::startConfigured(QString adapter, QStringList arguments, QString root, QString adapterId,
                                   QJsonObject launch, QProcessEnvironment environment, QString transport) {
    protocol = transport;
    adapterType = adapterId;
    launch.insert("type", adapterId);
    launch.insert("request", "launch");
    if (!launch.contains("name"))
        launch.insert("name", "Simple IDE");
    if (!launch.contains("cwd"))
        launch.insert("cwd", root);
    process->setWorkingDirectory(root);
    if (!environment.isEmpty())
        process->setProcessEnvironment(environment);
    connect(process, &QProcess::readyReadStandardOutput, this, [this] {
        auto bytes = process->readAllStandardOutput();
        if (protocol == "js-debug-tcp") {
            if (socket)
                return;
            announcement += bytes;
            static const QRegularExpression listen("Debug server listening at 127\\.0\\.0\\.1:(\\d+)");
            const auto match = listen.match(QString::fromUtf8(announcement));
            if (match.hasMatch()) {
                port = match.captured(1).toUShort();
                openChannel(property("launch").toJsonObject());
            } else if (announcement.size() > 8192)
                stop();
        } else {
            buffer += bytes;
            drain();
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [this] {
        if (output)
            output(QString::fromUtf8(process->readAllStandardError()));
    });
    connect(process, &QProcess::errorOccurred, this, [this](auto) {
        if (output && !stopping)
            output(process->errorString());
        if (startup)
            startup->stop();
        if (process->error() == QProcess::FailedToStart && !endedNotified) {
            endedNotified = true;
            if (ended)
                ended();
        }
    });
    connect(process, &QProcess::finished, this, [this] {
        if (startup)
            startup->stop();
        if (socket)
            socket->abort();
        for (auto child : children)
            if (child->socket)
                child->socket->abort();
        if (!endedNotified) {
            endedNotified = true;
            if (ended)
                ended();
        }
    });
    setProperty("launch", launch);
    startup = new QTimer(this);
    startup->setSingleShot(true);
    connect(startup, &QTimer::timeout, this, [this] {
        if (output)
            output("调试器初始化超时，已停止。");
        stop();
    });
    startup->start(20000);
    connect(process, &QProcess::started, this, [=, this] {
        if (protocol != "js-debug-tcp")
            initialize(adapterId, launch);
    });
    process->start(adapter, arguments);
}
void DebugSession::initialize(QString id, QJsonObject launch) {
    const auto command = launch["request"].toString("launch");
    request("initialize",
            {{"adapterID", id},
             {"clientID", "simple-ide"},
             {"linesStartAt1", true},
             {"columnsStartAt1", true},
             {"pathFormat", "path"},
             {"supportsStartDebuggingRequest", true}},
            [this, command, launch](auto) { request(command, launch); });
}
void DebugSession::openChannel(QJsonObject launch) {
    if (!startup) {
        startup = new QTimer(this);
        startup->setSingleShot(true);
        connect(startup, &QTimer::timeout, this, [this] {
            if (output)
                output("子进程调试初始化超时，已停止。");
            (owner ? owner : this)->stop();
        });
        startup->start(20000);
    }
    socket = new QTcpSocket(this);
    connect(socket, &QTcpSocket::connected, this, [this, launch] { initialize(adapterType, launch); });
    connect(socket, &QTcpSocket::readyRead, this, [this] {
        buffer += socket->readAll();
        drain();
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [this](auto) {
        auto root = owner ? owner : this;
        if (root->running() && !root->stopping && socket->error() != QAbstractSocket::RemoteHostClosedError) {
            if (output)
                output("DAP · " + socket->errorString());
            root->stop();
        }
    });
    socket->connectToHost(QHostAddress::LocalHost, port);
}
void DebugSession::writePacket(QJsonObject packet) {
    packet.insert("seq", ++sequence);
    const auto payload = QJsonDocument(packet).toJson(QJsonDocument::Compact);
    const auto bytes = "Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
    if (socket)
        socket->write(bytes);
    else if (process->state() == QProcess::Running)
        process->write(bytes);
}
void DebugSession::request(const QString &command, QJsonObject args, Reply reply) {
    if ((!socket && process->state() != QProcess::Running) ||
        (socket && socket->state() != QAbstractSocket::ConnectedState))
        return;
    if (reply)
        replies.insert(sequence + 1, std::move(reply));
    writePacket({{"type", "request"}, {"command", command}, {"arguments", args}});
}
void DebugSession::drain() {
    while (true) {
        auto end = buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (buffer.size() > 8192)
                (owner ? owner : this)->stop();
            return;
        }
        static QRegularExpression length("(?im)^Content-Length:\\s*(\\d+)\\s*$");
        auto m = length.match(QString::fromLatin1(buffer.left(end)));
        bool ok = false;
        int size = m.captured(1).toInt(&ok);
        if (!ok || size < 0 || size > 16 * 1024 * 1024) {
            (owner ? owner : this)->stop();
            return;
        }
        if (buffer.size() < end + 4 + size)
            return;
        auto doc = QJsonDocument::fromJson(buffer.mid(end + 4, size));
        buffer.remove(0, end + 4 + size);
        dispatch(doc.object());
    }
}
void DebugSession::dispatch(QJsonObject packet) {
    auto body = packet["body"].toObject();
    if (packet["type"] == "request") {
        const auto command = packet["command"].toString();
        const bool supported = command == "startDebugging" && protocol == "js-debug-tcp";
        auto root = owner ? owner : this;
        const bool accepted = supported && root->children.size() < 128 && root->running();
        writePacket({{"type", "response"},
                     {"request_seq", packet["seq"]},
                     {"command", command},
                     {"success", accepted},
                     {"message", accepted ? "" : "Unsupported debug adapter request"}});
        if (accepted) {
            auto args = packet["arguments"].toObject();
            auto launch = args["configuration"].toObject();
            launch["request"] = args["request"].toString("attach");
            auto child = new DebugSession(root);
            child->owner = root;
            child->protocol = protocol;
            child->adapterType = adapterType;
            child->port = port;
            child->breakpoints = root->breakpoints;
            child->output = [root](QString text) {
                if (root->output)
                    root->output(text);
            };
            child->location = [root](QString path, int line) {
                if (root->location)
                    root->location(path, line);
            };
            root->children << child;
            child->openChannel(launch);
        }
        return;
    }
    if (packet["type"] == "response") {
        auto reply = replies.take(packet["request_seq"].toInt());
        if (!packet["success"].toBool()) {
            if (output)
                output(packet["command"].toString() + " · " + packet["message"].toString());
            const auto command = packet["command"].toString();
            if (command == "continue" || command == "next") {
                paused_ = true;
                auto root = owner ? owner : this;
                if (root->stateChanged)
                    root->stateChanged();
            }
            if (command == "initialize" || command == "launch" || command == "attach")
                (owner ? owner : this)->stop();
        } else {
            if (startup && (packet["command"] == "launch" || packet["command"] == "attach"))
                startup->stop();
            if (reply)
                reply(body);
        }
        return;
    }
    auto event = packet["event"].toString();
    if (event == "initialized") {
        configured = true;
        for (const auto &path : breakpoints.keys())
            sendBreakpoints(path);
        request("configurationDone", {});
    } else if (event == "output") {
        if (output && body["category"] != "telemetry")
            output(body["output"].toString());
    } else if (event == "stopped") {
        (owner ? owner : this)->activeSession = this;
        thread = body["threadId"].toInt();
        paused_ = true;
        auto root = owner ? owner : this;
        if (root->stateChanged)
            root->stateChanged();
        request("stackTrace", {{"threadId", thread}, {"startFrame", 0}, {"levels", 1}},
                [this](auto response) {
                    auto frames = response["stackFrames"].toArray();
                    if (frames.isEmpty())
                        return;
                    auto top = frames.first().toObject();
                    frame = top["id"].toInt();
                    auto path = top["source"].toObject()["path"].toString();
                    int line = top["line"].toInt();
                    if (output)
                        output(QString("暂停 · %1:%2").arg(path).arg(line));
                    if (location && !path.isEmpty())
                        location(path, line);
                });
    } else if (event == "continued") {
        paused_ = false;
        auto root = owner ? owner : this;
        if (root->stateChanged)
            root->stateChanged();
    } else if (event == "terminated") {
        paused_ = false;
        request("disconnect", {{"terminateDebuggee", false}}, [this](auto) {
            if (socket)
                socket->disconnectFromHost();
            else
                process->closeWriteChannel();
        });
        if (protocol == "js-debug-tcp" && !owner) {
            stopping = true;
            processes::stop(process, 1200, false);
        }
        if (owner) {
            if (owner->activeSession == this)
                owner->activeSession.clear();
            owner->children.removeOne(this);
            if (owner->stateChanged)
                owner->stateChanged();
            deleteLater();
        }
    }
}
void DebugSession::sendBreakpoints(const QString &path) {
    QJsonArray entries;
    for (auto line : breakpoints.value(path))
        entries.append(QJsonObject{{"line", line}});
    request("setBreakpoints", {{"source", QJsonObject{{"path", path}}}, {"breakpoints", entries}});
}
void DebugSession::setBreakpoints(const QString &path, const QList<int> &lines) {
    breakpoints[path] = lines;
    for (auto child : children)
        child->setBreakpoints(path, lines);
    if (configured)
        sendBreakpoints(path);
}
void DebugSession::resume(bool step) {
    if (activeSession && activeSession != this) {
        activeSession->resume(step);
        return;
    }
    if (thread && paused_) {
        paused_ = false;
        auto root = owner ? owner : this;
        if (root->stateChanged)
            root->stateChanged();
        request(step ? "next" : "continue", {{"threadId", thread}});
    }
}
void DebugSession::evaluate(const QString &expression) {
    if (activeSession && activeSession != this) {
        activeSession->evaluate(expression);
        return;
    }
    request("evaluate", {{"frameId", frame}, {"context", "repl"}, {"expression", expression}},
            [this](auto body) {
                if (output)
                    output(body["result"].toString());
            });
}
void DebugSession::stop() {
    if (stopping)
        return;
    stopping = true;
    if (startup)
        startup->stop();
    for (auto child : children)
        child->request("disconnect", {{"terminateDebuggee", true}});
    request("disconnect", {{"terminateDebuggee", true}});
    processes::stop(process, 1200, false);
}
