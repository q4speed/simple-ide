// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "lspclient.h"
namespace navigation {
struct Profile {
    QString id, name, language, program;
    QStringList arguments;
    QJsonObject initialization, settings;
};
QList<Profile> builtinProfiles();
struct ServerField {
    QString key, label, placeholder, name;
};
struct ServerSettings {
    Profile profile;
    QList<ServerField> fields;
    QString help;
};
QList<ServerSettings> serverSettings(const QString &root);
QString interpreterKey(const QString &root);
Profile profile(QString path);
Server server(const Profile &, const QString &root);
struct LocalLink {
    int start = -1, end = -1;
    QList<Location> targets;
};
LocalLink localLink(QString file, QString line, int column, QString root);
} // namespace navigation
