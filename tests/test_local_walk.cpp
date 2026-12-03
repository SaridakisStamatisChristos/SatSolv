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
    const auto c=walk_model(unsat,{},1,10000,never);
    assert(!c.found&&c.model.empty()&&c.work<=10000&&c.flips>0);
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
    Formula many;many.variables=64;
    for(int v=1;v<=64;v+=2)many.clauses.push_back({-v,-(v+1)});
    const std::vector<std::int8_t> bad(65,1),good(65,0),empty;
    const auto direct=walk_model(many,good,1,100000,never);
    assert(direct.found&&direct.flips==0&&direct.work>0);
    const auto first=walk_model(many,bad,1,direct.work,never);
    assert(!first.found);
    const auto portfolio=satsolv::walk_portfolio(many,bad,good,empty,1,2*direct.work,never);
    assert(portfolio.found&&portfolio.winner==2&&portfolio.lanes==2&&verify(many,portfolio.model)&&portfolio.work<=2*direct.work);
    const auto single=satsolv::walk_portfolio(many,good,good,good,1,100000,never);
    assert(single.found&&single.lanes==1&&single.model==direct.model&&single.work==direct.work);
    for(std::uint64_t cap:{0ULL,1ULL,16ULL,128ULL,1000ULL,10000ULL}){
        const auto p=satsolv::walk_portfolio(unsat,{0,0,0},{0,1,0},{0,0,1},1,cap,never);
        assert(!p.found&&p.model.empty()&&p.work<=cap&&p.lanes<=3);
    }
    for(int cut=1;cut<=8;++cut){
        int calls=0;
        const auto p=satsolv::walk_portfolio(unsat,{0,0,0},{0,1,0},{0,0,1},1,100000,[&](){return ++calls>=cut;});
        assert(!p.found&&p.model.empty()&&p.work<=100000&&calls>=cut);
    }
    std::mt19937 rng(17017);unsigned sats=0,found=0;
    for(unsigned i=0;i<1200;++i){
        Formula f;f.variables=1+static_cast<int>(rng()%8U);
        for(unsigned j=0,m=rng()%25U;j<m;++j){
            std::vector<int> c;
            for(unsigned k=0,n=1+rng()%5U;k<n;++k){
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
        const std::vector<std::int8_t> zeros(static_cast<std::size_t>(f.variables)+1,0);
        const std::vector<std::int8_t> ones(static_cast<std::size_t>(f.variables)+1,1);
        const auto p=satsolv::walk_portfolio(f,zeros,ones,{},i,16000,never);
        const auto q=satsolv::walk_portfolio(f,zeros,ones,{},i,16000,never);
        assert(p.work<=16000&&p.lanes<=2&&p.found==q.found&&p.model==q.model&&p.work==q.work&&p.winner==q.winner);
        if(p.found)assert(sat&&verify(f,p.model));else assert(p.model.empty());
    }
    assert(found>0&&found<=sats);
    std::cout<<"PASS local_walk 1200 exhaustive-truth comparisons; SAT "<<sats<<"; found "<<found<<"; zero false models\n";
}
