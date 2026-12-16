// SPDX-License-Identifier: GPL-3.0-only
#include "changelists.h"
namespace changelists {
namespace {
bool validPath(const QString &path) {
    return !path.isEmpty() && !path.contains(QChar(0)) && !QDir::isAbsolutePath(path) &&
           QDir::cleanPath(path) == path && path != ".." && !path.startsWith("../");
}
bool validName(const QString &name) {
    return !name.isEmpty() && name.size() <= 80 && !name.contains(QRegularExpression("[\\r\\n\\t]"));
}
} // namespace
std::shared_ptr<Store> Store::acquire(const QString &root) {
    // All UI users share one model on the GUI thread; no process-wide polling or filesystem watcher.
    static QHash<QString, std::weak_ptr<Store>> stores;
    QString path = QFileInfo(root).canonicalFilePath();
    if (path.isEmpty())
        path = QDir(root).absolutePath();
    if (auto value = stores.value(path).lock())
        return value;
    auto value = std::shared_ptr<Store>(new Store(path));
    stores[path] = value;
    if (stores.size() > 128)
        for (auto it = stores.begin(); it != stores.end();) {
            if (it.value().expired())
                it = stores.erase(it);
            else
                ++it;
        }
    return value;
}
Store::Store(QString root) {
    key = "git/changelists/v1/" +
          QString(QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex());
    state.lists = {{"changes", "Changes"}};
    state.defaultId = "changes";
    auto bytes = QSettings().value(key).toByteArray();
    if (bytes.isEmpty())
        return;
    auto bad = [&] { loadError = "无法读取本地 Changelist 记录，已停止自动选择文件，请检查本机设置。"; };
    if (bytes.size() > 16 * 1024 * 1024) {
        bad();
        return;
    }
    QJsonParseError parse;
    auto json = QJsonDocument::fromJson(bytes, &parse).object();
    if (parse.error != QJsonParseError::NoError || json["version"].toInt() != 1 || !json["lists"].isArray() ||
        !json["owners"].isObject()) {
        bad();
        return;
    }
    State next;
    QSet<QString> ids, names;
    auto lists = json["lists"].toArray();
    if (lists.isEmpty() || lists.size() > 100) {
        bad();
        return;
    }
    for (auto item : lists) {
        auto obj = item.toObject();
        QString id = obj["id"].toString(), name = obj["name"].toString();
        if (id.isEmpty() || id.size() > 64 || ids.contains(id) || !validName(name) ||
            names.contains(name.toCaseFolded())) {
            bad();
            return;
        }
        ids << id;
        names << name.toCaseFolded();
        next.lists << List{id, name};
    }
    next.defaultId = json["default"].toString();
    if (!ids.contains(next.defaultId)) {
        bad();
        return;
    }
    auto owners = json["owners"].toObject();
    if (owners.size() > 100000) {
        bad();
        return;
    }
    for (auto it = owners.begin(); it != owners.end(); ++it) {
        if (!validPath(it.key()) || !ids.contains(it.value().toString())) {
            bad();
            return;
        }
        next.owners[it.key()] = it.value().toString();
    }
    state = std::move(next);
}
bool Store::contains(const QString &id) const {
    for (const auto &list : state.lists)
        if (list.id == id)
            return true;
    return false;
}
QString Store::write(State next) {
    if (!loadError.isEmpty())
        return loadError;
    QJsonArray lists;
    for (const auto &list : next.lists)
        lists << QJsonObject{{"id", list.id}, {"name", list.name}};
    QJsonObject owners;
    for (auto it = next.owners.begin(); it != next.owners.end(); ++it)
        owners[it.key()] = it.value();
    auto bytes =
        QJsonDocument(
            QJsonObject{{"version", 1}, {"lists", lists}, {"default", next.defaultId}, {"owners", owners}})
            .toJson(QJsonDocument::Compact);
    QSettings settings;
    auto previous = settings.value(key);
    if (previous.toByteArray() == bytes)
        return {};
    settings.setValue(key, bytes);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        if (previous.isValid())
            settings.setValue(key, previous);
        else
            settings.remove(key);
        return "无法保存 Changelist，请检查本机设置目录是否可写。";
    }
    state = std::move(next);
    emit changed();
    return {};
}
QString Store::observe(const QSet<QString> &paths) {
    if (!loadError.isEmpty())
        return loadError;
    if (paths.size() == state.owners.size()) {
        bool same = true;
        for (const auto &path : paths)
            if (!state.owners.contains(path)) {
                same = false;
                break;
            }
        if (same)
            return {};
    }
    if (paths.size() > 100000)
        return "改动文件超过 Changelist 的 100000 文件上限。";
    auto next = state;
    for (const auto &path : paths) {
        if (!validPath(path))
            return "Changelist 收到无效文件路径。";
        if (!next.owners.contains(path))
            next.owners[path] = next.defaultId;
    }
    for (auto it = next.owners.begin(); it != next.owners.end();)
        if (!paths.contains(it.key()))
            it = next.owners.erase(it);
        else
            ++it;
    return write(std::move(next));
}
QString Store::create(QString name, QString *id) {
    name = name.trimmed();
    if (!validName(name))
        return "分类名称不能为空，且最多 80 个字符。";
    if (state.lists.size() >= 100)
        return "最多支持 100 个 Changelist。";
    for (const auto &list : state.lists)
        if (list.name.compare(name, Qt::CaseInsensitive) == 0)
            return "已经存在同名 Changelist。";
    auto next = state;
    QString created = QUuid::createUuid().toString(QUuid::WithoutBraces);
    next.lists << List{created, name};
    auto error = write(std::move(next));
    if (error.isEmpty() && id)
        *id = created;
    return error;
}
QString Store::rename(const QString &id, QString name) {
    name = name.trimmed();
    if (!contains(id))
        return "Changelist 已不存在。";
    if (!validName(name))
        return "分类名称不能为空，且最多 80 个字符。";
    for (const auto &list : state.lists)
        if (list.id != id && list.name.compare(name, Qt::CaseInsensitive) == 0)
            return "已经存在同名 Changelist。";
    auto next = state;
    for (auto &list : next.lists)
        if (list.id == id)
            list.name = name;
    return write(std::move(next));
}
QString Store::setDefault(const QString &id) {
    if (!contains(id))
        return "Changelist 已不存在。";
    auto next = state;
    next.defaultId = id;
    return write(std::move(next));
}
QString Store::move(const QSet<QString> &paths, const QString &id) {
    if (!contains(id))
        return "Changelist 已不存在。";
    auto next = state;
    for (const auto &path : paths) {
        if (!next.owners.contains(path))
            return "文件改动已变化，请刷新 Local Changes 后重试。";
        next.owners[path] = id;
    }
    return write(std::move(next));
}
QString Store::remove(const QString &id) {
    if (!contains(id))
        return "Changelist 已不存在。";
    if (state.lists.size() == 1)
        return "至少保留一个 Changelist。";
    auto next = state;
    for (qsizetype i = 0; i < next.lists.size(); ++i)
        if (next.lists[i].id == id) {
            next.lists.removeAt(i);
            break;
        }
    if (next.defaultId == id)
        next.defaultId = next.lists.first().id;
    for (auto it = next.owners.begin(); it != next.owners.end(); ++it)
        if (it.value() == id)
            it.value() = next.defaultId;
    return write(std::move(next));
}
} // namespace changelists

QString changelists::Store::renamedPaths(const QString &before, const QString &after) {
    if (!validPath(before) || !validPath(after)) return "Changelist 收到无效文件路径。";
    auto next = state;
    for (auto it = state.owners.cbegin(); it != state.owners.cend(); ++it)
        if (it.key() == before || it.key().startsWith(before + "/"))
            next.owners[after + it.key().mid(before.size())] = it.value();
    if (next.owners.size() > 100000) return "改动文件超过 Changelist 的 100000 文件上限。";
    return next.owners == state.owners ? loadError : write(std::move(next));
}
