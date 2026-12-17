// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <optional>

struct SavedDraft {
    QByteArray base;
    QString text;
};
inline QString draftFile(const QString &root, const QString &path) {
    auto dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/drafts";
    QDir().mkpath(dir);
    auto id = QCryptographicHash::hash((root + "/" + path).toUtf8(), QCryptographicHash::Sha256);
    return dir + "/" + id.toHex();
}
inline std::optional<SavedDraft> restoreDraft(const QString &filename) {
    QFile f(filename);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QDataStream in(&f);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 format = 0;
    SavedDraft draft;
    in >> format;
    if (format != 1)
        return {};
    in >> draft.base >> draft.text;
    if (in.status() != QDataStream::Ok)
        return {};
    return draft;
}
inline bool storeDraft(const QString &filename, const SavedDraft &draft) {
    QSaveFile f(filename);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    QDataStream out(&f);
    out.setVersion(QDataStream::Qt_6_0);
    out << quint32(1) << draft.base << draft.text;
    return out.status() == QDataStream::Ok && f.commit();
}
