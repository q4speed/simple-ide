// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "processrunner.h"

namespace gitblame {
struct Line {
    QString oid, author, date, summary;
};
struct Result {
    QList<Line> lines;
    QString error;
};
Result read(QString root, QString path, QString text, processes::Cancellation cancel = {});
} // namespace gitblame
