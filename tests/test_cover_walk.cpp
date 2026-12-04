#include "satsolv/local_walk.hpp"
#include <cassert>
#include <iostream>
#include <random>
using satsolv::Formula;
using satsolv::cover_walk;
bool verify(const Formula& f,const std::vector<int>& m){
    if(m.size()!=static_cast<std::size_t>(f.variables))return false;
    for(const auto& c:f.clauses){bool sat=false;for(int l:c)sat|=m[static_cast<std::size_t>((l<0?-l:l)-1)]==l;if(!sat)return false;}return true;
}
bool brute(const Formula& f){
    for(unsigned mask=0;mask<(1U<<f.variables);++mask){
        std::vector<int> m;for(int v=1;v<=f.variables;++v)m.push_back(mask&(1U<<(v-1))?v:-v);
        if(verify(f,m))return true;
    }
    return false;
}
int main(){
    const auto never=[](){return false;};
    Formula witness{3,{{1,2},{1,3},{2,3},{-1,-2},{-1,-3}}};
    const std::vector<std::int8_t> warm{0,1,0,0};
    const auto w=cover_walk(witness,warm,1,10000,never);
    assert(w.eligible&&w.walk.found&&verify(witness,w.walk.model)&&w.moves>=1&&w.evictions>=1);
    // Duplicate graph edge/cover literals, negative unit and global polarity.
    witness.clauses.push_back({-1,-2});witness.clauses.push_back({2,2,3});
    witness.clauses.push_back({-1,-1});
    auto x=cover_walk(witness,warm,1,10000,never);
    assert(x.eligible&&x.walk.found&&verify(witness,x.walk.model));
    witness.clauses.push_back({2,2,3});for(auto& row:witness.clauses)for(int& l:row)l=-l;
    x=cover_walk(witness,{0,0,1,1},1,10000,never);
    assert(x.eligible&&x.walk.found&&verify(witness,x.walk.model));
    Formula impossible{2,{{1},{2},{-1,-2}}};
    x=cover_walk(impossible,{0,1,1},1,10000,never);assert(x.eligible&&!x.walk.found&&x.walk.model.empty());
    Formula mixed{3,{{1,2,3},{-1,-2},{1,-3}}};
    assert(!cover_walk(mixed,warm,1,10000,never).eligible);
    assert(!cover_walk(witness,warm,1,10000,[](){return true;}).walk.found);
    for(std::uint64_t cap:{0ULL,1ULL,16ULL,64ULL,128ULL,256ULL,512ULL}){
        const auto q=cover_walk(witness,warm,1,cap,never);assert(q.walk.work<=cap);if(q.walk.found)assert(verify(witness,q.walk.model));
    }
    std::mt19937 rng(42042);unsigned solved=0;
    for(unsigned i=0;i<1000;++i){
        Formula f;f.variables=2+static_cast<int>(rng()%6U);
        std::vector<std::int8_t> phase(static_cast<std::size_t>(f.variables)+1,0);
        for(int v=1;v<=f.variables;++v)phase[static_cast<std::size_t>(v)]=static_cast<std::int8_t>(rng()%2U);
        f.clauses={{-1,-2},{1,2}};
        for(unsigned j=0;j<12;++j){
            std::vector<int> row;
            if(rng()%2U){
                for(unsigned k=0;k<1+rng()%4U;++k)row.push_back(1+static_cast<int>(rng()%static_cast<unsigned>(f.variables)));
            }else{
                row={-1-static_cast<int>(rng()%static_cast<unsigned>(f.variables)),-1-static_cast<int>(rng()%static_cast<unsigned>(f.variables))};
            }
            f.clauses.push_back(std::move(row));
        }
        const bool sat=brute(f);
        const auto a=cover_walk(f,phase,i,20000,never),b=cover_walk(f,phase,i,20000,never);
        assert(a.walk.work<=20000&&a.walk.work==b.walk.work&&a.walk.model==b.walk.model&&a.eligible==b.eligible&&a.moves==b.moves&&a.evictions==b.evictions);
        if(a.walk.found){assert(sat&&verify(f,a.walk.model));++solved;}else assert(a.walk.model.empty());
    }
    assert(solved>0);
    std::cout<<"PASS 1000 exhaustive-truth cover fixtures, "<<solved<<" checked models; deterministic replay and exchange witness\n";
}
