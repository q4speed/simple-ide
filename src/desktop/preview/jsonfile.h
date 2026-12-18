// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "jsondocument.h"
#include <QFile>
#include <QFileInfo>

namespace previews {
struct JsonFile {
    QString text, error;
};
inline JsonFile readJsonFile(const QString &path) {
    QFile input(path);
    if (!QFileInfo(path).isFile() || !input.open(QIODevice::ReadOnly)) return {{}, "无法读取文件"};
    auto bytes = input.read(jsonview::maxBytes + 1);
    if (bytes.size() > jsonview::maxBytes) return {{}, "文件超过 4 MiB"};
    if (input.error() != QFile::NoError || !bytes.isValidUtf8()) return {{}, "需要 UTF-8 文本文件"};
    return {QString::fromUtf8(bytes), {}};
}
} // namespace previews
