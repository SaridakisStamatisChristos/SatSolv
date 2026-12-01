#include "satsolv/local_search.hpp"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Id = std::size_t;
constexpr Id absent = std::numeric_limits<Id>::max();
int var(int lit) { return lit < 0 ? -lit : lit; }
Id index(int lit) { return 2*static_cast<Id>(var(lit)-1) + static_cast<Id>(lit<0); }
struct Rng {
    std::uint64_t state;
    std::uint64_t next() {
        auto z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30U))*0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27U))*0x94d049bb133111ebULL;
        return z ^ (z >> 31U);
    }
};
struct Clause {
    std::vector<int> lits;
    std::uint32_t count = 0;
    unsigned sole_xor = 0;
};
}

LocalSearchResult local_search(const Formula& formula,
    const std::vector<std::int8_t>& fixed,
    const std::vector<std::int8_t>& phase,
    bool warm, std::uint64_t seed, std::uint64_t budget,
    const std::function<bool()>& interrupted) {
    LocalSearchResult out;
    if (formula.variables < 0 || formula.variables > 200000 ||
        formula.clauses.size() > 300000 || budget == 0 || interrupted()) return out;
    const Id n = static_cast<Id>(formula.variables);
    if (fixed.size() != n+1 || phase.size() != n+1)
        throw std::invalid_argument("local search assignment size");
    const auto charge = [&](std::uint64_t count) {
        if (count > budget-out.work) return false;
        out.work += count;
        return !interrupted();
    };
    if (!charge(n)) return out;
    for (Id v=1; v<=n; ++v)
        if (fixed[v]<-1 || fixed[v]>1 || phase[v]<-1 || phase[v]>1)
            throw std::invalid_argument("local search assignment value");
    std::vector<Clause> clauses;
    std::vector<std::vector<Id>> occurrences(2*n);
    std::uint64_t literal_count=0;
    for (const auto& source : formula.clauses) {
        if (!charge(1+source.size())) return out;
        if (source.size() > 4000000-literal_count) return out;
        literal_count += source.size();
        bool satisfied=false;
        Clause c;
        for (int lit : source) {
            const auto v = lit < 0 ? -static_cast<std::int64_t>(lit) : lit;
            if (v<=0 || v>formula.variables) throw std::invalid_argument("local search literal range");
            const auto root=fixed[static_cast<Id>(v)];
            if (root<0) c.lits.push_back(lit);
            else if ((root==1)==(lit>0)) satisfied=true;
        }
        if (satisfied) continue;
        std::sort(c.lits.begin(),c.lits.end());
        c.lits.erase(std::unique(c.lits.begin(),c.lits.end()),c.lits.end());
        for (int lit : c.lits)
            if (std::binary_search(c.lits.begin(),c.lits.end(),-lit)) { satisfied=true; break; }
        if (satisfied) continue;
        if (c.lits.empty()) return out;
        for (int lit : c.lits) occurrences[index(lit)].push_back(clauses.size());
        clauses.push_back(std::move(c));
    }
    std::vector<std::int8_t> values(n+1,0);
    std::vector<std::uint32_t> breaks(n+1,0);
    std::vector<Id> unsat, position(clauses.size(),absent);
    std::vector<std::uint64_t> prefix;
    Rng rng{seed};
    const auto add_unsat=[&](Id id) {
        if (position[id]!=absent) throw std::logic_error("duplicate local search unsat entry");
        position[id]=unsat.size(); unsat.push_back(id);
    };
    const auto remove_unsat=[&](Id id) {
        const auto p=position[id];
        if (p==absent) throw std::logic_error("missing local search unsat entry");
        const auto last=unsat.back();
        unsat[p]=last; position[last]=p; unsat.pop_back(); position[id]=absent;
    };
    const auto decrease_break=[&](Id v) {
        if (v==0 || breaks[v]==0) throw std::logic_error("invalid local search break count");
        --breaks[v];
    };
    const auto initialize=[&](bool first) {
        if (!charge(n+literal_count+clauses.size())) return false;
        std::fill(breaks.begin(),breaks.end(),0);
        std::fill(position.begin(),position.end(),absent);
        unsat.clear();
        for (Id v=1; v<=n; ++v) {
            if (fixed[v]>=0) values[v]=fixed[v];
            else if (first && warm && phase[v]>=0) values[v]=phase[v];
            else if (!first && out.restarts%2==1) {
                if (rng.next()%10==0) values[v]=static_cast<std::int8_t>(1-values[v]);
            } else values[v]=static_cast<std::int8_t>(rng.next()&1ULL);
        }
        for (Id i=0;i<clauses.size();++i) {
            auto& c=clauses[i]; c.count=0; c.sole_xor=0;
            for (int lit:c.lits) {
                const auto v=static_cast<Id>(var(lit));
                if ((values[v]==1)==(lit>0)) { ++c.count; c.sole_xor^=static_cast<unsigned>(v); }
            }
            if (c.count==0) add_unsat(i);
            else if (c.count==1) ++breaks[c.sole_xor];
        }
        return true;
    };
    if (!initialize(true)) return out;
    out.best_unsat=unsat.size();
    std::uint64_t since_restart=0;
    const auto interval=std::max<std::uint64_t>(2048,std::min<std::uint64_t>(50000,4*n));
    while (!unsat.empty()) {
        if (since_restart>=interval) {
            ++out.restarts;
            if (!initialize(false)) return out;
            since_restart=0;
            out.best_unsat=std::min(out.best_unsat,static_cast<std::uint64_t>(unsat.size()));
            if (unsat.empty()) break;
        }
        const auto cid=unsat[static_cast<Id>(rng.next()%unsat.size())];
        const auto& c=clauses[cid];
        if (!charge(1+c.lits.size())) return out;
        prefix.clear();
        std::uint64_t total=0;
        for (int lit:c.lits) {
            const auto b=1ULL+breaks[static_cast<Id>(var(lit))];
            total+=std::max<std::uint64_t>(1,(1ULL<<30U)/(b*b));
            prefix.push_back(total);
        }
        const auto ticket=rng.next()%total;
        const auto chosen=static_cast<Id>(std::upper_bound(prefix.begin(),prefix.end(),ticket)-prefix.begin());
        const int v=var(c.lits[chosen]);
        const int old=values[static_cast<Id>(v)]==1?v:-v;
        const auto& losing=occurrences[index(old)];
        const auto& gaining=occurrences[index(-old)];
        // A flip is atomic relative to cancellation and the work budget.
        if (!charge(1+losing.size()+gaining.size())) return out;
        for (Id id:losing) {
            auto& d=clauses[id];
            if (d.count==0) throw std::logic_error("invalid local search satisfied count");
            if (d.count==1) { decrease_break(static_cast<Id>(v)); add_unsat(id); }
            --d.count; d.sole_xor^=static_cast<unsigned>(v);
            if (d.count==1) ++breaks[d.sole_xor];
        }
        for (Id id:gaining) {
            auto& d=clauses[id];
            if (d.count==0) remove_unsat(id);
            else if (d.count==1) decrease_break(d.sole_xor);
            ++d.count; d.sole_xor^=static_cast<unsigned>(v);
            if (d.count==1) ++breaks[d.sole_xor];
        }
        values[static_cast<Id>(v)]=static_cast<std::int8_t>(1-values[static_cast<Id>(v)]);
        ++out.flips; ++since_restart;
        out.best_unsat=std::min(out.best_unsat,static_cast<std::uint64_t>(unsat.size()));
    }
    if (!charge(n+literal_count+formula.clauses.size())) return out;
    // Independent full original-input scan, not the incremental counters.
    for (const auto& c:formula.clauses) {
        bool ok=false;
        for (int lit:c) if ((values[static_cast<Id>(var(lit))]==1)==(lit>0)) {ok=true;break;}
        if (!ok) throw std::logic_error("local search witness failed independent scan");
    }
    out.model.reserve(n);
    for (Id v=1;v<=n;++v) out.model.push_back(values[v]==1?static_cast<int>(v):-static_cast<int>(v));
    out.found=true;
    return out;
}
} // namespace satsolv
