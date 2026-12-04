#include "satsolv/local_walk.hpp"
#include <cassert>
#include <iostream>
#include <random>
using satsolv::Formula;
using satsolv::exact_cover;
bool verifies(const Formula& f,const std::vector<int>& m){
    if(m.size()!=static_cast<std::size_t>(f.variables))return false;
    for(const auto& c:f.clauses){bool sat=false;for(int l:c)sat|=m[static_cast<std::size_t>((l<0?-l:l)-1)]==l;if(!sat)return false;}return true;
}
bool brute(const Formula& f){
    for(unsigned mask=0;mask<(1U<<f.variables);++mask){
        std::vector<int> model;for(int v=1;v<=f.variables;++v)model.push_back(mask&(1U<<(v-1))?v:-v);
        if(verifies(f,model))return true;
    }
    return false;
}
int main(){
    const auto never=[](){return false;};
    Formula witness{4,{{1,2},{3,4},{-1,-3},{-1,-4}}};
    const std::vector<std::int8_t> p{0,1,0,0,0};
    auto a=exact_cover(witness,p,1,100000,false,never,never);
    assert(a.eligible&&a.walk.found&&verifies(witness,a.walk.model)&&a.exclusions>0&&a.forced>0);
    for(auto& row:witness.clauses)for(int& l:row)l=-l;
    a=exact_cover(witness,{0,0,1,1,1},1,100000,false,never,never);
    assert(a.eligible&&a.walk.found&&verifies(witness,a.walk.model));
    // Selecting 1 leaves two forced mutually incompatible items, but
    // neither row is initially wiped out. Extra covered rows make 1
    // attractive, forcing real backtracking rather than support pruning.
    Formula rollback{7,{{1,2},{3,4},{5,6},{-1,-3},{-1,-5},{-4,-6}}};
    for(unsigned i=0;i<8;++i)rollback.clauses.push_back({1,7});
    a=exact_cover(rollback,{0,1,0,0,0,0,0,0},1,100000,false,never,never);
    assert(a.eligible&&a.walk.found&&verifies(rollback,a.walk.model)&&a.backtracks>0);
    // The damage cone releases 3, but not the indirectly conflicting
    // selected item 5. Fixing 5 makes the restricted attempt impossible.
    // The unrestricted retry must drop 5 and recover the real model.
    Formula release{5,{{1,2},{3,4},{-1,-3},{-2,-3},{-4,-5}}};
    a=exact_cover(release,{0,0,0,1,0,1},1,100000,true,never,[](){return true;});
    assert(a.eligible&&a.walk.found&&verifies(release,a.walk.model)&&a.restricted_fixed==1&&a.attempts==2&&!a.restricted_found&&!a.hint_found&&!a.exhausted);
    Formula contradiction{2,{{1},{2},{-1,-2}}};
    a=exact_cover(contradiction,{0,1,1},1,100000,false,never,never);
    assert(a.eligible&&a.exhausted&&!a.walk.found&&a.walk.model.empty());
    Formula mixed{3,{{1,2,3},{-1,-2},{1,-3}}};
    assert(!exact_cover(mixed,p,1,100000,false,never,never).eligible);
    assert(!exact_cover(witness,p,1,100000,false,[](){return true;},never).walk.found);
    for(std::uint64_t cap:{0ULL,1ULL,16ULL,64ULL,128ULL,256ULL,512ULL}){
        auto x=exact_cover(witness,p,1,cap,true,never,never);
        assert(x.walk.work<=cap);if(x.walk.found)assert(verifies(witness,x.walk.model));
    }
    std::mt19937 rng(43043);unsigned sat_count=0,unsat_count=0,backtracked=0,exclusions=0;
    for(unsigned i=0;i<1200;++i){
        Formula f;f.variables=2+static_cast<int>(rng()%7U);
        std::vector<std::int8_t> phase(static_cast<std::size_t>(f.variables)+1,0);
        for(int v=1;v<=f.variables;++v)phase[static_cast<std::size_t>(v)]=static_cast<std::int8_t>(rng()%2U);
        f.clauses={{-1,-2},{1,2}};
        for(unsigned j=0;j<15;++j){
            std::vector<int> row;
            if(rng()%2U){
                const unsigned width=1+static_cast<unsigned>(rng()%4U);
                for(unsigned k=0;k<width;++k)row.push_back(1+static_cast<int>(rng()%static_cast<unsigned>(f.variables)));
            }else{
                row={-1-static_cast<int>(rng()%static_cast<unsigned>(f.variables)),-1-static_cast<int>(rng()%static_cast<unsigned>(f.variables))};
            }
            f.clauses.push_back(std::move(row));
        }
        if(i%2)for(auto& row:f.clauses)for(int& l:row)l=-l;
        const bool sat=brute(f);
        const auto x=exact_cover(f,phase,i,1000000,false,never,never),y=exact_cover(f,phase,i,1000000,false,never,never);
        assert(x.eligible&&x.walk.work<=1000000&&x.walk.work==y.walk.work&&x.walk.model==y.walk.model&&x.exhausted==y.exhausted);
        assert(x.walk.found==sat&&x.exhausted==!sat);
        if(sat){assert(verifies(f,x.walk.model));++sat_count;}else{assert(x.walk.model.empty());++unsat_count;}
        if(x.backtracks)++backtracked;
        if(x.exclusions)++exclusions;
        if(i<96){
            const auto g=exact_cover(f,phase,i,50000,true,never,never);
            assert(g.walk.work<=50000&&g.hint_work<=g.walk.work);
            if(g.walk.found)assert(sat&&verifies(f,g.walk.model));
            if(g.exhausted)assert(!sat);
        }
    }
    assert(sat_count&&unsat_count); // Dedicated witnesses require both mechanisms to fire.
    std::cout<<"PASS 1200 exhaustive exact-cover truth fixtures; SAT="<<sat_count<<" UNSAT="<<unsat_count
        <<" backtracked="<<backtracked<<" excluded="<<exclusions<<"; 96 guided checks\n";
}
