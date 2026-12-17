// SPDX-License-Identifier: GPL-3.0-only
#include "launchtypes.h"
namespace launches {
namespace {
struct Reader {
    const QString &text;
    processes::Cancellation cancel;
    int offset = 0, line = 0;
    bool valid = true;
    Discovery result;
    QString file;
    void space() {
        while (offset < text.size() && text[offset].isSpace()) {
            if (text[offset] == '\n')
                ++line;
            ++offset;
        }
    }
    bool take(QChar c) {
        space();
        if (offset < text.size() && text[offset] == c) {
            ++offset;
            return true;
        }
        valid = false;
        return false;
    }
    QString string() {
        space();
        int start = offset;
        if (!take('"'))
            return {};
        while (offset < text.size()) {
            auto c = text[offset++];
            if (c == '\\') {
                ++offset;
                continue;
            }
            if (c == '"') {
                auto array =
                    QJsonDocument::fromJson(("[" + text.mid(start, offset - start) + "]").toUtf8()).array();
                return array.first().toString();
            }
        }
        valid = false;
        return {};
    }
    void value(int depth, bool root = false, bool scripts = false) {
        if (!valid || depth > 64 || (cancel && cancel->load())) {
            valid = false;
            return;
        }
        space();
        if (offset >= text.size()) {
            valid = false;
            return;
        }
        auto c = text[offset];
        if (c == '{') {
            take('{');
            space();
            if (text[offset] == '}') {
                ++offset;
                return;
            }
            QSet<QString> keys;
            while (valid && offset < text.size()) {
                space();
                int start = offset, keyLine = line;
                auto key = string();
                int end = offset;
                if (keys.contains(key)) {
                    valid = false;
                    break;
                }
                keys.insert(key);
                if (!take(':'))
                    break;
                space();
                if (scripts && text[offset] == '"') {
                    auto body = string();
                    Q_UNUSED(body);
                    if (result.entries.size() >= 2000) {
                        valid = false;
                        break;
                    }
                    result.entries << Entry{file + ":" + key,
                                            key,
                                            "builtin.npm",
                                            file,
                                            start,
                                            end,
                                            keyLine,
                                            {{"packageJson", file}, {"script", key}},
                                            true};
                } else
                    value(depth + 1, false, root && key == "scripts" && text[offset] == '{');
                space();
                if (offset < text.size() && text[offset] == '}') {
                    ++offset;
                    break;
                }
                if (!take(','))
                    break;
            }
        } else if (c == '[') {
            take('[');
            space();
            if (text[offset] == ']') {
                ++offset;
                return;
            }
            while (valid && offset < text.size()) {
                value(depth + 1);
                space();
                if (text[offset] == ']') {
                    ++offset;
                    break;
                }
                if (!take(','))
                    break;
            }
        } else if (c == '"')
            string();
        else
            while (offset < text.size() && !QString(",]} \t\r\n").contains(text[offset]))
                ++offset;
    }
};
} // namespace
Discovery npmEntries(const QString &file, const QString &text, processes::Cancellation cancel) {
    if (QFileInfo(file).fileName() != "package.json")
        return {};
    if (text.size() > 1024 * 1024)
        return {{}, "package.json 超过入口识别上限（1 Mi 字符）。"};
    QJsonParseError error;
    auto json = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !json.isObject())
        return {{}, "package.json JSON 尚不完整，已暂时隐藏运行入口。"};
    Reader reader{text, cancel};
    reader.file = file;
    reader.value(0, true);
    if (!reader.valid)
        return {{}, "重复属性、过深结构或过多脚本，无法可靠定位运行入口。"};
    return reader.result;
}
} // namespace launches
