// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace extensionstate {
inline QString key(const QString &kind) { return "extensions/disabled/" + kind; }
inline bool enabled(const QString &kind, const QString &identity) {
    return !QSettings().value(key(kind)).toStringList().contains(identity);
}
inline QStringList directories(const QString &kind) {
    auto result = QSettings().value(kind).toStringList();
    auto disabled = QSettings().value(key(kind)).toStringList();
    result.removeIf([&](const QString &path) { return disabled.contains(path); });
    return result;
}
inline void setEnabled(const QString &kind, const QString &identity, bool on) {
    auto disabled = QSettings().value(key(kind)).toStringList();
    disabled.removeAll(identity);
    if (!on)
        disabled << identity;
    QSettings().setValue(key(kind), disabled);
}
} // namespace extensionstate
