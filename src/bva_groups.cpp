#include "satsolv/bva.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Group = std::vector<int>;
using Id = std::size_t;
using List = std::vector<Id>;
constexpr std::size_t max_group = 4;
constexpr std::size_t max_clause = 8;
constexpr std::size_t max_side = 64;
constexpr std::size_t max_edges = 2000000;

struct Graph {
    std::map<Group, Id> ids;
    std::vector<Group> groups;
    std::vector<List> adjacent;
    std::map<Group, List> sources;
    std::size_t edges = 0;
    Id intern(const Group& group) {
        const auto [it, fresh] = ids.emplace(group, groups.size());
        if (fresh) { groups.push_back(group); adjacent.emplace_back(); }
        return it->second;
    }
    void edge(const Group& a, const Group& b) {
        const Id i = intern(a), j = intern(b);
        adjacent[i].push_back(j); adjacent[j].push_back(i);
        edges += 2;
    }
};

struct Budget {
    std::uint64_t& used;
    std::uint64_t limit;
    const std::function<bool()>& stop;
    bool charge() {
        if (used >= limit) return false;
        ++used;
        return (used & 1023U) != 0U || !stop();
    }
};

struct Rectangle {
    List left, right, removed;
    std::uint64_t saved = 0;
    std::uint64_t clause_gain = 0;
};

bool normal(const Group& input, Group& output) {
    output = input;
    std::sort(output.begin(), output.end());
    if (std::adjacent_find(output.begin(), output.end()) != output.end()) return false;
    for (int lit : output)
        if (std::binary_search(output.begin(), output.end(), -lit)) return false;
    return true;
}

bool build(const Formula& formula, Graph& graph, Budget& budget) {
    for (Id id = 0; id < formula.clauses.size(); ++id) {
        if (!budget.charge()) return false;
        const auto& c = formula.clauses[id];
        if (c.size() < 2 || c.size() > max_clause) continue;
        Group sorted;
        if (!normal(c, sorted)) continue;
        graph.sources[sorted].push_back(id);
        const auto mask_end = 1U << static_cast<unsigned>(sorted.size());
        // Require bit zero on one side to visit each unordered partition once.
        for (unsigned mask = 1; mask + 1 < mask_end; mask += 2) {
            if (!budget.charge()) return false;
            const auto count = static_cast<std::size_t>(std::popcount(mask));
            if (count > max_group || sorted.size() - count > max_group) continue;
            if (graph.edges >= max_edges) return false;
            Group left, right;
            for (std::size_t k = 0; k < sorted.size(); ++k)
                ((mask & (1U << static_cast<unsigned>(k))) ? left : right).push_back(sorted[k]);
            graph.edge(left, right);
        }
    }
    for (auto& neighbors : graph.adjacent) {
        if (!budget.charge()) return false;
        std::sort(neighbors.begin(), neighbors.end());
        neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
    }
    return true;
}

// Reconstruct the exact source clauses. Edge evidence is not trusted by
// itself: every Cartesian-product pair is checked against the CNF index.
bool evaluate(const Graph& graph, const Formula& formula, Rectangle& r, Budget& budget) {
    List removed;
    for (Id a : r.left) for (Id b : r.right) {
        if (!budget.charge()) return false;
        Group clause;
        const auto& x = graph.groups[a]; const auto& y = graph.groups[b];
        std::merge(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(clause));
        const auto it = graph.sources.find(clause);
        if (it == graph.sources.end()) throw std::logic_error("incomplete factor rectangle");
        for (Id source : it->second) {
            if (!budget.charge()) return false;
            removed.push_back(source);
        }
    }
    std::sort(removed.begin(), removed.end());
    removed.erase(std::unique(removed.begin(), removed.end()), removed.end());
    const auto added = r.left.size() + r.right.size();
    if (removed.size() < added) return true;
    std::uint64_t old_lits = 0, new_lits = 0;
    for (Id id : removed) old_lits += formula.clauses[id].size();
    for (Id id : r.left) new_lits += graph.groups[id].size() + 1;
    for (Id id : r.right) new_lits += graph.groups[id].size() + 1;
    if (old_lits <= new_lits) return true;
    r.saved = old_lits - new_lits;
    r.clause_gain = removed.size() - added;
    r.removed = std::move(removed);
    return true;
}

Rectangle discover(const Graph& graph, const Formula& formula, Budget& budget) {
    const auto n = graph.groups.size();
    List seeds;
    for (Id i = 0; i < n; ++i) if (graph.adjacent[i].size() >= 2) seeds.push_back(i);
    std::sort(seeds.begin(), seeds.end(), [&](Id a, Id b) {
        if (graph.adjacent[a].size() != graph.adjacent[b].size())
            return graph.adjacent[a].size() > graph.adjacent[b].size();
        return graph.groups[a] < graph.groups[b];
    });
    std::vector<std::uint32_t> common(n, 0);
    List touched;
    Rectangle best;
    for (Id a : seeds) {
        if (!budget.charge()) break;
        bool complete = true;
        touched.clear();
        // Sparse two-hop overlap counts, without materializing all group pairs.
        for (Id tail : graph.adjacent[a]) {
            for (Id b : graph.adjacent[tail]) {
                if (!budget.charge()) { complete = false; break; }
                if (b == a || graph.adjacent[b].size() < 2) continue;
                if (common[b]++ == 0) touched.push_back(b);
            }
            if (!complete) break;
        }
        if (!complete) break;
        std::sort(touched.begin(), touched.end(), [&](Id x, Id y) {
            if (common[x] != common[y]) return common[x] > common[y];
            if (graph.groups[x].size() != graph.groups[y].size())
                return graph.groups[x].size() > graph.groups[y].size();
            return graph.groups[x] < graph.groups[y];
        });
        // Limit proposal count per seed, not correctness of any proposal.
        std::size_t proposals = 0;
        for (Id b : touched) {
            if (common[b] < 2 || proposals++ >= 8) break;
            Rectangle r;
            r.left = {a,b};
            const auto& x = graph.adjacent[a]; const auto& y = graph.adjacent[b];
            std::size_t i = 0, j = 0;
            while (i < x.size() && j < y.size() && r.right.size() < max_side) {
                if (!budget.charge()) { complete = false; break; }
                if (x[i] < y[j]) ++i;
                else if (y[j] < x[i]) ++j;
                else { r.right.push_back(x[i]); ++i; ++j; }
            }
            if (!complete) break;
            if (r.right.size() < 2) continue;
            // Expand the opposite side by exact intersection membership.
            for (Id candidate : graph.adjacent[r.right.front()]) {
                if (r.left.size() >= max_side) break;
                if (!budget.charge()) { complete = false; break; }
                if (candidate == a || candidate == b) continue;
                bool all = true;
                for (Id tail : r.right) {
                    if (!budget.charge()) { complete = false; all = false; break; }
                    const auto& list = graph.adjacent[tail];
                    if (!std::binary_search(list.begin(), list.end(), candidate)) { all = false; break; }
                }
                if (!complete) break;
                if (all) r.left.push_back(candidate);
            }
            if (!complete) break;
            if (!evaluate(graph, formula, r, budget)) { complete = false; break; }
            if (r.saved > best.saved ||
                (r.saved == best.saved && r.clause_gain > best.clause_gain))
                best = std::move(r);
        }
        for (Id b : touched) common[b] = 0;
        if (!complete) break;
    }
    return best;
}
} // namespace

BvaResult factor_general_bva(
    const Formula& input, std::uint64_t budget, std::uint64_t max_variables,
    const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted) {
    BvaResult result;
    if (input.variables < 0 || input.variables >= std::numeric_limits<int>::max()/2 ||
        input.clauses.size() > 300000 || budget == 0 || max_variables == 0 || interrupted())
        return result;
    for (const auto& c : input.clauses) for (int lit : c) {
        const auto magnitude = lit < 0 ? -static_cast<std::int64_t>(lit) : lit;
        if (magnitude == 0 || magnitude > input.variables) throw std::invalid_argument("invalid group BVA literal");
    }
    Formula working = input;
    Budget work{result.work, budget, interrupted};
    const auto maximum = std::min<std::uint64_t>(max_variables, 128);
    for (std::uint64_t round = 0; round < maximum; ++round) {
        if (interrupted() || result.work >= budget || working.variables >= std::numeric_limits<int>::max()/2-1) break;
        Graph graph;
        if (!build(working, graph, work)) break;
        const auto best = discover(graph, working, work);
        if (best.saved == 0 || interrupted()) break;
        const int fresh = working.variables + 1;
        std::vector<Group> additions;
        additions.reserve(best.left.size()+best.right.size());
        for (Id id : best.left) {
            Group c{fresh};
            c.insert(c.end(), graph.groups[id].begin(), graph.groups[id].end());
            additions.push_back(std::move(c));
        }
        for (Id id : best.right) {
            Group c{-fresh};
            c.insert(c.end(), graph.groups[id].begin(), graph.groups[id].end());
            additions.push_back(std::move(c));
        }
        Formula next{fresh, {}};
        next.clauses.reserve(working.clauses.size()-best.removed.size()+additions.size());
        if (interrupted()) break;
        // Atomic cancellation boundary. RAT additions precede the rewrite.
        // Old clauses remain in the external checker database.
        for (const auto& c : additions) emit(c);
        std::size_t removed_pos = 0;
        for (Id id = 0; id < working.clauses.size(); ++id) {
            if (removed_pos < best.removed.size() && best.removed[removed_pos] == id) { ++removed_pos; continue; }
            next.clauses.push_back(std::move(working.clauses[id]));
        }
        for (auto& c : additions) next.clauses.push_back(std::move(c));
        working = std::move(next);
        result.applied = true;
        ++result.variables_added;
        result.clauses_removed += best.removed.size();
        result.literals_saved += best.saved;
    }
    if (result.applied) result.formula = std::move(working);
    return result;
}
} // namespace satsolv
