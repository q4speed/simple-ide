// SPDX-License-Identifier: GPL-3.0-only
#include "documentservice.h"
#include <algorithm>
#include <filesystem>
#include <vector>

namespace {
namespace fs = std::filesystem;

// Walk the disk, including hidden entries and empty directories. Never descend through links.
bool copyTree(const fs::path &source, const fs::path &destination, const std::atomic_bool *cancel,
              QByteArray &fingerprint) {
    // Stable across renames and restores, independent of directory enumeration order.
    QCryptographicHash digest(QCryptographicHash::Sha256);
    std::vector<std::pair<fs::path, fs::path>> pending{{source, destination}};
    while (!pending.empty()) {
        if (cancel && cancel->load()) return false;
        auto [from, to] = std::move(pending.back());
        pending.pop_back();
        const auto type = fs::symlink_status(from);
        digest.addData(QFileInfo(from.lexically_relative(source)).filePath().toUtf8());
        digest.addData(QByteArrayView("\0", 1));
        if (fs::is_symlink(type)) {
            fs::copy_symlink(from, to);
            digest.addData(QByteArrayView("L"));
            digest.addData(QFileInfo(fs::read_symlink(to)).filePath().toUtf8());
            digest.addData(QByteArrayView("\0", 1));
        } else if (fs::is_directory(type)) {
#ifdef Q_OS_WIN
            if (QFileInfo(from).isJunction())
                throw fs::filesystem_error("junction", from, std::make_error_code(std::errc::not_supported));
#endif
            digest.addData(QByteArrayView("D"));
            fs::create_directory(to, from);
#ifndef Q_OS_WIN
            // Read-only source directories still need to be populated in the copy.
            fs::permissions(to, fs::perms::owner_all, fs::perm_options::add);
#endif
            const auto start = pending.size();
            for (const auto &child : fs::directory_iterator(from)) {
                if (cancel && cancel->load()) return false;
                pending.emplace_back(child.path(), to / child.path().filename());
            }
            std::sort(pending.begin() + start, pending.end());
        } else if (fs::is_regular_file(type)) {
            fs::copy_file(from, to);
            QFile file(to);
            QCryptographicHash content(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !content.addData(&file))
                throw fs::filesystem_error("read copy", from, std::make_error_code(std::errc::io_error));
            digest.addData(QByteArrayView("F"));
            digest.addData(content.result());
        } else {
            throw fs::filesystem_error("special file", from, std::make_error_code(std::errc::not_supported));
        }
    }
    fingerprint = digest.result();
    return !cancel || !cancel->load();
}

QString availableName(const QDir &dir, const QFileInfo &source) {
    QString name = source.fileName();
    const QString suffix = source.isFile() && !source.completeBaseName().isEmpty() && !source.suffix().isEmpty()
                               ? "." + source.suffix() : QString{};
    const auto stem = name.chopped(suffix.size());
    int number = 1;
    while (dir.exists(name) || QFileInfo(dir.filePath(name)).isSymLink()) {
        name = stem + (number == 1 ? QString(" 副本") : QString(" 副本 %1").arg(number)) + suffix;
        ++number;
    }
    return name;
}
} // namespace

documents::CopyResult documents::copyPaths(const QString &root, const QStringList &sources,
                                            const QString &folder, const std::atomic_bool *cancel, bool keepBoth) {
    const auto base = QDir(root).canonicalPath();
    if (root.isEmpty() || base.isEmpty() || folder != QDir::fromNativeSeparators(folder) ||
        QDir::isAbsolutePath(folder) ||
        folder.split('/').contains("..") || folder.split('/').contains(".git", Qt::CaseInsensitive))
        return {{}, "目标目录无效。"};
    const QDir target(folder.isEmpty() ? base : QDir(base).filePath(folder));
    if (!target.exists() || target.canonicalPath() != target.absolutePath())
        return {{}, "目标目录不存在或经过符号链接。"};

    QList<QFileInfo> files;
    for (const auto &path : sources) {
        const QFileInfo source(path);
        if (!source.isAbsolute() || source.fileName().isEmpty() || source.fileName() == "." ||
            source.fileName() == ".." || (!source.exists() && !source.isSymLink()))
            return {{}, "复制来源无效或已被移动。\n" + path};
        if (source.isDir() && !source.isSymLink()) {
            // Compare directory identities as well as paths on case-insensitive filesystems.
            QDir ancestor(target);
            do {
                std::error_code error;
                if (fs::equivalent(source.filesystemFilePath(), ancestor.filesystemPath(), error))
                    return {{}, "不能把文件夹粘贴到自身或其子目录中。\n" + source.fileName()};
                if (error) return {{}, "无法检查目标目录。"};
            } while (ancestor.cdUp());
        }
        files.append(source);
    }

    CopyResult result;
    for (const auto &source : files) {
        // Publish only completed trees. A failed copy cleans up its own staging directory.
        QTemporaryDir stage(target.filePath(".simple-ide-copy-XXXXXX"));
        if (!stage.isValid()) {
            result.error = "无法在目标目录中创建副本，请检查写入权限。";
            break;
        }
        const auto temp = stage.filePath("item");
        QByteArray fingerprint;
        try {
            if (!copyTree(source.filesystemFilePath(), QFileInfo(temp).filesystemFilePath(), cancel, fingerprint)) {
                result.error = "已取消复制。";
                break;
            }
        } catch (const fs::filesystem_error &error) {
            result.error = "复制失败，请检查权限、磁盘空间或文件类型。\n" + QFileInfo(error.path1()).filePath();
            break;
        }
        const auto dest = target.filePath(keepBoth ? availableName(target, source) : source.fileName());
        if (QFileInfo::exists(dest) || QFileInfo(dest).isSymLink() || !QDir().rename(temp, dest)) {
            result.error = "无法创建副本，未覆盖已有文件。\n" + dest;
            break;
        }
        result.copied << QDir(base).relativeFilePath(dest);
        result.fingerprints.insert(result.copied.last(), fingerprint);
    }
    return result;
}
