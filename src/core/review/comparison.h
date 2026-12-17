// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <memory>
struct Hunk {
    int line, count;
    QStringList old;
    int oldLine = 0;
};
struct ReviewResult {
    QList<Hunk> hunks;
    QString error;
    bool canceled = false;
};
ReviewResult compareDetailed(const QString &, const QString &, std::shared_ptr<std::atomic_bool> cancel = {});
QList<Hunk> compareText(const QString &before, const QString &after);
