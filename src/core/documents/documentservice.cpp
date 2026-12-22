// SPDX-License-Identifier: GPL-3.0-only
#include "documentservice.h"
namespace documents {
Decoded decode(const QByteArray &bytes) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    Decoded value;
    value.text = decoder(bytes);
    value.format = {!decoder.hasError(), bytes.startsWith("\xef\xbb\xbf"), bytes.contains("\r\n")};
    value.text.replace("\r\n", "\n");
    return value;
}
QByteArray encode(QString text, const Format &format) {
    if (!format.utf8)
        return {};
    if (format.crlf)
        text.replace("\n", "\r\n");
    auto bytes = text.toUtf8();
    if (format.bom)
        bytes.prepend("\xef\xbb\xbf");
    return bytes;
}
DiskVersion read(const QString &path, qint64 limit) {
    DiskVersion value;
    QFileInfo info(path);
    value.exists = info.exists();
    if (!value.exists)
        return value;
    if (info.isSymLink() || !info.isFile()) {
        value.error = "不支持写入符号链接或非普通文件。";
        return value;
    }
    if (info.size() > limit) {
        value.error = "文件超过读取上限。";
        return value;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        value.error = file.errorString();
        return value;
    }
    auto expected = file.size();
    if (expected > limit) {
        value.error = "文件超过读取上限。";
        return value;
    }
    value.bytes = file.read(expected + 1);
    value.bytes.squeeze();
    if (file.error() != QFile::NoError || value.bytes.size() != expected || file.size() != expected)
        value.error = "文件读取失败或读取期间超过上限。";
    return value;
}
WriteResult write(const QString &path, const QByteArray &bytes, const DiskVersion &expected) {
    if (!expected.error.isEmpty())
        return {WriteStatus::Failed, expected.error};
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size())
        return {WriteStatus::Failed, output.errorString()};
    // Recheck after serialization and temporary-file writing, immediately before publishing.
    auto current = read(path, qMax<qint64>(16 * 1024 * 1024, expected.bytes.size()));
    if (!current.error.isEmpty())
        return {WriteStatus::Failed, current.error};
    if (current.exists != expected.exists || current.bytes != expected.bytes)
        return {WriteStatus::Changed, "磁盘再次变化，请重新核对后保存。"};
    if (!output.commit())
        return {WriteStatus::Failed, output.errorString()};
    return {WriteStatus::Saved, {}};
}
} // namespace documents

QString documents::trashItem(const QString &root, const QString &relative) {
    const auto base = QDir(root).canonicalPath();
    if (root.isEmpty() || base.isEmpty() || relative.isEmpty() || relative == "." || relative == ".." ||
        QDir::isAbsolutePath(relative) ||
        QDir::cleanPath(relative) != relative || relative.startsWith("../") ||
        relative.split('/').contains(".git", Qt::CaseInsensitive))
        return "无法删除此路径。";
    const QFileInfo file(QDir(base).filePath(relative));
    if ((!file.isFile() && !file.isDir()) || file.isSymLink() || file.canonicalFilePath() != file.absoluteFilePath())
        return "文件不存在、是符号链接，或不在当前项目中。";
    if (!QFile::moveToTrash(file.absoluteFilePath()))
        return "无法将文件移到系统回收站，未执行永久删除。";
    return {};
}

QString documents::renamedPath(const QString &path, const QString &before, const QString &after) {
    return path == before || path.startsWith(before + "/") ? after + path.mid(before.size()) : path;
}
documents::RenameResult documents::renamePath(const QString &root, const QString &relative,
                                              const QString &name) {
    auto failed = [&](QString error) { return RenameResult{relative, std::move(error), false}; };
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || QDir::cleanPath(relative) != relative ||
        relative == ".." || relative.startsWith("../") || relative == ".git" || relative.startsWith(".git/"))
        return failed("不能重命名项目根目录或此路径。");
    if (name.isEmpty() || name != name.trimmed() || name == "." || name == ".." || name.endsWith('.'))
        return failed("请输入有效名称，名称不能以空格或句点结尾。");
    for (auto c : name)
        if (c.unicode() < 32 || QString("/\\:*?\"<>|").contains(c))
            return failed("名称不能包含路径分隔符或 / \\ : * ? \" < > | 等字符。");
    const auto stem = name.section('.', 0, 0).toUpper();
    if (QStringList{"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
                    "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"}
            .contains(stem))
        return failed("此名称是系统保留名称，请选择其他名称。");
    QDir base(root);
    QFileInfo source(base.filePath(relative));
    const auto canonicalRoot = base.canonicalPath();
    const auto parent = source.absoluteDir().canonicalPath();
    if (canonicalRoot.isEmpty() || parent.isEmpty() ||
        (parent != canonicalRoot && !parent.startsWith(canonicalRoot + "/")) || !source.exists() ||
        source.isSymLink())
        return failed("文件不存在、是符号链接，或不在当前项目中。");
    auto destination = QDir(source.path()).filePath(name);
    auto resultPath = base.relativeFilePath(destination);
    if (name == source.fileName())
        return {relative, {}, false};
    const QFileInfo target(destination);
    const bool caseOnly = source.fileName().compare(name, Qt::CaseInsensitive) == 0;
    if (target.exists() || target.isSymLink()) {
        if (!caseOnly || target.canonicalFilePath() != source.canonicalFilePath())
            return failed("已经存在同名文件或文件夹，未覆盖任何内容。");
        const auto temporary = source.absoluteDir().filePath(
            ".simple-ide-rename-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (!QDir().rename(source.absoluteFilePath(), temporary))
            return failed("重命名失败，请检查目录权限。");
        if (!QDir().rename(temporary, destination)) {
            if (QDir().rename(temporary, source.absoluteFilePath()))
                return failed("重命名失败，已恢复原名称。");
            return {base.relativeFilePath(temporary), "无法恢复原名称，内容保留在：" + temporary, true};
        }
    } else if (!QDir().rename(source.absoluteFilePath(), destination))
        return failed("重命名失败，请检查目录权限、名称长度或文件是否被占用。");
    return {resultPath, {}, true};
}

documents::MoveResult documents::moveFiles(const QString &root, const QStringList &files, const QString &folder) {
    QMap<QString, QString> plan;
    for (const auto &path : files) {
        const auto name = QFileInfo(path).fileName();
        plan.insert(path, folder.isEmpty() ? name : folder + "/" + name);
    }
    return relocateFiles(root, plan);
}

documents::MoveResult documents::relocateFiles(const QString &root, const QMap<QString, QString> &paths) {
    const auto canonical = QDir(root).canonicalPath();
    QDir base(canonical);
    const auto valid = [](const QString &path) {
        return !path.isEmpty() && path != "." && path != ".." && !path.startsWith("../") &&
               QDir::isRelativePath(path) && QDir::cleanPath(path) == path &&
               !path.split('/').contains(".git", Qt::CaseInsensitive);
    };
    if (root.isEmpty() || canonical.isEmpty())
        return {{}, "项目目录无效。"};
    QMap<QString, QString> plan;
    QSet<QString> names;
    for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
        const auto &path = it.key();
        const auto &dest = it.value();
        const QFileInfo source(base.filePath(path));
        const QFileInfo existing(base.filePath(dest));
        const auto target = existing.absoluteDir();
        if (!valid(dest) || !target.exists() || target.canonicalPath() != target.absolutePath())
            return {{}, "目标目录不存在或经过符号链接。"};
        if (!valid(path) || (!source.isFile() && !source.isDir()) || source.isSymLink() ||
            source.canonicalFilePath() != source.absoluteFilePath())
            return {{}, "无法移动文件，请检查路径和符号链接。\n" + path};
        if (dest == path)
            continue;
        if (source.isDir()) {
            QDir ancestor(target);
            do {
                if (QFileInfo(ancestor.absolutePath()) == source)
                    return {{}, "不能将文件夹移动到自身或其子目录。\n" + path};
            } while (ancestor.cdUp());
        }
        if (names.contains(dest) || existing.exists() || existing.isSymLink())
            return {{}, "目标位置存在同名冲突，未移动任何文件。\n" + dest};
        names.insert(dest);
        plan.insert(path, dest);
    }

    MoveResult result;
    for (auto it = plan.cbegin(); it != plan.cend(); ++it) {
        if (base.rename(it.key(), it.value())) {
            result.moved.insert(it.key(), it.value());
            continue;
        }
        result.error = "移动失败，请检查目录权限和文件占用情况。\n" + it.key();
        // Only report paths that actually changed if a rollback also fails.
        for (const auto &from : result.moved.keys()) {
            const auto to = result.moved.value(from);
            if (base.rename(to, from))
                result.moved.remove(from);
            else
                result.error += "\n无法移回原位置，文件保留在 " + to;
        }
        break;
    }
    return result;
}
