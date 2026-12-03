#include "satsolv/sweep.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>

namespace satsolv {
namespace {
using Id=std::size_t;
using Clause=std::vector<int>;
struct Stop {};
Id var(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
Id index(int l){return 2*var(l)+static_cast<Id>(l<0);}
struct Work {
    SweepResult& out;
    std::uint64_t budget;
    const std::function<bool()>& stop;
    std::uint64_t next=0;
    void take(std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next){next=out.work+std::min<std::uint64_t>(1024,std::numeric_limits<std::uint64_t>::max()-out.work);if(stop())throw Stop{};}
    }
};
struct ProbeStop {};
enum class Outcome {Complete,Conflict,Incomplete};
class Sweep {
    const Formula& input;
    Work& w;
    std::vector<Clause> clauses;
    std::vector<std::vector<Id>> occurrences;
    std::vector<std::uint32_t> open;
    std::vector<std::int8_t> values;
    Clause trail,units,pivots;
    std::uint64_t probe_start=0;
    bool root_empty=false;
    void charge(std::uint64_t n=1){
        constexpr std::uint64_t per_probe=150000;
        if(n>per_probe-(w.out.work-probe_start))throw ProbeStop{};
        w.take(n);
    }
    bool assign(int l){
        auto& a=values[var(l)];const auto b=static_cast<std::int8_t>(l>0?1:0);
        if(a>=0)return a==b;
        a=b;trail.push_back(l);return true;
    }
    Outcome probe(const Clause& assumptions){
        probe_start=w.out.work;
        try{
            charge(values.size()+clauses.size());
            std::fill(values.begin(),values.end(),static_cast<std::int8_t>(-1));
            trail.clear();
            for(Id i=0;i<clauses.size();++i){charge();open[i]=static_cast<std::uint32_t>(clauses[i].size());}
            if(root_empty)return Outcome::Conflict;
            for(int l:units){charge();if(!assign(l))return Outcome::Conflict;}
            for(int l:assumptions){charge();if(!assign(l))return Outcome::Conflict;}
            for(Id head=0;head<trail.size();++head){
                charge();
                for(Id c:occurrences[index(-trail[head])]){
                    charge();
                    if(!open[c])throw std::logic_error("sweep open-count underflow");
                    if(--open[c]==0)return Outcome::Conflict;
                    if(open[c]==1){
                        // Assignments queued but not processed can make other
                        // literals false early. Find the actually nonfalse
                        // literal; if none exists the clause is conflicting.
                        int remaining=0;bool satisfied=false;unsigned unknown=0;
                        for(int l:clauses[c]){
                            charge();const auto a=values[var(l)];
                            if(a<0){remaining=l;++unknown;}
                            else if((a!=0)==(l>0)){satisfied=true;break;}
                        }
                        if(satisfied)continue;
                        if(!unknown)return Outcome::Conflict;
                        if(unknown==1&&!assign(remaining))return Outcome::Conflict;
                    }
                }
            }
            return Outcome::Complete;
        }catch(const ProbeStop&){return Outcome::Incomplete;}
    }
    bool initialize(){
        const Id n=static_cast<Id>(input.variables);
        w.take(2*(n+1)+input.clauses.size());occurrences.resize(2*(n+1));values.resize(n+1);
        std::uint64_t literals=0;
        for(const auto& row:input.clauses){
            w.take(1+row.size());if(row.size()>1000000-literals||row.size()>4096)return false;literals+=row.size();
            Clause c=row;
            for(int l:c)if(!l||var(l)>n)return false;
            std::sort(c.begin(),c.end());c.erase(std::unique(c.begin(),c.end()),c.end());
            bool taut=false;for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
            if(taut)continue;
            if(c.empty())root_empty=true;
            if(c.size()==1)units.push_back(c.front());
            const Id id=clauses.size();
            for(int l:c){w.take();occurrences[index(l)].push_back(id);}
            clauses.push_back(std::move(c));
        }
        open.resize(clauses.size());pivots.reserve(n);
        for(Id v=1;v<=n;++v){w.take();if(!occurrences[2*v].empty()||!occurrences[2*v+1].empty())pivots.push_back(static_cast<int>(v));}
        // Deterministic bounded top-pivot selection (not all-pairs sorting).
        const auto degree=[&](int v){return occurrences[index(v)].size()+occurrences[index(-v)].size();};
        const Id top=std::min<Id>(16,pivots.size());
        for(Id i=0;i<top;++i){
            Id best=i;
            for(Id j=i+1;j<pivots.size();++j){w.take();if(degree(pivots[j])>degree(pivots[best])||(degree(pivots[j])==degree(pivots[best])&&pivots[j]<pivots[best]))best=j;}
            std::swap(pivots[i],pivots[best]);
        }
        pivots.resize(top);return !root_empty&&pivots.size()>=2;
    }
    bool prove_direction(int a,int b,std::vector<Clause>& proof){
        const auto status=probe({a,-b});
        if(status==Outcome::Conflict){proof.push_back({-a,b});return true;}
        if(status!=Outcome::Complete)return false;
        Clause split_candidates;
        for(int p:pivots)if(var(p)!=var(a)&&var(p)!=var(b)&&values[var(p)]<0){split_candidates.push_back(p);if(split_candidates.size()==4)break;}
        for(int p:split_candidates){
            if(probe({a,-b,p})!=Outcome::Conflict)continue;
            if(probe({a,-b,-p})!=Outcome::Conflict)continue;
            proof.push_back({-a,b,-p});proof.push_back({-a,b,p});proof.push_back({-a,b});return true;
        }
        return false;
    }
public:
    Sweep(const Formula& f,Work& work):input(f),w(work){}
    void run(){
        if(!initialize())return;
        const Id n=static_cast<Id>(input.variables);
        w.take(2*(n+1));std::vector<std::uint64_t> known(n+1,0),positive(n+1,0);
        const Id sample_pivots=std::min(pivots.size(),std::max<Id>(2,std::min<Id>(8,n/8)));
        const auto half=w.budget/2;
        for(Id i=0;i<sample_pivots&&w.out.work<half;++i){
            for(int sa:{1,-1})for(int sb:{1,-1}){
                if(w.out.work>=half||w.out.samples>=32)break;
                const int a=sa*pivots[i],b=sb*pivots[(i+1)%sample_pivots];
                if(probe({a,b})!=Outcome::Complete)continue;
                const auto bit=std::uint64_t{1}<<w.out.samples;
                for(int l:trail){w.take();known[var(l)]|=bit;if(l>0)positive[var(l)]|=bit;}
                ++w.out.samples;
            }
        }
        if(w.out.samples<2)return;
        // Signatures only nominate candidates. Inconsistent partial samples,
        // collisions or missed candidates cannot justify an equivalence.
        std::map<std::pair<std::uint64_t,std::uint64_t>,int> representatives;
        std::vector<std::pair<int,int>> candidates;
        for(Id v=1;v<=n;++v){
            w.take();const auto k=known[v],p=positive[v];
            if(std::popcount(k)<2||!p||p==k)continue;
            const auto neg=k^p,canonical=std::min(p,neg);
            const int lit=p==canonical?static_cast<int>(v):-static_cast<int>(v);
            const auto [it,inserted]=representatives.emplace(std::pair{k,canonical},lit);
            if(!inserted){candidates.emplace_back(it->second,lit);if(candidates.size()>=64)break;}
        }
        for(const auto& [a,b]:candidates){
            w.take();++w.out.attempts;
            std::vector<Clause> staged;
            if(!prove_direction(a,b,staged)||!prove_direction(b,a,staged))continue;
            // Commit only a complete pair. Each direction is independently
            // RUP from the original clauses or its own two split lemmas.
            w.take(1+staged.size());
            w.out.additions.insert(w.out.additions.end(),staged.begin(),staged.end());
            w.out.equivalences.emplace_back(a,b);
        }
    }
};
}
SweepResult sweep_equivalences(const Formula& input,std::uint64_t budget,const std::function<bool()>& interrupted){
    SweepResult out;
    if(!budget||input.variables<2||input.variables>50000||input.clauses.size()>100000||interrupted())return out;
    Work w{out,budget,interrupted};
    try{Sweep(input,w).run();}catch(const Stop&){}
    return out;
}
}
