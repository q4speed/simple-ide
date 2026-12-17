// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"
namespace launches {
struct Field {
    QString key, label, kind, help;
    QJsonValue initial;
    QStringList choices;
    bool required = false;
};
struct Type {
    QString id, title;
    QList<Field> fields;
    bool debug = false;
    QStringList filenames;
    QString directory, program, entry;
    bool external = false;
};
struct Config {
    QString id, name, type, cwd;
    QStringList arguments;
    QJsonObject environment, options;
    bool multiple = false, shared = false;
};
struct Plan {
    QString program, cwd, adapterId, error;
    QString debugTransport = "stdio";
    QStringList arguments;
    QProcessEnvironment environment;
    QJsonObject debugArguments;
    bool debug = false;
};
enum class EntryAction { Run, Debug, Save };
struct Entry {
    QString id, name, type, file;
    int start = 0, end = 0, line = 0;
    QJsonObject options;
    bool debug = false;
    QString debugHelp = "使用此启动类型配置的调试适配器。";
};
struct Discovery {
    QList<Entry> entries;
    QString error;
};
QJsonObject encode(const Config &);
Config decode(const QJsonObject &);
QString projectPath(const QString &root, const QString &value);
Config currentFileConfig(const QString &file, const QString &firstLine);
class Registry {
    QList<Type> registered;
    QStringList errors_;

  public:
    explicit Registry(const QStringList &directories = {});
    QList<Type> types() const { return registered; }
    Type type(const QString &) const;
    QStringList errors() const { return errors_; }
    void retainDirectories(const QStringList &);
    bool recognizes(const QString &, const QString &text = {}) const;
    QStringList choices(const Config &, const QString &root, const QString &key, QString &error,
                        processes::Cancellation = {}) const;
    Discovery discover(const QString &file, const QString &text, processes::Cancellation = {}) const;
    Config entryConfig(const QString &root, const Entry &entry) const;
    bool matchesEntry(const QString &root, const Config &saved, const Config &entry) const;
    bool renamePaths(Config &, const QString &root, const QString &before, const QString &after) const;
    Plan resolve(const QString &root, const Config &, bool debug, processes::Cancellation = {}) const;
};
struct ScriptHeader {
    QString type;
    QStringList command;
    QString error;
};
ScriptHeader scriptHeader(const QString &file, const QString &text);
Discovery scriptEntries(const QString &file, const QString &text, processes::Cancellation = {});
Discovery npmEntries(const QString &file, const QString &text, processes::Cancellation = {});
} // namespace launches
