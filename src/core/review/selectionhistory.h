// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gitprocess.h"

namespace selectionhistory {
struct Query {
    QString root, path, head, text;
    int first, last; // Inclusive, zero-based editor lines
};
struct Entry {
    QString oid, author, date, subject, patch;
};
struct Page {
    QList<Entry> entries;
    QString error;
    bool more = false;
};
Page read(const Query &, int offset, processes::Cancellation = {});
} // namespace selectionhistory
