#include "satsolv/local_walk.hpp"
#include "satsolv/persistent_walk.hpp"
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
    }
    assert(found>0&&found<=sats);
    {
        satsolv::PersistentWalk p(unsat,1),q(unsat,1);
        std::uint64_t previous=0;
        for(std::uint64_t cap:{1000ULL,2000ULL,4000ULL,8000ULL}){
            const auto x=p.advance({},cap,never),y=q.advance({},cap,never);
            assert(!x.found&&!y.found&&x.work<=cap&&x.work==y.work&&x.flips==y.flips);
            assert(x.flips>previous);previous=x.flips;
        }
        satsolv::PersistentWalk r(flip,1);
        const auto z=r.advance({1,1,1},10000,never);
        assert(z.found&&verify(flip,z.model)&&z.flips>0);
        const auto before=p.work();
        assert(p.advance({},before,never).work==before);
        assert(p.advance({},before+10000,[](){return true;}).work==before);
        const Formula malformed{1,{{0}}};
        satsolv::PersistentWalk invalid(malformed,1);
        assert(!invalid.advance({},10000,never).found&&invalid.finished());
    }
    unsigned persistent_found=0;
    for(unsigned i=0;i<400;++i){
        Formula f;f.variables=1+static_cast<int>(rng()%8U);
        for(unsigned j=0,m=rng()%25U;j<m;++j){
            std::vector<int> c;
            for(unsigned k=0,n=1+rng()%5U;k<n;++k){
                const int v=1+static_cast<int>(rng()%static_cast<unsigned>(f.variables));
                c.push_back(rng()%2U?v:-v);
            }
            f.clauses.push_back(std::move(c));
        }
        satsolv::PersistentWalk p(f,i),q(f,i);
        for(std::uint64_t cap:{2000ULL,4000ULL,8000ULL,16000ULL}){
            auto x=p.advance({},cap,never),y=q.advance({},cap,never);
            assert(x.work<=cap&&x.work==y.work&&x.flips==y.flips&&x.model==y.model&&x.found==y.found);
            assert(p.hint()==q.hint()&&p.revision()==q.revision());
            if(x.found){assert(truth(f)&&verify(f,x.model));++persistent_found;break;}
            assert(x.model.empty());
        }
    }
    assert(persistent_found>0);
    std::cout<<"PASS persistent walk 400 deterministic truth comparisons and resume/cap witnesses\n";
    std::cout<<"PASS local_walk 1200 exhaustive-truth comparisons; SAT "<<sats<<"; found "<<found<<"; zero false models\n";
}
