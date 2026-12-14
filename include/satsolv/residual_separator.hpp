#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>
namespace satsolv {
// Incidence graph: variable nodes 0..variables-1, clause nodes thereafter.
// A variable weight of one is used only for nodes with residual incidences.
// Preconditions: simple, undirected graph; caller bounds nodes/edges.
inline int residual_separator(const std::vector<std::vector<int>>& graph, int variables,
                              int minimum_component = 32) {
    const int n = static_cast<int>(graph.size());
    std::vector<int> disc(graph.size(), -1), low(graph.size()), parent(graph.size(), -1),
        mass(graph.size()), detached(graph.size()), largest(graph.size()), stack, members;
    std::vector<std::size_t> cursor(graph.size());
    int clock = 0, best = -1, best_gain = 0;
    for (int root = 0; root < n; ++root) {
        if (disc[root] >= 0 || graph[root].empty()) continue;
        stack.clear(); members.clear();
        stack.push_back(root); members.push_back(root);
        disc[root] = low[root] = clock++; mass[root] = root < variables ? 1 : 0;
        while (!stack.empty()) {
            const int v = stack.back();
            if (cursor[v] < graph[v].size()) {
                const int w = graph[v][cursor[v]++];
                if (disc[w] < 0) {
                    parent[w] = v; disc[w] = low[w] = clock++;
                    mass[w] = w < variables ? 1 : 0;
                    stack.push_back(w); members.push_back(w);
                } else if (w != parent[v]) low[v] = std::min(low[v], disc[w]);
                continue;
            }
            stack.pop_back();
            const int p = parent[v];
            if (p < 0) continue;
            mass[p] += mass[v]; low[p] = std::min(low[p], low[v]);
            if (low[v] >= disc[p]) {
                detached[p] += mass[v]; largest[p] = std::max(largest[p], mass[v]);
            }
        }
        const int total = mass[root];
        if (total < minimum_component) continue;
        for (const int v : members) {
            if (v >= variables) continue;
            const int max_part = std::max(largest[v], total - 1 - detached[v]);
            const int gain = total - 1 - max_part;
            if (gain < (total + 3) / 4) continue;
            if (gain > best_gain || (gain == best_gain && (best < 0 || v < best))) {
                best_gain = gain; best = v;
            }
        }
    }
    return best;
}
} // namespace satsolv
