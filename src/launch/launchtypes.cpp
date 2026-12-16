// SPDX-License-Identifier: GPL-3.0-only
#include "launchtypes.h"
namespace launches {
QJsonObject encode(const Config &c) {
    return {{"id", c.id},
            {"name", c.name},
            {"type", c.type},
            {"cwd", c.cwd},
            {"arguments", QJsonArray::fromStringList(c.arguments)},
            {"environment", c.environment},
            {"options", c.options},
            {"allowMultiple", c.multiple}};
}
Config decode(const QJsonObject &o) {
    Config c;
    c.id = o["id"].toString();
    c.name = o["name"].toString();
    c.type = o["type"].toString();
    c.cwd = o["cwd"].toString();
    for (auto v : o["arguments"].toArray())
        c.arguments << v.toString();
    c.environment = o["environment"].toObject();
    c.options = o["options"].toObject();
    c.multiple = o["allowMultiple"].toBool();
    return c;
}
QString projectPath(const QString &root, const QString &value) {
    return QDir::cleanPath(QDir::isAbsolutePath(value) ? value : QDir(root).absoluteFilePath(value));
}
static bool pathField(const Config &config, const Field &field) {
    if (config.type == "builtin.python" && field.key == "target")
        return config.options["targetKind"].toString("script") == "script";
    return field.kind == "file" || field.kind == "directory";
}

Config Registry::entryConfig(const QString &root, const Entry &entry) const {
    Config c;
    c.id = "entry:" + QString(QCryptographicHash::hash((entry.type + entry.file + entry.id).toUtf8(),
                                                       QCryptographicHash::Sha256)
                                  .toHex());
    c.name = entry.name;
    c.type = entry.type;
    c.options = entry.options;
    for (const auto &field : type(c.type).fields) {
        if (!pathField(c, field))
            continue;
        const auto value = c.options.value(field.key).toString();
        if (!QDir::isAbsolutePath(value))
            continue;
        const auto relative = QDir(root).relativeFilePath(value);
        if (relative != ".." && !relative.startsWith("../") && !QDir::isAbsolutePath(relative))
            c.options[field.key] = relative;
    }
    return c;
}

bool Registry::matchesEntry(const QString &root, const Config &saved, const Config &source) const {
    if (saved.type != source.type)
        return false;
    if (source.type == "builtin.python" || source.type == "builtin.shell") {
        auto key = source.type == "builtin.python" ? QString("target") : QString("script");
        if (source.type == "builtin.python" && saved.options["targetKind"].toString("script") != "script")
            return false;
        return launches::projectPath(root, saved.options[key].toString()) ==
               launches::projectPath(root, source.options[key].toString());
    }
    for (auto it = source.options.begin(); it != source.options.end(); ++it) {
        auto value = saved.options.value(it.key());
        QString kind;
        for (const auto &field : type(source.type).fields)
            if (field.key == it.key()) {
                kind = field.kind;
                if (value.isUndefined())
                    value = field.initial;
                break;
            }
        if (kind == "file" || kind == "directory") {
            if (launches::projectPath(root, value.toString()) !=
                launches::projectPath(root, it.value().toString()))
                return false;
        } else if (value != it.value())
            return false;
    }
    return true;
}

bool Registry::renamePaths(Config &config, const QString &root, const QString &before,
                           const QString &after) const {
    bool changed = false;
    auto rewrite = [&](QString value) {
        if (value.isEmpty())
            return value;
        const auto absolute = projectPath(root, value);
        if (absolute != before && !absolute.startsWith(before + "/"))
            return value;
        changed = true;
        auto next = after + absolute.mid(before.size());
        return QDir::isAbsolutePath(value) ? next : QDir(root).relativeFilePath(next);
    };
    config.cwd = rewrite(config.cwd);
    for (const auto &field : type(config.type).fields) {
        if (!pathField(config, field))
            continue;
        auto value = config.options.value(field.key).toString();
        if ((field.key == "interpreter" || field.key == "adapter") && !value.contains('/') &&
            !value.contains('\\'))
            continue;
        auto next = rewrite(value);
        if (value != next) {
            config.options[field.key] = next;
            if ((config.id.startsWith("entry:") || config.id.startsWith("current-file:")) &&
                config.name == QFileInfo(value).fileName())
                config.name = QFileInfo(next).fileName();
        }
    }
    return changed;
}
} // namespace launches
