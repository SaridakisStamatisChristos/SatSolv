#include "satsolv/parity.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Clause=std::vector<int>;
using Id=std::size_t;
using Cost=std::uint64_t;
struct Stop {};
constexpr Id width_cap=16, pair_cap=256, record_cap=100000;
constexpr Cost literal_cap=2000000;
Id variable(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
Id index(int l){return 2*variable(l)+static_cast<Id>(l<0);}
struct Record {Clause lits; int proof_id;};
class Refuter {
    const Formula& input;
    ParityResult& out;
    Cost budget, next_poll=0, literals=0;
    const std::function<bool()>& stop;
    std::vector<Record> records;
    std::vector<std::set<Id>> occ;
    std::vector<std::uint8_t> disabled;
    std::set<std::pair<Cost,int>> order;
    std::map<Clause,Id> live;
    void take(Cost n=1){
        if(n>budget-out.resolution_work)throw Stop{};
        out.resolution_work+=n;
        if(out.resolution_work>=next_poll){
            next_poll=out.resolution_work+std::min<Cost>(1024,std::numeric_limits<Cost>::max()-out.resolution_work);
            if(stop())throw Stop{};
        }
    }
    Cost score(int v)const{
        return static_cast<Cost>(occ[index(v)].size())*static_cast<Cost>(occ[index(-v)].size());
    }
    void before(int v){
        if(!disabled[variable(v)]&&(!occ[index(v)].empty()||!occ[index(-v)].empty()))
            order.erase({score(v),v});
    }
    void after(int v){
        if(!disabled[variable(v)]&&(!occ[index(v)].empty()||!occ[index(-v)].empty()))
            order.emplace(score(v),v);
    }
    void insert(Clause c,int proof_id){
        if(records.size()>=2*record_cap)throw Stop{};
        take(1+c.size());
        const Id id=records.size();
        for(int l:c){const int v=static_cast<int>(variable(l));before(v);occ[index(l)].insert(id);after(v);}
        live.emplace(c,id);records.push_back({std::move(c),proof_id});
    }
    void remove(Id id){
        const auto& c=records[id].lits;take(1+c.size());
        for(int l:c){const int v=static_cast<int>(variable(l));before(v);occ[index(l)].erase(id);after(v);}
        live.erase(c);
    }
    int emit(const Clause& c,int a,int b=0){
        take(3+c.size());
        if(out.proof.size()>=record_cap||c.size()>literal_cap-literals)throw Stop{};
        literals+=c.size();out.proof.push_back(c);
        out.hints.push_back(b?Clause{a,b}:Clause{a});
        return static_cast<int>(input.clauses.size()+out.proof.size());
    }
    bool finish(){
        if(stop())throw Stop{};
        out.resolution_refuted=1;out.refuted=true;out.proof_variables=input.variables;
        out.attempted_records=out.proof.size();out.attempted_literals=literals;
        return true;
    }
public:
    Refuter(const Formula& f,ParityResult& result,Cost cap,const std::function<bool()>& interrupted):
        input(f),out(result),budget(cap),stop(interrupted){}
    bool run(){
        const auto n=static_cast<Id>(input.variables);
        take(2*(n+1)+input.clauses.size());occ.resize(2*(n+1));disabled.resize(n+1,0);
        // Only exact original, non-tautological clauses enter the proof.
        // Omitting other clauses is safe for an UNSAT-only subset refuter.
        for(Id i=0;i<input.clauses.size();++i){
            const auto& row=input.clauses[i];take(1+row.size());
            for(int l:row)if(!l||variable(l)>n)return false;
            if(row.empty()){emit({},static_cast<int>(i)+1);return finish();}
            if(row.size()>width_cap)continue;
            Clause c=row;std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())continue;
            bool taut=false;
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
            if(!taut&&!live.contains(c))insert(std::move(c),static_cast<int>(i)+1);
        }
        while(!order.empty()){
            take();const auto [cost,v]=*order.begin();
            if(cost>pair_cap)break;
            order.erase(order.begin());disabled[variable(v)]=1;
            const auto& positive=occ[index(v)];const auto& negative=occ[index(-v)];
            // Stage the entire bounded resolvent set before retiring either
            // polarity. A rejected pivot leaves its clauses untouched.
            std::map<Clause,std::pair<int,int>> staged;
            bool rejected=false;
            for(Id a:positive){
                for(Id b:negative){
                    const auto& x=records[a];const auto& y=records[b];
                    take(1+x.lits.size()+y.lits.size());
                    Clause c;
                    for(int l:x.lits)if(l!=v)c.push_back(l);
                    for(int l:y.lits)if(l!=-v)c.push_back(l);
                    std::sort(c.begin(),c.end());c.erase(std::unique(c.begin(),c.end()),c.end());
                    bool taut=false;
                    for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
                    if(taut)continue;
                    if(c.empty()){emit(c,x.proof_id,y.proof_id);++out.resolution_pivots;return finish();}
                    if(c.size()>width_cap){rejected=true;break;}
                    if(!live.contains(c))staged.emplace(std::move(c),std::pair{x.proof_id,y.proof_id});
                }
                if(rejected)break;
            }
            // Bound transient proof growth as well as width. Pure-literal
            // elimination is allowed; it only removes private search rows.
            if(rejected||staged.size()>positive.size()+negative.size()+8)continue;
            std::vector<Id> retired;retired.reserve(positive.size()+negative.size());
            for(Id id:positive){take();retired.push_back(id);}
            for(Id id:negative){take();retired.push_back(id);}
            for(Id id:retired)remove(id);
            for(const auto& [c,parents]:staged){
                const int id=emit(c,parents.first,parents.second);
                insert(c,id);
            }
            ++out.resolution_pivots;
        }
        return false;
    }
};
}
ParityResult refute_resolution(const Formula& formula,std::uint64_t budget,const std::function<bool()>& interrupted){
    ParityResult out;
    if(!budget||formula.variables<0||formula.variables>50000||formula.clauses.size()>100000||interrupted())return out;
    try{
        if(Refuter(formula,out,budget,interrupted).run())return out;
    }catch(const Stop&){out.abort_reason=1;}
    // No proof fragments, derived constraints or assignments escape failure.
    out.proof.clear();out.hints.clear();out.proof_variables=0;out.refuted=false;out.resolution_refuted=0;
    return out;
}
}
