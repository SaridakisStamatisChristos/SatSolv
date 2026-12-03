#include "satsolv/local_walk.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <vector>
using satsolv::Formula;
using satsolv::walk_model;
bool verify(const Formula& f,const std::vector<int>& m){
    if(m.size()!=static_cast<std::size_t>(f.variables))return false;
    for(int v=1;v<=f.variables;++v)
        if(m[static_cast<std::size_t>(v-1)]!=v&&m[static_cast<std::size_t>(v-1)]!=-v)return false;
    for(const auto& c:f.clauses){
        bool sat=false;
        for(int l:c){const int v=l<0?-l:l;if(m[static_cast<std::size_t>(v-1)]==l)sat=true;}
        if(!sat)return false;
    }
    return true;
}
bool truth(const Formula& f){
    for(unsigned a=0;a<(1U<<f.variables);++a){
        std::vector<int> m;
        for(int v=1;v<=f.variables;++v)m.push_back(a&(1U<<(v-1))?v:-v);
        if(verify(f,m))return true;
    }
    return false;
}
int main(){
    const auto never=[](){return false;};
    const Formula chain{4,{{1,1},{-1,2},{-2,3},{-3,4},{-4,4}}};
    const auto a=walk_model(chain,{},1,10000,never);
    assert(a.found&&verify(chain,a.model)&&a.fixed==4&&a.flips==0);
    const Formula flip{2,{{-1,-2},{1,2},{1,1,-1}}};
    const auto b=walk_model(flip,{1,1,1},1,10000,never);
    assert(b.found&&verify(flip,b.model)&&b.flips>0);
    const Formula unsat{2,{{1,2},{1,-2},{-1,2},{-1,-2}}};
    const auto unsat_result=walk_model(unsat,{},1,10000,never);
    assert(!unsat_result.found&&unsat_result.model.empty()&&unsat_result.work<=10000&&unsat_result.flips>0);
    assert(walk_model(Formula{0,{}},{},1,100,never).found);
    for(const auto& f:{Formula{0,{{}}},Formula{1,{{1},{-1}}},Formula{1,{{0}}},Formula{1,{{std::numeric_limits<int>::min()}}}}){
        const auto x=walk_model(f,{},1,10000,never);assert(!x.found&&x.model.empty());
    }
    for(std::uint64_t cap:{0ULL,1ULL,16ULL,128ULL,1000ULL}){
        const auto x=walk_model(unsat,{},1,cap,never);
        assert(x.work<=cap&&!x.found&&x.model.empty());
    }
    for(int cut=1;cut<=5;++cut){
        int calls=0;
        const auto x=walk_model(unsat,{},1,100000,[&](){return ++calls>=cut;});
        assert(!x.found&&x.model.empty()&&calls>=cut);
    }
    const Formula plateau{2,{{1,2},{-1,2},{1,-2}}};
    const auto pair=satsolv::walk_model(plateau,{0,0,0},1,10000,never,{true,true,true,true,0});
    assert(pair.found&&verify(plateau,pair.model)&&pair.pair_moves==1&&pair.pair_attempts>0&&pair.score_checks>0);
    // A nonunit inconsistent component plus an independently improvable
    // component ensures a failed run can still produce a real best hint.
    const Formula hint_formula{4,{{1,2},{1,-2},{-1,2},{-1,-2},{3,4},{3,-4}}};
    const auto hint=walk_model(hint_formula,{0,0,0,0,0},1,20000,never,{true,true,true,true,0});
    assert(!hint.found&&hint.model.empty()&&!hint.best_phase.empty()&&hint.hint_unsat<hint.initial_unsat);
    auto check_hint=[](const Formula& f,const satsolv::LocalWalkResult& p){
        if(p.best_phase.empty())return;
        assert(p.best_phase.size()==static_cast<std::size_t>(f.variables)+1);
        std::uint64_t bad=0;
        for(const auto& row:f.clauses){
            bool sat=false;
            for(int l:row){const int v=l<0?-l:l;const auto phase=p.best_phase[static_cast<std::size_t>(v)];assert(phase==0||phase==1);sat|=(phase!=0)==(l>0);}
            if(!sat)++bad;
        }
        assert(bad==p.hint_unsat&&p.hint_unsat<p.initial_unsat);
    };
    check_hint(hint_formula,hint);
    // Force more than one activation batch; all clauses must be checked
    // before acceptance, not merely the current active relaxation.
    Formula progressive;progressive.variables=80;
    for(int v=1;v<=80;v+=2)progressive.clauses.push_back({v,v+1});
    const std::vector<std::int8_t> all_false(81,0);
    const auto activated=walk_model(progressive,all_false,1,100000,never,{true,true,true,true,0,true});
    assert(activated.found&&verify(progressive,activated.model)&&activated.activation_rounds>=2&&activated.activated_clauses==40);
    check_hint(progressive,activated);
    for(std::uint64_t cap:{0ULL,1ULL,16ULL,128ULL,1000ULL,10000ULL}){
        const auto p=walk_model(hint_formula,{0,0,0,0,0},1,cap,never,{true,true,true,true,0});
        assert(p.work<=cap&&!p.found&&p.model.empty());check_hint(hint_formula,p);
    }
    for(int cut=1;cut<=8;++cut){
        int calls=0;
        const auto p=walk_model(hint_formula,{0,0,0,0,0},1,100000,[&](){return ++calls>=cut;},{true,true,true,true,0});
        assert(!p.found&&p.model.empty()&&calls>=cut);check_hint(hint_formula,p);
    }
    std::mt19937 rng(17017);unsigned sats=0,found=0;std::uint64_t oracle_checks=0;
    for(unsigned i=0;i<1200;++i){
        Formula f;f.variables=1+static_cast<int>(rng()%8U);
        for(unsigned j=0,m=static_cast<unsigned>(rng()%25U);j<m;++j){
            std::vector<int> c;
            for(unsigned k=0,n=1U+static_cast<unsigned>(rng()%5U);k<n;++k){
                const int v=1+static_cast<int>(rng()%static_cast<unsigned>(f.variables));
                c.push_back(rng()%2U?v:-v);
            }
            f.clauses.push_back(std::move(c));
        }
        const bool sat=truth(f);sats+=sat;
        const auto x=walk_model(f,{},i,16000,never);
        const auto y=walk_model(f,{},i,16000,never);
        assert(x.work<=16000&&x.found==y.found&&x.model==y.model&&x.work==y.work&&x.flips==y.flips);
        if(x.found){assert(sat&&verify(f,x.model));++found;}else assert(x.model.empty());
        for(unsigned mode=1;mode<16;++mode){
            const satsolv::LocalWalkOptions options{(mode&1U)!=0,(mode&2U)!=0,(mode&4U)!=0,(mode&1U)!=0,0,(mode&8U)!=0};
            const auto p=walk_model(f,{},i,16000,never,options);
            const auto q=walk_model(f,{},i,16000,never,options);
            assert(p.work<=16000&&p.found==q.found&&p.model==q.model&&p.work==q.work&&p.best_phase==q.best_phase);
            if(p.found)assert(sat&&verify(f,p.model));else assert(p.model.empty());
            // Random cases may contain duplicates: the score objective is
            // normalized and duplicate clauses remain separate; tautologies
            // never contribute to unsatisfied count.
            check_hint(f,p);oracle_checks+=p.score_checks;
        }
    }
    assert(found>0&&found<=sats&&oracle_checks>0);
    std::cout<<"PASS v26-v28: 18000 option-combination comparisons, "<<oracle_checks<<" independent score recomputations\n";
    std::cout<<"PASS local_walk 1200 exhaustive-truth comparisons; SAT "<<sats<<"; found "<<found<<"; zero false models\n";
}
