// SPDX-License-Identifier: GPL-3.0-only
#include "lspclient.h"
#include "processsupervisor.h"
namespace navigation {
QString uri(const QString &file) {
    return QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()).toString(QUrl::FullyEncoded);
}
QList<Location> locations(const QJsonValue &value) {
    QList<Location> result;
    auto values = value.isArray() ? value.toArray() : QJsonArray{value};
    for (auto item : values) {
        const auto object = item.toObject();
        QUrl url(object["targetUri"].toString(object["uri"].toString()));
        auto range = object.contains("targetUri") ? object["targetSelectionRange"].toObject()
                                                  : object["range"].toObject();
        auto start = range["start"].toObject();
        int line = start["line"].toInt(-1), column = start["character"].toInt(-1);
        if (!url.isLocalFile() || line < 0 || column < 0)
            continue;
        Location location{QDir::cleanPath(url.toLocalFile()), line, column};
        bool duplicate = false;
        for (const auto &prior : result)
            if (prior.path == location.path && prior.line == line && prior.column == column)
                duplicate = true;
        if (!duplicate && result.size() < 100)
            result << location;
    }
    return result;
}
Client::Client(Server value, QString directory, QObject *parent)
    : QObject(parent), process(processes::create(this)), server(std::move(value)),
      root(std::move(directory)) {
    deadline.setSingleShot(true);
    idle.setSingleShot(true);
    idle.setInterval(120000);
    connect(&deadline, &QTimer::timeout, this, [this] {
        if (initialized && !setupId) {
            if (requestId)
                notify("$/cancelRequest", {{"id", requestId}});
            finish({{}, "查找超时；语言服务可能仍在准备索引，可以稍后重试。"});
        } else
            fail("语言服务初始化超时。");
    });
    connect(&idle, &QTimer::timeout, this, [this] { stop(); });
    connect(process, &QProcess::started, this, [this] {
        initializeId = ++nextId;
        send({{"jsonrpc", "2.0"},
              {"id", initializeId},
              {"method", "initialize"},
              {"params",
               QJsonObject{
                   {"processId", QCoreApplication::applicationPid()},
                   {"rootUri", uri(root)},
                   {"workspaceFolders",
                    QJsonArray{QJsonObject{{"uri", uri(root)}, {"name", QFileInfo(root).fileName()}}}},
                   {"clientInfo",
                    QJsonObject{{"name", "Simple IDE"}, {"version", QCoreApplication::applicationVersion()}}},
                   {"capabilities",
                    QJsonObject{
                        {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
                        {"workspace", QJsonObject{{"configuration", true}, {"workspaceFolders", true}}},
                        {"textDocument",
                         QJsonObject{{"definition", QJsonObject{{"linkSupport", true}}},
                                     {"typeDefinition", QJsonObject{{"linkSupport", true}}},
                                     {"synchronization",
                                      QJsonObject{{"didSave", false}, {"dynamicRegistration", false}}}}}}},
                   {"initializationOptions", server.initialization}}}});
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [this] {
        buffer += process->readAllStandardOutput();
        if (buffer.size() > 16 * 1024 * 1024)
            fail("语言服务输出超过上限。");
        else
            drain();
    });
    connect(process, &QProcess::readyReadStandardError, this,
            [this] { errors = (errors + process->readAllStandardError()).right(65536); });
    connect(process, &QProcess::errorOccurred, this, [this](auto) {
        if (!stopping)
            fail("语言服务无法运行：" + process->errorString());
    });
    connect(process, &QProcess::finished, this, [this] {
        if (!stopping)
            fail("语言服务已退出。\n" + QString::fromUtf8(errors).right(2000));
        initialized = false;
    });
}
Client::~Client() { stop(); }
bool Client::running() const { return processes::active(process); }
void Client::send(QJsonObject object) {
    auto body = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (process->bytesToWrite() + body.size() > 12 * 1024 * 1024) {
        fail("语言服务写入积压超过上限。");
        return;
    }
    process->write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
}
void Client::notify(QString method, QJsonObject params) {
    send({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
}
void Client::drain() {
    while (true) {
        int header = buffer.indexOf("\r\n\r\n");
        if (header < 0) {
            if (buffer.size() > 8192)
                fail("语言服务消息头无效。");
            return;
        }
        if (header > 8192) {
            fail("语言服务消息头过长。");
            return;
        }
        int length = -1;
        for (auto line : buffer.left(header).split('\n'))
            if (line.trimmed().toLower().startsWith("content-length:")) {
                bool ok = false;
                length = line.mid(line.indexOf(':') + 1).trimmed().toInt(&ok);
                if (!ok)
                    length = -1;
            }
        if (length < 0 || length > 8 * 1024 * 1024) {
            fail("语言服务消息长度无效。");
            return;
        }
        if (buffer.size() < header + 4 + length)
            return;
        auto body = buffer.mid(header + 4, length);
        buffer.remove(0, header + 4 + length);
        QJsonParseError error;
        auto doc = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) {
            fail("语言服务返回了无效 JSON。");
            return;
        }
        QPointer<Client> guard(this);
        receive(doc.object());
        if (!guard)
            return;
    }
}
void Client::receive(const QJsonObject message) {
    if (stopping) {
        if (shutdownId && message["id"].toInt(-1) == shutdownId) {
            shutdownId = 0;
            notify("exit");
        }
        return;
    }

    if (message["method"].toString() == "textDocument/publishDiagnostics") {
        const auto params = message["params"].toObject();
        auto file = QUrl(params["uri"].toString()).toLocalFile();
        if (refreshVersions.contains(file) && params["version"].toInt(-1) >= refreshVersions.value(file)) {
            refreshVersions.remove(file);
            flush();
        }
        return;
    }
    if (message.contains("method")) {
        if (!message.contains("id"))
            return;
        auto method = message["method"].toString();
        QJsonValue result;
        if (method == "workspace/configuration") {
            QJsonArray values;
            for (auto item : message["params"].toObject()["items"].toArray()) {
                auto section = item.toObject()["section"].toString();
                QJsonValue value = server.settings;
                for (const auto &part : section.split('.', Qt::SkipEmptyParts))
                    value = value.toObject().value(part);
                values << value;
            }
            result = values;
        } else if (method == "workspace/workspaceFolders")
            result = QJsonArray{QJsonObject{{"uri", uri(root)}, {"name", QFileInfo(root).fileName()}}};
        else if (method == "workspace/applyEdit")
            result = QJsonObject{{"applied", false},
                                 {"failureReason", "Navigation client does not apply workspace edits"}};
        else if (method != "client/registerCapability" && method != "client/unregisterCapability" &&
                 method != "window/workDoneProgress/create" && method != "window/showMessageRequest") {
            send({{"jsonrpc", "2.0"},
                  {"id", message["id"]},
                  {"error", QJsonObject{{"code", -32601}, {"message", "Method not supported"}}}});
            return;
        }
        send({{"jsonrpc", "2.0"},
              {"id", message["id"]},
              {"result", result.isUndefined() ? QJsonValue(QJsonValue::Null) : result}});
        return;
    }
    int id = message["id"].toInt(-1);
    if (setupId && id == setupId) {
        setupId = 0;
        if (message.contains("error")) {
            fail("语言服务项目配置失败：" + message["error"].toObject()["message"].toString());
            return;
        }
        if (!queued)
            deadline.stop();
        flush();
        return;
    }
    if (id == initializeId && !initialized) {
        if (message.contains("error")) {
            fail(message["error"].toObject()["message"].toString());
            return;
        }
        auto caps = message["result"].toObject()["capabilities"].toObject();
        if (caps["positionEncoding"].toString("utf-16") != "utf-16") {
            fail("语言服务没有协商 UTF-16 位置编码。");
            return;
        }
        auto sync = caps["textDocumentSync"];
        syncKind = sync.isObject() ? sync.toObject()["change"].toInt() : sync.toInt();
        if (syncKind != 1 && syncKind != 2) {
            fail("语言服务不支持当前所需的文档同步。");
            return;
        }
        definition = caps["definitionProvider"].toBool() || caps["definitionProvider"].isObject();
        typeDefinition = caps["typeDefinitionProvider"].toBool() || caps["typeDefinitionProvider"].isObject();
        initialized = true;
        notify("initialized");
        notify("workspace/didChangeConfiguration", {{"settings", server.settings}});
        if (!server.setupCommand.isEmpty()) {
            setupId = ++nextId;
            send({{"jsonrpc", "2.0"},
                  {"id", setupId},
                  {"method", "workspace/executeCommand"},
                  {"params", server.setupCommand}});
            deadline.start(20000);
        } else {
            if (!queued)
                deadline.stop();
            flush();
        }
        return;
    }
    if (id == requestId && completion) {
        if (message.contains("error"))
            finish({{}, message["error"].toObject()["message"].toString("跳转请求失败。")});
        else
            finish({locations(message["result"]), {}});
    }
}
void Client::update(const QString &file, const QString &text, const QString &language, bool forceRefresh) {
    if ((!documents.contains(file) && documents.size() >= 64) || text.toUtf8().size() > 2 * 1024 * 1024)
        return;
    auto &document = documents[file];
    const auto languageId =
        language.isEmpty() ? (document.language.isEmpty() ? server.language : document.language) : language;
    if (document.opened && document.language != languageId) {
        notify("textDocument/didClose", {{"textDocument", QJsonObject{{"uri", uri(file)}}}});
        document.opened = false;
    }
    document.language = languageId;

    if (document.opened && document.text == text && !forceRefresh)
        return;
    auto previous = document.text;
    document.text = text;
    if (!initialized)
        return;
    if (!document.opened) {
        notify("textDocument/didOpen", {{"textDocument", QJsonObject{{"uri", uri(file)},
                                                                     {"languageId", document.language},
                                                                     {"version", document.version},
                                                                     {"text", text}}}});
        document.opened = true;
    } else {
        ++document.version;
        QJsonObject change{{"text", text}};
        if (syncKind == 2) {
            int line = previous.count('\n');
            int last = previous.lastIndexOf('\n');
            change["range"] =
                QJsonObject{{"start", QJsonObject{{"line", 0}, {"character", 0}}},
                            {"end", QJsonObject{{"line", line}, {"character", previous.size() - last - 1}}}};
        }
        QJsonObject params{{"textDocument", QJsonObject{{"uri", uri(file)}, {"version", document.version}}},
                           {"contentChanges", QJsonArray{change}}};
        if (forceRefresh)
            for (auto it = server.dependencyChangeOptions.begin(); it != server.dependencyChangeOptions.end();
                 ++it)
                if (it.key() != "textDocument" && it.key() != "contentChanges")
                    params[it.key()] = it.value();
        if (server.waitForRefreshDiagnostics && (forceRefresh || refreshVersions.contains(file))) {
            refreshVersions[file] = document.version;
            params["wantDiagnostics"] = true;
        }
        notify("textDocument/didChange", params);
    }
}
void Client::closeDocument(const QString &file) {
    if (initialized && documents.value(file).opened)
        notify("textDocument/didClose", {{"textDocument", QJsonObject{{"uri", uri(file)}}}});
    documents.remove(file);
    refreshVersions.remove(file);
}
bool Client::restartRequired(const QHash<QString, int> &changes) const {
    for (const auto &path : server.restartOnChange)
        if (changes.contains(path))
            return true;
    return false;
}
void Client::filesChanged(const QHash<QString, int> &changes) {
    for (auto it = changes.begin(); it != changes.end(); ++it)
        if (it.value() >= 1 && it.value() <= 3 && pendingFiles.size() < 1024)
            pendingFiles[it.key()] = it.value();
    if (!initialized)
        return;
    QJsonArray events;
    for (auto it = pendingFiles.begin(); it != pendingFiles.end(); ++it)
        events << QJsonObject{{"uri", uri(it.key())}, {"type", it.value()}};
    pendingFiles.clear();
    if (!events.isEmpty()) {
        notify("workspace/didChangeWatchedFiles", {{"changes", events}});
        // Some servers update the index but retain an active translation unit's old preamble.
        // A new buffer version also refreshes dependencies without touching the draft or disk.
        const auto files = documents.keys();
        for (const auto &file : files)
            if (documents.value(file).opened)
                update(file, documents[file].text, documents[file].language, true);
    }
}
void Client::query(QString file, int line, int column, bool type, std::function<void(Reply)> callback) {
    if (!server.configurationError.isEmpty()) {
        callback({{}, server.configurationError});
        return;
    }
    if (stopping && running()) {
        callback({{}, "语言服务正在停止，请稍后重试。"});
        return;
    }
    if (!documents.contains(file)) {
        callback({{}, "文档未同步，或超过语言服务资源上限。"});
        return;
    }
    cancel();
    completion = std::move(callback);
    queued = Query{file, line, column, type};
    idle.start();
    deadline.start(initialized ? 15000 : 20000);
    prepare();
}
void Client::prepare() {
    if (!server.configurationError.isEmpty() || (stopping && running()))
        return;
    idle.start();
    if ((!initialized || setupId) && !deadline.isActive())
        deadline.start(20000);
    if (!running()) {
        if (process->state() != QProcess::NotRunning) {
            fail("语言服务正在停止，请稍后重试。");
            return;
        }
        deadline.start(20000);
        stopping = false;
        initialized = false;
        initializeId = setupId = 0;
        buffer.clear();
        errors.clear();
        for (auto &doc : documents)
            doc.opened = false;
        process->setWorkingDirectory(root);
        process->start(server.program, server.arguments);
    } else if (initialized)
        flush();
}
void Client::flush() {
    if (!initialized || setupId)
        return;
    const auto files = documents.keys();
    for (const auto &file : files)
        if (!documents[file].opened)
            update(file, documents[file].text);
    filesChanged({});
    if (!queued)
        return;
    if (refreshVersions.contains(queued->file))
        return;
    auto query = *queued;
    queued.reset();
    if (!(query.type ? typeDefinition : definition)) {
        finish({{}, query.type ? "此服务不支持查找类型定义。" : "此服务不支持查找定义。"});
        return;
    }
    requestId = ++nextId;
    send({{"jsonrpc", "2.0"},
          {"id", requestId},
          {"method", query.type ? "textDocument/typeDefinition" : "textDocument/definition"},
          {"params",
           QJsonObject{{"textDocument", QJsonObject{{"uri", uri(query.file)}}},
                       {"position", QJsonObject{{"line", query.line}, {"character", query.column}}}}}});
    deadline.start(15000);
}
void Client::finish(Reply reply) {
    deadline.stop();
    queued.reset();
    requestId = 0;
    auto callback = std::move(completion);
    completion = {};
    if (callback)
        callback(std::move(reply));
}
void Client::cancel() {
    if (requestId && initialized)
        notify("$/cancelRequest", {{"id", requestId}});
    completion = {};
    queued.reset();
    requestId = 0;
    deadline.stop();
}
void Client::fail(QString message) {
    stop();
    finish({{}, std::move(message)});
}
void Client::stop() {
    if (stopping)
        return;
    stopping = true;
    idle.stop();
    deadline.stop();
    if (initialized && process->state() == QProcess::Running) {
        shutdownId = ++nextId;
        send({{"jsonrpc", "2.0"},
              {"id", shutdownId},
              {"method", "shutdown"},
              {"params", QJsonValue(QJsonValue::Null)}});
        QTimer::singleShot(500, this, [this] {
            if (stopping && shutdownId) {
                shutdownId = 0;
                notify("exit");
            }
        });
        processes::stop(process, 1000, false);
    } else
        processes::stop(process);

    initialized = false;
    refreshVersions.clear();
    for (auto &doc : documents)
        doc.opened = false;
}
} // namespace navigation
