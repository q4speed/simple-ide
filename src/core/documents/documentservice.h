// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace documents {
struct Format {
    bool utf8 = true, bom = false, crlf = false;
};
struct Decoded {
    QString text;
    Format format;
};
Decoded decode(const QByteArray &);
QByteArray encode(QString, const Format &);
struct DiskVersion {
    bool exists = false;
    QByteArray bytes;
    QString error;
};
DiskVersion read(const QString &, qint64 limit = 16 * 1024 * 1024);
enum class WriteStatus { Saved, Changed, Failed };
struct WriteResult {
    WriteStatus status = WriteStatus::Failed;
    QString error;
};
WriteResult write(const QString &, const QByteArray &, const DiskVersion &expected);
} // namespace documents

namespace documents {
struct RenameResult {
    QString path, error;
    bool changed = false;
};
QString renamedPath(const QString &path, const QString &before, const QString &after);
struct MoveResult {
    QMap<QString, QString> moved;
    QString error;
};
MoveResult moveFiles(const QString &root, const QStringList &files, const QString &folder);
MoveResult relocateFiles(const QString &root, const QMap<QString, QString> &paths);
struct CopyResult {
    QStringList copied;
    QString error;
    QMap<QString, QByteArray> fingerprints{};
};
// Sources are absolute clipboard paths, the destination is relative to the project.
CopyResult copyPaths(const QString &root, const QStringList &sources, const QString &folder,
                     const std::atomic_bool *cancel = nullptr, bool keepBoth = true);
QString trashItem(const QString &root, const QString &relative);
RenameResult renamePath(const QString &root, const QString &relative, const QString &name);
} // namespace documents
