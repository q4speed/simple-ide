// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QDirIterator>
#include <QFileInfo>
#ifdef Q_OS_MACOS
#include <QFile>
#include <sys/stat.h>
#endif

namespace projecttree {
inline bool hidden(const QFileInfo &info) {
    const auto name = info.fileName();
    if (name == ".gitkeep" || name == ".DS_Store" || name == ".git")
        return true;
    // Dot-prefixed project configuration is useful in an IDE. Respect explicit OS flags.
#ifdef Q_OS_MACOS
    if (name.startsWith('.')) {
        struct stat metadata {};
        return ::lstat(QFile::encodeName(info.filePath()).constData(), &metadata) == 0 &&
               (metadata.st_flags & UF_HIDDEN);
    }
#elif !defined(Q_OS_WIN)
    if (name.startsWith('.'))
        return false;
#endif
    return info.isHidden();
}

// Probe only the first visible entry of a lazily loaded directory, on the worker thread.
inline bool hasVisibleChildren(const QFileInfo &directory) {
    if (directory.isSymLink())
        return false;
    QDirIterator entries(directory.filePath(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    while (entries.hasNext())
        if (!hidden(entries.nextFileInfo()))
            return true;
    return false;
}
} // namespace projecttree
