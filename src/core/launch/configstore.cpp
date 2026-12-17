// SPDX-License-Identifier: GPL-3.0-only
#include "configstore.h"
namespace launches {
Store::Store(QString directory, QString storage) : root(QDir(directory).absolutePath()) {
    if (storage.isEmpty())
        storage =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/run-configurations";
    local =
        storage + "/" + QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex() + ".json";
    shared = QDir(root).filePath(".simple-ide/run.json");
}
Stored Store::load() const {
    Stored result;
    QSet<QString> ids;
    for (auto path : {local, shared}) {
        QFile f(path);
        if (!f.exists()) {
            result.originals[path] = {};
            continue;
        }
        if (!f.open(QIODevice::ReadOnly) || f.size() > 256 * 1024) {
            result.error += "无法读取运行配置：" + path + "\n";
            continue;
        }
        auto bytes = f.readAll();
        result.originals[path] = bytes;
        QJsonParseError parse;
        auto object = QJsonDocument::fromJson(bytes, &parse).object();
        if (parse.error != QJsonParseError::NoError || object["version"].toInt() != 1 ||
            !object["configurations"].isArray()) {
            result.error += "运行配置版本或内容无效，未覆盖：" + path + "\n";
            continue;
        }
        for (auto item : object["configurations"].toArray()) {
            auto value = decode(item.toObject());
            if (value.id.isEmpty() || value.name.isEmpty() || value.type.isEmpty() ||
                ids.contains(value.id)) {
                result.error += "运行配置 ID、名称或类型无效。\n";
                continue;
            }
            bool valid = true;
            auto raw = item.toObject();
            if (raw.contains("arguments") && !raw["arguments"].isArray())
                valid = false;
            for (auto a : raw["arguments"].toArray())
                valid &= a.isString();
            for (auto v : value.environment)
                valid &= v.isString();
            if (!valid) {
                result.error += "运行配置参数或环境变量格式无效。\n";
                continue;
            }
            ids.insert(value.id);
            value.shared = path == shared;
            result.configs << value;
        }
    }
    if (result.configs.isEmpty() && result.error.isEmpty() && result.originals.value(local).isNull() &&
        result.originals.value(shared).isNull()) {
        auto key =
            "run/" + QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
        auto command = QSettings().value(key).toString();
        if (!command.isEmpty()) {
            Config legacy;
            legacy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            legacy.name = "Run";
            legacy.type = "builtin.command";
            legacy.options = {{"command", command}, {"shell", true}};
            result.configs << legacy;
        }
    }
    return result;
}
QString Store::save(const Stored &original, const QList<Config> &configs) const {
    return saveFiles(original, configs, false);
}
QString Store::saveLocal(const Stored &original, const QList<Config> &configs) const {
    return saveFiles(original, configs, true);
}
QString Store::saveFiles(const Stored &original, const QList<Config> &configs, bool localOnly) const {
    if (!original.error.isEmpty())
        return original.error;
    QList<QPair<QString, QByteArray>> writes;
    QSet<QString> ids;
    for (auto c : configs) {
        if (c.id.isEmpty() || c.name.trimmed().isEmpty() || c.type.isEmpty() || ids.contains(c.id))
            return "配置 ID、名称或类型无效。";
        ids.insert(c.id);
    }
    for (auto path : {local, shared}) {
        if (localOnly && path == shared)
            continue;
        QJsonArray array;
        for (auto c : configs)
            if (c.shared == (path == shared))
                array << encode(c);
        if (path == shared && array.isEmpty() && original.originals.value(path).isNull())
            continue;
        auto bytes = QJsonDocument(QJsonObject{{"version", 1}, {"configurations", array}}).toJson();
        if (bytes.size() > 256 * 1024)
            return "运行配置超过 256 KiB。";
        QFile disk(path);
        QByteArray current;
        if (disk.exists()) {
            if (!disk.open(QIODevice::ReadOnly))
                return disk.errorString();
            current = disk.readAll();
        }
        if (current != original.originals.value(path) ||
            current.isNull() != original.originals.value(path).isNull())
            return "运行配置被外部修改，请关闭窗口后重新打开。";
        writes << qMakePair(path, bytes);
    }
    // Prepare both files before publishing either; errors keep the dialog's draft available.
    std::vector<std::unique_ptr<QSaveFile>> pending;
    for (auto pair : writes) {
        if (!QDir().mkpath(QFileInfo(pair.first).absolutePath()))
            return "无法创建运行配置目录。";
        auto output = std::make_unique<QSaveFile>(pair.first);
        if (!output->open(QIODevice::WriteOnly) || output->write(pair.second) != pair.second.size())
            return output->errorString();
        pending.push_back(std::move(output));
    }
    for (auto &output : pending)
        if (!output->commit())
            return output->errorString();
    return {};
}
} // namespace launches
