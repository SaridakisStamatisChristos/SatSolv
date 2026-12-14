#include "ipasir.h"
#include "satsolv/solver.hpp"
#include <algorithm>
#include <limits>
#include <set>
#include <vector>
namespace {
struct State{
    satsolv::Formula formula;
    std::vector<int> pending,assumptions,last_assumptions,model;
    std::set<std::vector<int>> learned;
    std::size_t cache_literals=0;
    int status=0;bool invalid=false;
    void* terminate_state=nullptr;int (*terminate)(void*)=nullptr;
    void* learn_state=nullptr;int max_length=0;void (*learn)(void*,int*)=nullptr;
    void invalidate(){status=0;model.clear();last_assumptions.clear();}
    bool valid_literal(int l){
        if(!l||l==std::numeric_limits<int>::min())return false;
        const int v=l<0?-l:l;
        if(v>std::numeric_limits<int>::max()/2)return false;
        formula.variables=std::max(formula.variables,v);return true;
    }
};
State* get(void* p){return static_cast<State*>(p);}
}
extern "C" {
const char* ipasir_signature(void){return "SatSolv incremental guarded-learning 0.3";}
void* ipasir_init(void){try{return new State;}catch(...){return nullptr;}}
void ipasir_release(void* solver){delete get(solver);}
void ipasir_add(void* solver,int lit){
    auto* s=get(solver);if(!s||s->invalid)return;
    try{
        s->invalidate();
        if(lit==0){s->formula.clauses.push_back(std::move(s->pending));s->pending.clear();}
        else if(s->valid_literal(lit))s->pending.push_back(lit);
        else s->invalid=true;
    }catch(...){s->invalid=true;}
}
void ipasir_assume(void* solver,int lit){
    auto* s=get(solver);if(!s||s->invalid)return;
    try{s->invalidate();if(s->valid_literal(lit))s->assumptions.push_back(lit);else s->invalid=true;}
    catch(...){s->invalid=true;}
}
int ipasir_solve(void* solver){
    auto* s=get(solver);if(!s)return 0;
    s->invalidate();
    auto assumptions=std::move(s->assumptions);s->assumptions.clear();
    if(s->invalid||!s->pending.empty())return 0;
    try{
        auto f=s->formula;
        for(const auto& c:s->learned)f.clauses.push_back(c);
        for(int l:assumptions)f.clauses.push_back({l});
        satsolv::SolverConfig c;
        // Resolution-only engine: guarded learnt clauses are consequences
        // of the persistent input, not just of an existential rewrite.
        c.congruence=false;c.fast_core=true;c.fast_bcp=true;c.literal_cache=true;
        c.deep_minimize=true;c.binary_minimize=true;
        if(s->terminate)c.stop_requested=[s](){return s->terminate(s->terminate_state)!=0;};
        c.learned_callback=[&](const std::vector<int>& row){
            const bool small=assumptions.size()<=64&&row.size()<=64-assumptions.size();
            if(!small&&!s->learn)return;
            auto guard=row;
            for(int a:assumptions)guard.push_back(-a);
            std::sort(guard.begin(),guard.end());guard.erase(std::unique(guard.begin(),guard.end()),guard.end());
            for(int l:guard)if(std::binary_search(guard.begin(),guard.end(),-l))return;
            if(guard.size()<=64&&s->learned.size()<4096&&guard.size()<=262144-s->cache_literals){
                const auto [it,inserted]=s->learned.insert(guard);
                if(inserted)s->cache_literals+=it->size();
            }
            if(s->learn&&s->max_length>=0&&guard.size()<=static_cast<std::size_t>(s->max_length)){
                guard.push_back(0);s->learn(s->learn_state,guard.data());
            }
        };
        auto r=satsolv::Solver(c).solve(f);
        if(r.result==satsolv::SolveResult::Sat){s->model=std::move(r.model);s->status=10;}
        else if(r.result==satsolv::SolveResult::Unsat){s->last_assumptions=std::move(assumptions);s->status=20;}
        return s->status;
    }catch(...){s->invalidate();return 0;}
}
int ipasir_val(void* solver,int lit){
    const auto* s=get(solver);
    if(!s||s->status!=10||!lit||lit==std::numeric_limits<int>::min())return 0;
    const auto v=static_cast<std::size_t>(lit<0?-lit:lit);
    return v>s->model.size()?0:s->model[v-1];
}
int ipasir_failed(void* solver,int lit){
    const auto* s=get(solver);
    // Full assumption set is a valid, non-minimal UNSAT core. No claim
    // of minimality or per-assumption necessity is made.
    return s&&s->status==20&&std::find(s->last_assumptions.begin(),s->last_assumptions.end(),lit)!=s->last_assumptions.end()?1:0;
}
void ipasir_set_terminate(void* solver,void* state,int (*terminate)(void*)){
    auto* s=get(solver);if(s){s->terminate_state=state;s->terminate=terminate;}
}
void ipasir_set_learn(void* solver,void* state,int length,void (*learn)(void*,int*)){
    auto* s=get(solver);if(s){s->learn_state=state;s->max_length=length;s->learn=learn;}
}
}
