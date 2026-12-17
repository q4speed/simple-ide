// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "logmodel.h"
namespace gitgraph {
struct Edge {
    int from, to, color;
};
struct Row {
    int lane = 0, color = 0;
    QList<Edge> above, below;
};
struct Graph {
    QHash<QString, Row> rows;
    int lanes = 1;
};
// Visible commits retain links through hidden ancestors within the loaded history.
Graph build(const QList<gitlog::Commit> &, const QSet<QString> &visible, processes::Cancellation = {});
} // namespace gitgraph
