#include "satsolv/symmetry.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <iterator>
#include <map>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Clause=std::vector<int>;
using Id=std::size_t;
using Colors=std::vector<int>;
using Graph=std::vector<std::vector<Id>>;
int var(int lit) { return lit<0?-lit:lit; }
Id pos(int v) { return 2*static_cast<Id>(v-1); }
Id node(int lit) { return pos(var(lit))+static_cast<Id>(lit<0); }
struct Budget {
    std::uint64_t& used;
    std::uint64_t cap;
    const std::function<bool()>& stop;
    bool take(std::uint64_t cost=1) {
        if (cost>cap-used) return false;
        used+=cost;
        return !stop();
    }
};
using Cells=std::map<int,std::vector<int>>;

bool normalize(const Formula& input, Formula& out, Budget& work) {
    out.variables=input.variables;
    for (auto c:input.clauses) {
        if (!work.take(1+c.size())) return false;
        for (int l:c) {
            const auto v=l<0?-static_cast<std::int64_t>(l):l;
            if (v<=0||v>input.variables) throw std::invalid_argument("symmetry literal range");
        }
        std::sort(c.begin(),c.end());
        c.erase(std::unique(c.begin(),c.end()),c.end());
        bool taut=false;
        for (int l:c) if (std::binary_search(c.begin(),c.end(),-l)) {taut=true;break;}
        if (!taut) out.clauses.push_back(std::move(c));
    }
    std::sort(out.clauses.begin(),out.clauses.end());
    out.clauses.erase(std::unique(out.clauses.begin(),out.clauses.end()),out.clauses.end());
    return true;
}

bool graph_of(const Formula& f, Graph& g, std::vector<int>& active, Budget& work) {
    const Id n=static_cast<Id>(f.variables);
    if (2*n+f.clauses.size()>200000) return false;
    g.resize(2*n+f.clauses.size());
    std::vector<bool> used(n+1,false);
    std::uint64_t literals=0;
    for (Id i=0;i<f.clauses.size();++i) {
        const auto& c=f.clauses[i];
        if (c.size()>1000000-literals || !work.take(1+c.size())) return false;
        literals+=c.size();
        for (int l:c) {
            const auto v=static_cast<Id>(var(l));
            used[v]=true;
            const auto a=node(l), b=2*n+i;
            g[a].push_back(b);g[b].push_back(a);
        }
    }
    for (Id v=1;v<=n;++v) {
        if (!work.take()) return false;
        const auto a=2*(v-1);
        g[a].push_back(a+1);g[a+1].push_back(a);
        if (used[v]) active.push_back(static_cast<int>(v));
    }
    return true;
}

Colors initial(const Formula& f,const Graph& g) {
    Colors c(g.size(),2);
    for (int v=1;v<=f.variables;++v) {
        c[pos(v)]=0;c[pos(v)+1]=1;
    }
    return c;
}

// Simultaneous refinement uses one dictionary for both graph copies, so
// equal colors are comparable. Refinement never merges earlier classes.
// Truncated refinement is allowed: the final exact CNF check is decisive.
bool refine(const Graph& g, Colors& left, Colors& right, Budget& work) {
    for (int round=0;round<12;++round) {
        std::map<Colors,int> dictionary;
        Colors next_left(g.size()),next_right(g.size()),signature;
        const auto one=[&](const Colors& old,Colors& next) {
            for (Id i=0;i<g.size();++i) {
                if (!work.take(1+g[i].size())) return false;
                signature.clear();signature.push_back(old[i]);
                for (Id j:g[i]) signature.push_back(old[j]);
                std::sort(signature.begin()+1,signature.end());
                const auto [it,inserted]=dictionary.emplace(signature,static_cast<int>(dictionary.size()));
                (void)inserted;
                next[i]=it->second;
            }
            return true;
        };
        if (!one(left,next_left)||!one(right,next_right)) return false;
        std::vector<int> counts(dictionary.size(),0);
        for (int c:next_left) ++counts[static_cast<Id>(c)];
        for (int c:next_right) --counts[static_cast<Id>(c)];
        if (std::any_of(counts.begin(),counts.end(),[](int c){return c!=0;})) return false;
        // Stability means no additional split, not necessarily equal numeric labels.
        std::map<int,int> old_classes;
        for (int c:left) old_classes.emplace(c,0);
        for (int c:right) old_classes.emplace(c,0);
        const bool stable=dictionary.size()==old_classes.size();
        left.swap(next_left);right.swap(next_right);
        if (stable) break;
    }
    return true;
}

Cells cells(const Colors& colors,const std::vector<int>& active) {
    Cells r;
    for (int v:active) r[colors[pos(v)]].push_back(v);
    return r;
}

bool exact(const Formula& f,const std::vector<int>& p,Budget& work) {
    for (int v=1;v<=f.variables;++v) {
        if (!work.take()) return false;
        const int w=p[static_cast<Id>(v)];
        if (w<1||w>f.variables||p[static_cast<Id>(w)]!=v) return false;
    }
    Clause image;
    for (const auto& c:f.clauses) {
        if (!work.take(1+c.size())) return false;
        image.clear();
        for (int l:c) image.push_back(l>0?p[static_cast<Id>(l)]:-p[static_cast<Id>(-l)]);
        std::sort(image.begin(),image.end());
        if (!std::binary_search(f.clauses.begin(),f.clauses.end(),image)) return false;
    }
    return true;
}

std::vector<int> discover(const Formula& f, Budget& work, SymmetryResult& out) {
    Graph graph;
    std::vector<int> active;
    if (!graph_of(f,graph,active,work)||active.size()<2) return {};
    auto base=initial(f,graph),copy=base;
    if (!refine(graph,base,copy,work)) return {};
    const auto groups=cells(base,active);
    std::vector<std::vector<int>> ambiguous;
    for (const auto& [color,vs]:groups) {
        (void)color;
        if (vs.size()>1) ambiguous.push_back(vs);
    }
    std::sort(ambiguous.begin(),ambiguous.end(),[](const auto& a,const auto& b){
        return a.size()!=b.size()?a.size()<b.size():a<b;
    });
    const auto tag=1+*std::max_element(base.begin(),base.end());
    std::vector<int> best;
    std::size_t best_moved=0, tries=0;
    for (const auto& group:ambiguous) {
        // Try several relative offsets rather than exhausting the first orbit.
        const auto limit=std::min<std::size_t>(group.size(),5);
        for (Id j=1;j<limit;++j) {
            if (++tries>24||!work.take()) return best;
            ++out.attempts;
            const int a=group.front(), b=group[j];
            auto l=base,r=base;
            l[pos(a)]=r[pos(b)]=tag;l[pos(a)+1]=r[pos(b)+1]=tag+1;
            l[pos(b)]=r[pos(a)]=tag+2;l[pos(b)+1]=r[pos(a)+1]=tag+3;
            if (!refine(graph,l,r,work)) continue;
            const auto lc=cells(l,active),rc=cells(r,active);
            std::vector<int> p(static_cast<Id>(f.variables)+1);
            std::iota(p.begin(),p.end(),0);
            bool matched=true;
            for (const auto& [color,x]:lc) {
                const auto it=rc.find(color);
                if (it==rc.end()||x.size()!=it->second.size()) {matched=false;break;}
                const auto& y=it->second;
                std::vector<int> u,v;
                std::set_difference(x.begin(),x.end(),y.begin(),y.end(),std::back_inserter(u));
                std::set_difference(y.begin(),y.end(),x.begin(),x.end(),std::back_inserter(v));
                if (u.size()!=v.size()) {matched=false;break;}
                for (Id k=0;k<u.size();++k) p[static_cast<Id>(u[k])]=v[k];
            }
            if (!matched||p[static_cast<Id>(a)]!=b||!exact(f,p,work)) continue;
            std::size_t moved=0;
            for (int v:active) if (p[static_cast<Id>(v)]!=v) ++moved;
            if (moved>best_moved) {best_moved=moved;best=std::move(p);}
            // Avoid spending all work evaluating duplicate candidates.
            if (best_moved>=8||tries>=8) return best;
        }
    }
    return best;
}

// Transaction: construct all proof records and the transformed CNF locally.
// No proof emission or caller-visible mapping before the final cancellation check.
bool transform(const Formula& f,const std::vector<int>& p,Formula& next,
    std::vector<int>& rename,std::vector<Clause>& proof,Budget& work,std::uint64_t& moved) {
    std::vector<std::pair<int,int>> pairs;
    for (int v=1;v<=f.variables;++v) {
        if (!work.take()) return false;
        if (p[static_cast<Id>(v)]>v) pairs.emplace_back(v,p[static_cast<Id>(v)]);
    }
    if (pairs.empty()||pairs.size()>10000) return false;
    const Id k=std::min<Id>(pairs.size(),4);
    if (static_cast<std::uint64_t>(f.variables)+2*pairs.size()+k>=
        static_cast<std::uint64_t>(std::numeric_limits<int>::max()/2)) return false;
    int fresh=f.variables;
    std::vector<int> selectors(k);
    const auto add=[&](Clause c) {
        if (!work.take(1+c.size())||proof.size()>=1000000) return false;
        proof.push_back(std::move(c));return true;
    };
    // Lex comparator of the first k swapped pairs, encoded backwards.
    // All clauses of each definition are RAT on the fresh first literal.
    for (Id j=k;j>0;--j) {
        const Id i=j-1;const auto [a,b]=pairs[i];
        const int s=++fresh;selectors[i]=s;
        if (!add({s,-a,b})) return false;
        if (j==k) {
            if (!add({-s,a})||!add({-s,-b})) return false;
        } else {
            const int t=selectors[i+1];
            if (!add({s,-a,-t})||!add({s,b,-t})||
                !add({-s,a,-b})||!add({-s,a,t})||!add({-s,-b,t})) return false;
        }
    }
    const int s=selectors.front();
    rename.resize(static_cast<Id>(f.variables)+1);
    std::iota(rename.begin(),rename.end(),0);
    for (const auto& [a,b]:pairs) {
        for (const auto& [x,y]:{std::pair{a,b},std::pair{b,a}}) {
            const int z=++fresh;rename[static_cast<Id>(x)]=z;
            // z := (s ? y : x), with the fresh output as RAT pivot.
            if (!add({z,-x,s})||!add({z,-y,-s})||!add({-z,x,s})||!add({-z,y,-s})) return false;
        }
    }
    const auto derive=[&](const Clause& c) {
        Clause guard=c;guard.push_back(s);
        if (!add(std::move(guard))) return false;
        guard=c;guard.push_back(-s);
        return add(std::move(guard))&&add(c);
    };
    next.variables=fresh;next.clauses.reserve(f.clauses.size()+(1U<<k));
    for (const auto& c:f.clauses) {
        if (!work.take(1+c.size())) return false;
        Clause mapped; mapped.reserve(c.size());
        bool changed=false;
        for (int l:c) {
            const int z=rename[static_cast<Id>(var(l))];
            changed|=z!=var(l);mapped.push_back(l>0?z:-z);
        }
        // Under either selector value, the original or its verified image
        // is contradicted by the negation of the new clause.
        if (changed&&!derive(mapped)) return false;
        next.clauses.push_back(std::move(mapped));
    }
    // Explicit bounded lex clauses. Each earlier pair is fixed equal
    // under negation of the clause, so UP proves each guarded restriction.
    for (Id i=0;i<k;++i) {
        for (unsigned mask=0;mask<(1U<<i);++mask) {
            Clause c;
            for (Id j=0;j<i;++j) {
                const auto [a,b]=pairs[j];const bool bit=(mask&(1U<<j))!=0;
                const int x=rename[static_cast<Id>(a)],y=rename[static_cast<Id>(b)];
                c.push_back(bit?-x:x);c.push_back(bit?-y:y);
            }
            const auto [a,b]=pairs[i];
            c.push_back(-rename[static_cast<Id>(a)]);c.push_back(rename[static_cast<Id>(b)]);
            if (!derive(c)) return false;
            next.clauses.push_back(std::move(c));
        }
    }
    moved=2*pairs.size();
    return true;
}
} // namespace

SymmetryResult break_symmetries(const Formula& input,std::uint64_t budget,
    std::uint64_t max_rounds,const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted) {
    SymmetryResult out;
    if (input.variables<1||input.variables>50000||input.clauses.size()>100000||
        budget==0||max_rounds==0||interrupted()) return out;
    Budget work{out.work,budget,interrupted};
    Formula current;
    if (!normalize(input,current,work)) return out;
    std::vector<int> mapping(static_cast<Id>(input.variables)+1);
    std::iota(mapping.begin(),mapping.end(),0);
    const auto rounds=std::min<std::uint64_t>(max_rounds,4);
    for (std::uint64_t round=0;round<rounds;++round) {
        if (interrupted()||out.work>=budget) break;
        // Each committed round has a sorted, normalized set for the next exact check.
        const auto p=discover(current,work,out);
        if (p.empty()) break;
        Formula next,normalized;
        std::vector<int> rename;
        std::vector<Clause> proof;
        std::uint64_t moved=0;
        if (!transform(current,p,next,rename,proof,work,moved)||
            !normalize(next,normalized,work)||interrupted()) break;
        for (const auto& c:proof) emit(c);
        for (Id v=1;v<mapping.size();++v) mapping[v]=rename[static_cast<Id>(mapping[v])];
        out.proof_clauses+=proof.size();out.moved_variables+=moved;++out.symmetries;
        current=std::move(normalized);
    }
    if (out.symmetries) {out.formula=std::move(current);out.representatives=std::move(mapping);}
    return out;
}

void restore_symmetry_model(std::vector<int>& model,const std::vector<int>& representatives) {
    if (representatives.empty()) return;
    std::vector<int> original;original.reserve(representatives.size()-1);
    for (Id v=1;v<representatives.size();++v) {
        const int r=representatives[v];
        if (r<1||static_cast<Id>(r)>model.size()) throw std::logic_error("symmetry representative range");
        original.push_back(model[static_cast<Id>(r-1)]>0?static_cast<int>(v):-static_cast<int>(v));
    }
    model.swap(original);
}
} // namespace satsolv
