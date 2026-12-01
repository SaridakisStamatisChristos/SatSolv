#include "satsolv/solver.hpp"
#include <cassert>
#include <iostream>
#include "satsolv/functional.hpp"
#include <limits>
#include <cstdlib>

bool model_satisfies(const satsolv::Formula& f,const std::vector<int>& model) {
    for (const auto& c:f.clauses) {
        bool sat=false;
        for (int lit:c) if (model[static_cast<std::size_t>((lit<0 ? -lit:lit)-1)]==lit) sat=true;
        if (!sat) return false;
    }
    return true;
}

namespace {
using satsolv::Formula;
using Clause=std::vector<int>;
bool rup(const std::vector<Clause>& db,const Clause& c,int n){
    std::vector<int> values(static_cast<std::size_t>(n)+1,0);
    auto assign=[&](int l){const auto v=static_cast<std::size_t>(std::abs(l));const int s=l>0?1:-1;
        if(values[v]==-s)return false;values[v]=s;return true;};
    for(int l:c)if(!assign(-l))return true;
    bool changed=true;
    while(changed){
        changed=false;
        for(const auto& d:db){
            bool sat=false;int count=0,last=0;
            for(int l:d){const auto a=values[static_cast<std::size_t>(std::abs(l))]*(l>0?1:-1);
                if(a>0){sat=true;break;}if(!a){++count;last=l;}}
            if(sat)continue;
            if(!count)return true;
            if(count==1){if(!assign(last))return true;changed=true;}
        }
    }
    return false;
}
void gate(Formula& f,int out,int a,int b,bool x){
    for(unsigned m=0;m<4;++m){
        const bool av=(m&1U)!=0,bv=(m&2U)!=0;
        const bool val=x?(av!=bv):(av&&bv);
        f.clauses.push_back({av?-a:a,bv?-b:b,val?out:-out});
    }
}
Formula assoc(bool x,bool conflict){
    Formula f{7,{}};
    gate(f,4,1,2,x);gate(f,5,4,3,x);
    gate(f,6,2,3,x);gate(f,7,1,6,x);
    if(conflict){f.clauses.push_back({5,7});f.clauses.push_back({-5,-7});}
    return f;
}
void verify_cuts(){
    for(bool x:{false,true})for(bool conflict:{false,true}){
        const auto f=assoc(x,conflict);
        for(std::uint64_t budget:{0ULL,1ULL,500ULL,10000ULL,8000000ULL}){
            auto db=f.clauses;
            const auto r=satsolv::functional_cuts(f,budget,[&](const Clause& c){assert(rup(db,c,f.variables));db.push_back(c);},[](){return false;});
            assert(r.work<=budget);
            if(budget==8000000){assert(r.definitions>0);assert(r.compositions>0);if(!conflict)assert(r.equivalences>0);}
            for(unsigned m=0;m<(1U<<f.variables);++m){
                Clause model;for(int v=1;v<=f.variables;++v)model.push_back((m&(1U<<(v-1)))?v:-v);
                if(model_satisfies(f,model)&&r.applied)assert(model_satisfies(r.formula,model));
            }
            satsolv::SolverConfig config;config.functional_cuts=true;config.functional_budget=budget;
            const auto solved=satsolv::Solver(config).solve(f);
            if(conflict)assert(solved.result==satsolv::SolveResult::Unsat);
            else assert(solved.result==satsolv::SolveResult::Sat&&model_satisfies(f,solved.model));
        }
    }
    Formula f{3,{{-1,-2},{1,2}}};gate(f,3,1,2,false);
    auto db=f.clauses;
    const auto r=satsolv::functional_cuts(f,8000000,[&](const Clause& c){assert(rup(db,c,f.variables));db.push_back(c);},[](){return false;});
    assert(r.units>0||r.equivalences>0);
    for(const int l:{0,2,std::numeric_limits<int>::min()}){
        bool rejected=false;
        try{(void)satsolv::functional_cuts(Formula{1,{{l}}},8000000,[](const Clause&){},[](){return false;});}
        catch(const std::invalid_argument&){rejected=true;}
        assert(rejected);
    }
    for(int limit=1;limit<15;++limit){
        auto original=assoc(true,false);auto clauses=original.clauses;int calls=0;
        const auto interrupted=satsolv::functional_cuts(original,8000000,[&](const Clause& c){assert(rup(clauses,c,original.variables));clauses.push_back(c);},[&](){return ++calls>=limit;});
        assert(interrupted.work<=8000000);
    }
}
}

int main() {
    verify_cuts();
    const auto sat=satsolv::parse_dimacs_text("p cnf 6 7\n-3 1 0\n-3 -2 0\n3 -1 2 0\n4 1 0\n4 -2 0\n-4 -1 2 0\n3 5 6 0\n");
    for (std::uint64_t budget:{0ULL,1ULL,16ULL,64ULL,1000ULL,4000000ULL}) {
        satsolv::SolverConfig config;config.congruence_budget=budget;
        const auto out=satsolv::Solver(config).solve(sat);
        assert(out.result==satsolv::SolveResult::Sat && model_satisfies(sat,out.model));
        assert(out.stats.congruence_work<=budget);
    }
    const auto contradiction=satsolv::parse_dimacs_text("p cnf 3 6\n-3 1 0\n-3 2 0\n3 -1 -2 0\n3 1 0\n3 2 0\n-3 -1 -2 0\n");
    for (std::uint64_t budget:{0ULL,1ULL,64ULL,4000000ULL}) {
        satsolv::SolverConfig config;config.congruence_budget=budget;
        assert(satsolv::Solver(config).solve(contradiction).result==satsolv::SolveResult::Unsat);
    }
    // Cancellation must fall back without a partial equivalence/model mapping.
    const auto interrupted=satsolv::simplify_congruence(sat,4000000,[](const std::vector<int>&){assert(false);},[](){return true;});
    assert(!interrupted.applied && interrupted.representatives.empty());
    // Reject malformed direct API input before signed-literal indexing.
    bool rejected=false;
    try { (void)satsolv::simplify_congruence(satsolv::Formula{1,{{-2147483647-1}}},4000000,[](const std::vector<int>&){},[](){return false;}); }
    catch(const std::invalid_argument&) { rejected=true; }
    assert(rejected);
    for (const auto& malformed : std::vector<satsolv::Formula>{{1,{{0}}},{1,{{2}}},{1,{{-2147483647-1}}},{-1,{}}}) {
        rejected=false;
        try { (void)satsolv::Solver().solve(malformed); }
        catch(const std::invalid_argument&) { rejected=true; }
        assert(rejected);
    }
    satsolv::Formula many_empty;many_empty.variables=1;many_empty.clauses.resize(1000001);
    const auto fallback=satsolv::simplify_congruence(many_empty,4000000,[](const std::vector<int>&){assert(false);},[](){return false;});
    assert(!fallback.applied && fallback.formula.clauses.empty());
    const auto empty=satsolv::Solver().solve(satsolv::parse_dimacs_text("p cnf 0 0\n"));
    assert(empty.result==satsolv::SolveResult::Sat);
    std::cout<<"PASS: congruence budgets, complementary models, interruption and empty graph\n";
}
