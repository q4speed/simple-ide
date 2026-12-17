// SPDX-License-Identifier: GPL-3.0-only
#include "webaliases.h"
namespace navigation {
namespace {
QString withoutComments(QString text) {
    QChar quote;
    for (int i = 0; i < text.size(); ++i) {
        if (!quote.isNull()) {
            if (text[i] == '\\')
                ++i;
            else if (text[i] == quote)
                quote = {};
        } else if (text[i] == '\'' || text[i] == '"' || text[i] == '`')
            quote = text[i];
        else if (text.mid(i, 2) == "//") {
            while (i < text.size() && text[i] != '\n')
                text[i++] = ' ';
        } else if (text.mid(i, 2) == "/*") {
            text[i++] = ' ';
            text[i] = ' ';
            while (i + 1 < text.size() && text.mid(i + 1, 2) != "*/") {
                ++i;
                if (text[i] != '\n')
                    text[i] = ' ';
            }
            if (i + 2 < text.size()) {
                text[++i] = ' ';
                text[++i] = ' ';
            }
        }
    }
    return text;
}
QJsonObject parse(QString text, const QString &root) {
    text = withoutComments(text);
    auto block = QRegularExpression(R"(\balias\s*:\s*\{([^}]{0,65535})\})").match(text);
    if (!block.hasMatch())
        return {};
    // Supported: '@': path.resolve('./src'), '@': resolve(__dirname, 'src'), '@': './src'.
    QRegularExpression entry(
        R"re(["']([^"'\s]{1,64})["']\s*:\s*(?:(?:path\.)?resolve\(\s*(?:__dirname\s*,\s*)?["']([^"'\r\n]{1,512})["']\s*\)|["']([^"'\r\n]{1,512})["']))re");
    auto matches = entry.globalMatch(block.captured(1));
    QJsonObject paths;
    while (matches.hasNext() && paths.size() < 64) {
        auto match = matches.next();
        auto alias = match.captured(1), value = match.captured(2);
        if (value.isEmpty())
            value = match.captured(3);
        if (alias.contains('*') || value.contains('$') || value.contains('\\'))
            continue;
        auto target = QDir::cleanPath(QDir(root).absoluteFilePath(value));
        if (!QFileInfo(target).isDir())
            continue;
        while (alias.endsWith('/'))
            alias.chop(1);
        if (alias.isEmpty())
            continue;
        paths[alias] = QJsonArray{target};
        paths[alias + "/*"] = QJsonArray{target + "/*"};
    }
    return paths;
}
} // namespace
QStringList viteConfigurationFiles(const QString &root) {
    QStringList result;
    for (const auto &name : {"vite.config.ts", "vite.config.js", "vite.config.mts", "vite.config.mjs",
                             "vite.config.cts", "vite.config.cjs"})
        result << QDir(root).filePath(name);
    return result;
}
QJsonObject staticViteAliases(const QString &root) {
    struct Entry {
        QDateTime modified;
        qint64 size = 0;
        QJsonObject paths;
    };
    static QMutex mutex;
    static QHash<QString, Entry> cache;
    QMutexLocker lock(&mutex);
    for (const auto &path : viteConfigurationFiles(root)) {
        QFileInfo info(path);
        if (!info.isFile())
            continue;
        const auto key = info.absoluteFilePath();
        if (cache.contains(key) && cache[key].modified == info.lastModified() &&
            cache[key].size == info.size())
            return cache[key].paths;
        QFile file(key);
        QJsonObject paths;
        if (info.size() <= 256 * 1024 && file.open(QIODevice::ReadOnly))
            paths = parse(QString::fromUtf8(file.readAll()), root);
        if (cache.size() >= 8)
            cache.clear();
        cache[key] = {info.lastModified(), info.size(), paths};
        return paths;
    }
    return {};
}
} // namespace navigation
