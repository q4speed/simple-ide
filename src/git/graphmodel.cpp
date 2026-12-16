// SPDX-License-Identifier: GPL-3.0-only
#include "graphmodel.h"
namespace gitgraph {
Graph build(const QList<gitlog::Commit> &commits, const QSet<QString> &visible,
            processes::Cancellation cancel) {
    Graph graph;
    QHash<QString, QStringList> parents;
    for (const auto &c : commits)
        parents[c.oid] = c.parents.split(' ', Qt::SkipEmptyParts);
    struct Lane {
        QString oid;
        int color;
    };
    QList<Lane> lanes;
    int nextColor = 0;
    for (const auto &commit : commits) {
        if (cancel && cancel->load())
            return {};
        if (!visible.contains(commit.oid))
            continue;
        QStringList projected;
        QSet<QString> visited;
        auto pending = parents.value(commit.oid);
        while (!pending.isEmpty()) {
            if (cancel && cancel->load())
                return {};
            const auto oid = pending.takeFirst();
            if (visited.contains(oid))
                continue;
            visited.insert(oid);
            if (visible.contains(oid) || !parents.contains(oid))
                projected << oid;
            else
                pending.append(parents.value(oid));
        }
        projected.removeDuplicates();
        const auto prior = lanes;
        int node = -1;
        for (int i = 0; i < lanes.size(); ++i)
            if (lanes[i].oid == commit.oid)
                node = i;
        if (node < 0) {
            node = lanes.size();
            lanes.append({commit.oid, nextColor++});
        }
        Row row;
        row.lane = node;
        row.color = lanes[node].color;
        for (int i = 0; i < prior.size(); ++i)
            row.above.append({i, i, prior[i].color});
        lanes.removeAt(node);
        int insertion = qMin(node, int(lanes.size()));
        for (int p = 0; p < projected.size(); ++p) {
            const auto &oid = projected[p];
            bool exists = false;
            for (const auto &lane : lanes)
                exists |= lane.oid == oid;
            if (!exists)
                lanes.insert(insertion++, {oid, p == 0 ? row.color : nextColor++});
        }
        QHash<QString, int> positions;
        for (int j = 0; j < lanes.size(); ++j)
            positions.insert(lanes[j].oid, j);
        for (int i = 0; i < prior.size(); ++i) {
            if (prior[i].oid != commit.oid)
                row.below.append({i, positions.value(prior[i].oid), prior[i].color});
        }
        for (const auto &oid : projected) {
            const int j = positions.value(oid);
            row.below.append({node, j, lanes[j].color});
        }
        graph.lanes = qMax(graph.lanes, qMax(int(prior.size()), qMax(node + 1, int(lanes.size()))));
        graph.rows.insert(commit.oid, std::move(row));
    }
    return graph;
}
} // namespace gitgraph
