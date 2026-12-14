#include "satsolv/strengthen.hpp"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace satsolv {
namespace {
int variable(int lit) noexcept { return lit < 0 ? -lit : lit; }
std::size_t index(int lit) noexcept {
    return 2U * static_cast<std::size_t>(variable(lit) - 1) + (lit < 0 ? 1U : 0U);
}
struct Work {
    std::uint64_t left;
    std::uint64_t used = 0;
    const std::function<bool()>& interrupted;
    std::uint64_t reserve = 0;
    bool take() {
        if (left <= reserve) return false;
        --left; ++used;
        if ((used & 1023U) == 0U && interrupted()) { left = 0; return false; }
        return true;
    }
};
}

StrengthenResult strengthen_short(const Formula& input, bool ssr, bool implications,
    std::uint64_t budget, const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted) {
    StrengthenResult result;
    std::uint64_t literals = 0;
    for (const auto& c : input.clauses) literals += c.size();
    // Workspace is bounded independently of the caller's address-space limit.
    if ((!ssr && !implications) || budget == 0 || input.variables > 200000 ||
        input.clauses.size() > 1000000 || literals > 2000000 || interrupted()) return result;
    result.formula.variables = input.variables;
    auto& clauses = result.formula.clauses;
    clauses.reserve(input.clauses.size());
    for (auto c : input.clauses) {
        std::sort(c.begin(), c.end());
        c.erase(std::unique(c.begin(), c.end()), c.end());
        bool tautology = false;
        for (int lit : c) if (std::binary_search(c.begin(), c.end(), -lit)) { tautology = true; break; }
        if (!tautology) clauses.push_back(std::move(c));
    }
    Work work{budget, 0, interrupted};
    const auto slots = 2U * static_cast<std::size_t>(input.variables);
    if (ssr) {
        // A combined arm must actually exercise both mechanisms. Otherwise
        // resolution can spend the entire shared budget before graph analysis.
        work.reserve = implications ? budget / 2 : 0;
        std::vector<std::vector<std::size_t>> occurrences(slots);
        bool complete = true;
        for (std::size_t id = 0; id < clauses.size() && complete; ++id) {
            // Short supports only; targets can be wider. Replacements only
            // remove literals, so stale occurrence entries stay conservative.
            if (clauses[id].size() < 2 || clauses[id].size() > 8) continue;
            for (int lit : clauses[id]) {
                if (!work.take()) { complete = false; break; }
                occurrences[index(lit)].push_back(id);
            }
        }
        if (complete) for (auto& ids : occurrences) std::stable_sort(ids.begin(), ids.end(), [&](std::size_t a, std::size_t b) {
            return clauses[a].size() < clauses[b].size();
        });
        std::vector<int> shortened;
        for (int pass = 0; complete && pass < 2 && work.left > work.reserve; ++pass) {
            for (std::size_t id = 0; id < clauses.size() && work.left > work.reserve; ++id) {
                auto& c = clauses[id];
                if (c.size() < 2 || c.size() > 32) continue;
                for (std::size_t k = 0; k < c.size() && c.size() >= 2 && work.left > work.reserve;) {
                    const int pivot = c[k];
                    bool remove = false;
                    unsigned attempts = 0;
                    for (std::size_t support : occurrences[index(-pivot)]) {
                        if (++attempts > 128 || !work.take()) break;
                        if (support == id) continue;
                        const auto& d = clauses[support];
                        if (d.size() > c.size()) continue;
                        bool found_pivot = false, subset = true;
                        for (int lit : d) {
                            if (!work.take()) { subset = false; break; }
                            if (lit == -pivot) found_pivot = true;
                            else if (!std::binary_search(c.begin(), c.end(), lit)) { subset = false; break; }
                        }
                        if (found_pivot && subset) { remove = true; break; }
                    }
                    if (!remove) { ++k; continue; }
                    shortened = c;
                    shortened.erase(shortened.begin() + static_cast<std::ptrdiff_t>(k));
                    emit(shortened); // RUP from C and its opposite-pivot support.
                    c.swap(shortened); ++result.ssr_removed;
                }
            }
        }
    }
    work.reserve = 0;
    if (implications && work.left > 0) {
        std::vector<std::vector<int>> graph(slots);
        bool complete = true;
        for (const auto& c : clauses) {
            if (c.size() != 2) continue;
            if (!work.take() || !work.take()) { complete = false; break; }
            graph[index(-c[0])].push_back(c[1]);
            graph[index(-c[1])].push_back(c[0]);
        }
        std::vector<std::uint64_t> reached(slots, 0);
        std::vector<std::uint8_t> emitted_units(slots, 0);
        std::uint64_t epoch = 0;
        std::vector<int> queue, shortened, units;
        queue.reserve(129);
        const auto before = clauses.size();
        for (std::size_t id = 0; complete && id < before && work.left > 0; ++id) {
            auto& c = clauses[id];
            if (c.size() < 2 || c.size() > 12) continue;
            for (std::size_t k = 0; k < c.size() && c.size() >= 2 && work.left > 0;) {
                const int source = c[k];
                if (graph[index(source)].empty()) { ++k; continue; }
                if (++epoch == 0) { std::fill(reached.begin(), reached.end(), 0); epoch = 1; }
                queue.clear(); queue.push_back(source); reached[index(source)] = epoch;
                bool failed = false;
                unsigned edges = 0;
                for (std::size_t head = 0; head < queue.size() && !failed && edges < 128 && work.left > 0; ++head) {
                    for (int implied : graph[index(queue[head])]) {
                        if (++edges > 128 || !work.take()) break;
                        if (reached[index(-implied)] == epoch) { failed = true; break; }
                        if (reached[index(implied)] != epoch) {
                            reached[index(implied)] = epoch; queue.push_back(implied);
                        }
                    }
                }
                if (failed) {
                    if (emitted_units[index(-source)] == 0) {
                        emit({-source}); units.push_back(-source);
                        emitted_units[index(-source)] = 1; ++result.failed_units;
                    }
                    // The new unit entails removal of this false literal.
                }
                bool remove = failed;
                if (!remove) for (std::size_t j = 0; j < c.size(); ++j)
                    if (j != k && reached[index(c[j])] == epoch) { remove = true; break; }
                if (!remove) { ++k; continue; }
                shortened = c;
                shortened.erase(shortened.begin() + static_cast<std::ptrdiff_t>(k));
                emit(shortened); c.swap(shortened); ++result.implication_removed;
                if (c.size() == 2) {
                    graph[index(-c[0])].push_back(c[1]);
                    graph[index(-c[1])].push_back(c[0]);
                }
            }
        }
        for (int unit : units) clauses.push_back({unit});
    }
    result.work = work.used;
    result.applied = result.ssr_removed != 0 || result.implication_removed != 0 || result.failed_units != 0;
    // Avoid changing normalization/watch order when no transformation fires.
    if (!result.applied) result.formula = {};
    return result;
}

BinaryClosureResult binary_failed_closure(const Formula& input, std::uint64_t budget,
    const std::function<bool()>& interrupted) {
    BinaryClosureResult result;
    if (!budget || input.variables <= 0 || input.variables > 50000 ||
        input.clauses.size() > 200000 || interrupted()) return result;
    const auto n = static_cast<std::size_t>(2 * input.variables);
    // Two extra graph representations are bounded by the structural caps.
    // Charge every clause, literal, graph vertex, edge and batch operation.
    auto take = [&]() {
        if (result.work >= budget) return false;
        ++result.work;
        return (result.work & 1023U) != 0U || !interrupted();
    };
    auto decode = [](std::size_t i) {
        const int v = static_cast<int>(i/2 + 1);
        return (i & 1U) ? -v : v;
    };
    std::uint64_t literals = 0;
    std::vector<std::vector<std::size_t>> graph(n);
    std::size_t edges = 0;
    for (const auto& c : input.clauses) {
        if (!take()) return result;
        if (c.size() > 600000 - literals) return result;
        literals += c.size();
        for (int l : c) {
            if (!take()) return result;
            if (l == 0 || l < -input.variables || l > input.variables)
                throw std::invalid_argument("closure literal outside variable range");
        }
        if (c.size() != 2 || c[0] == -c[1]) continue;
        if (!take() || !take()) return result;
        const auto a = index(c[0]), b = index(c[1]);
        graph[a^1U].push_back(b);
        graph[b^1U].push_back(a);
        edges += 2;
    }
    if (!edges || interrupted()) return result;
    // Iterative Kosaraju. Reverse neighbors of u are complements of
    // forward neighbors of complement(u), by binary-clause symmetry.
    std::vector<std::uint8_t> seen(n,0);
    std::vector<std::size_t> order;
    order.reserve(n);
    std::vector<std::pair<std::size_t,std::size_t>> stack;
    for (std::size_t s=0; s<n; ++s) {
        if (!take()) return result;
        if (seen[s]) continue;
        seen[s]=1; stack.emplace_back(s,0);
        while (!stack.empty()) {
            auto& frame=stack.back();
            const auto u=frame.first;
            if (frame.second==graph[u].size()) {
                order.push_back(u);stack.pop_back();continue;
            }
            if (!take()) return result;
            const auto v=graph[u][frame.second++];
            if (!seen[v]) {seen[v]=1;stack.emplace_back(v,0);}
        }
    }
    const auto absent=n;
    std::vector<std::size_t> comp(n,absent), pending;
    std::size_t count=0;
    for (auto it=order.rbegin();it!=order.rend();++it) {
        if (!take()) return result;
        if (comp[*it]!=absent) continue;
        comp[*it]=count;pending.push_back(*it);
        while (!pending.empty()) {
            const auto u=pending.back();pending.pop_back();
            for (auto w:graph[u^1U]) {
                if (!take()) return result;
                const auto v=w^1U;
                if (comp[v]==absent) {comp[v]=count;pending.push_back(v);}
            }
        }
        ++count;
    }
    // A contradictory component also yields a RUP unit. Root propagation
    // then derives the contradiction; no special UNSAT status is needed.
    for (std::size_t s=0;s<n;s+=2) {
        if (!take()) return result;
        if (comp[s]==comp[s^1U]) {
            if (!interrupted()) result.units.push_back(decode(s^1U));
            return result;
        }
    }
    std::vector<std::vector<std::size_t>> dag(count);
    for (std::size_t u=0;u<n;++u) {
        if (!take()) return result;
        for (auto v:graph[u]) {
            if (!take()) return result;
            if (comp[u]==comp[v]) continue;
            if (comp[u]>=comp[v]) throw std::logic_error("closure SCC order");
            dag[comp[u]].push_back(comp[v]);
        }
    }
    // One representative per SCC suffices: root UP will propagate all
    // other members of its complementary component. Reverse topological
    // paths cannot exist, so only one polarity per variable can qualify.
    std::vector<std::uint8_t> chosen(count,0);
    std::vector<std::size_t> sources;
    for (std::size_t s=0;s<n;++s) {
        if (!take()) return result;
        const auto a=comp[s], b=comp[s^1U];
        if (a<b && !dag[a].empty() && !chosen[a]) {
            chosen[a]=1;sources.push_back(s);
        }
    }
    std::vector<std::uint64_t> masks(count,0);
    for (std::size_t first=0;first<sources.size();first+=64) {
        const auto width=std::min<std::size_t>(64,sources.size()-first);
        std::size_t lo=count,hi=0;
        for (std::size_t k=0;k<width;++k) {
            if (!take()) return result;
            const auto s=sources[first+k];
            lo=std::min(lo,comp[s]);hi=std::max(hi,comp[s^1U]);
            masks[comp[s]]|=std::uint64_t{1}<<k;
        }
        for (std::size_t u=lo;u<=hi;++u) {
            if (!take()) return result;
            const auto bits=masks[u];
            if (!bits) continue;
            for (auto v:dag[u]) {
                if (!take()) return result;
                if (v<=hi) masks[v]|=bits;
            }
        }
        // Only completed sweeps yield units. An exhausted verification or
        // clearing step may discard work, never infer from a partial mask.
        std::vector<int> proved;
        for (std::size_t k=0;k<width;++k) {
            if (!take()) return result;
            const auto s=sources[first+k];
            if (masks[comp[s^1U]] & (std::uint64_t{1}<<k))
                proved.push_back(decode(s^1U));
        }
        if (interrupted()) return result;
        result.units.insert(result.units.end(),proved.begin(),proved.end());
        ++result.batches;result.sources+=width;
        for (std::size_t u=lo;u<=hi;++u) {
            if (!take()) return result;
            masks[u]=0;
        }
    }
    return result;
}
}
