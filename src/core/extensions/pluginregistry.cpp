// SPDX-License-Identifier: GPL-3.0-only
#include "pluginregistry.h"
#include "extensionstate.h"
namespace plugins {
QStringList Registry::reload(const QStringList &directories, bool force) {
    if (initialized && attempted == directories && !force)
        return errors;
    initialized = true;
    attempted = directories;
    errors.clear();
    QList<Command> next;
    QSet<QString> ids, packages;
    for (const auto &directory : directories) {
        QFile file(directory + "/plugin.json");
        if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
            errors << "无法读取插件清单：" + directory;
            continue;
        }
        QJsonParseError parse;
        auto object = QJsonDocument::fromJson(file.readAll(), &parse).object();
        auto id = object["id"].toString();
        auto runtime = object["runtime"].toString();
        auto entry = QFileInfo(QDir(directory).filePath(object["entry"].toString())).canonicalFilePath();
        auto root = QFileInfo(directory).canonicalFilePath();
        if (parse.error != QJsonParseError::NoError || object["apiVersion"].toInt() != 1 ||
            !QRegularExpression("^[A-Za-z0-9][A-Za-z0-9_.-]*$").match(id).hasMatch() ||
            packages.contains(id) || runtime.isEmpty() || !entry.startsWith(root + "/") ||
            !QFileInfo(entry).isFile() || !object["commands"].isArray()) {
            errors << "插件版本、ID、入口或 commands 无效：" + directory;
            continue;
        }
        packages.insert(id);
        for (auto value : object["commands"].toArray()) {
            auto command = value.toObject();
            auto key = id + "/" + command["id"].toString();
            if (!QRegularExpression("^[A-Za-z0-9][A-Za-z0-9_.-]*$")
                     .match(command["id"].toString())
                     .hasMatch() ||
                command["title"].toString().isEmpty() || ids.contains(key)) {
                errors << "插件命令缺少名称或 ID 重复：" + key;
                continue;
            }
            ids.insert(key);
            next << Command{key, command["title"].toString(), root, runtime, entry};
        }
    }
    if (errors.isEmpty()) {
        commands_ = std::move(next);
        ++version;
    }
    return errors;
}
void Registry::retainDirectories(const QStringList &directories) {
    QStringList canonical;
    for (const auto &path : directories) canonical << QFileInfo(path).canonicalFilePath();
    auto before = commands_.size();
    commands_.removeIf([&](const Command &command) { return !canonical.contains(command.directory); });
    if (before != commands_.size()) ++version;
}
Registry &registry() {
    static Registry value;
    return value;
}
QStringList reload(bool force) {
    auto directories = extensionstate::directories("plugins");
    registry().retainDirectories(directories);
    return registry().reload(directories, force);
}
processes::Result invoke(const Command &command, QString selection, processes::Cancellation cancel) {
    if (selection.size() > 128 * 1024)
        return {-1, {}, "插件选区超过128Ki字符上限。", processes::Failure::OutputLimit};
    auto request =
        QJsonDocument(QJsonObject{{"command", command.id.section('/', -1)}, {"selection", selection}})
            .toJson(QJsonDocument::Compact) +
        "\n";
    if (request.size() > 1024 * 1024)
        return {-1, {}, "插件请求超过1MiB上限。", processes::Failure::OutputLimit};
    processes::Request process{command.program, {command.entry}, command.directory, {}, request};
    process.timeoutMs = 10000;
    process.stdoutLimit = 256 * 1024;
    process.stderrLimit = 64 * 1024;
    return processes::run(process, std::move(cancel));
}
Reply response(const processes::Result &result) {
    if (result.code) {
        auto error = QString::fromUtf8(result.err).trimmed();
        if (error.isEmpty())
            error = QString("插件执行失败（exit %1）。").arg(result.code);
        return {{}, error};
    }
    QJsonParseError parse;
    auto document = QJsonDocument::fromJson(result.out, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject() ||
        !document.object()["message"].isString())
        return {{}, "插件响应不是有效的 message JSON 对象。"};
    auto message = document.object()["message"].toString();
    if (message.size() > 4096)
        return {{}, "插件 message 超过4096字符上限。"};
    return {message, {}};
}
} // namespace plugins
