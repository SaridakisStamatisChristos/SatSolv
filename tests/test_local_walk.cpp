#include "satsolv/local_walk.hpp"
#include "satsolv/reduced_walk.hpp"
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
void reduced_tests(){
    using satsolv::walk_reduced_model;
    const auto never=[](){return false;};
    const Formula f{5,{{1,2},{-1,3},{-2,4},{-3,5},{-4,-5}}};
    const auto a=walk_reduced_model(f,nullptr,{},17,100000,100000,never);
    assert(a.found&&verify(f,a.model)&&a.eliminated>0);
    const Formula eq{4,{{1,2},{-1,-2},{-2,3},{2,-3},{3,4},{-3,-4}}};
    auto q=satsolv::simplify_congruence(eq,100000,[](const std::vector<int>&){},never);
    assert(q.applied&&q.equivalences>0);
    auto b=walk_reduced_model(eq,&q,{},17,100000,100000,never);
    assert(b.found&&verify(eq,b.model));
    // Deliberately inconsistent quotient: no trust is placed in its
    // satisfaction claim. All-false restored assignment cannot satisfy f.
    const Formula positive{2,{{1},{2}}};
    satsolv::CongruenceResult fake;
    fake.applied=true;fake.formula=Formula{2,{{-1}}};fake.representatives={0,1,1};
    auto x=walk_reduced_model(positive,&fake,{},17,100000,100000,never);
    assert(!x.found&&x.model.empty()&&x.rejected);
    auto invalid=fake;invalid.representatives[1]=0;
    assert(!walk_reduced_model(positive,&invalid,{},17,100000,100000,never).found);
    for(auto cap:{0ULL,1ULL,16ULL,128ULL}){
        auto y=walk_reduced_model(f,nullptr,{},17,cap,cap,never);
        assert(y.elimination_work<=cap&&y.walk_work<=cap);
        if(y.found)assert(verify(f,y.model));else assert(y.model.empty());
    }
    assert(!walk_reduced_model(f,nullptr,{},17,100000,100000,[]{return true;}).found);
    const Formula bad{2,{{1,2},{1,-2},{-1,2},{-1,-2}}};
    assert(!walk_reduced_model(bad,nullptr,{},17,100000,100000,never).found);
    std::mt19937 rng(18018);unsigned sats=0,models=0;
    for(unsigned i=0;i<800;++i){
        Formula f2;f2.variables=1+static_cast<int>(rng()%8U);
        for(unsigned j=0,m=rng()%25U;j<m;++j){
            std::vector<int> c;
            for(unsigned k=0,n=1+rng()%5U;k<n;++k){
                const int v=1+static_cast<int>(rng()%static_cast<unsigned>(f2.variables));
                c.push_back(rng()%2U?v:-v);
            }
            f2.clauses.push_back(std::move(c));
        }
        bool sat=truth(f2);sats+=sat;
        auto q2=satsolv::simplify_congruence(f2,10000,[](const std::vector<int>&){},never);
        auto u=walk_reduced_model(f2,&q2,{},i,16000,16000,never);
        auto v=walk_reduced_model(f2,&q2,{},i,16000,16000,never);
        assert(u.elimination_work<=16000&&u.walk_work<=16000&&u.found==v.found&&u.model==v.model);
        if(u.found){assert(sat&&verify(f2,u.model));++models;}else assert(u.model.empty());
    }
    assert(models>0&&models<=sats);
    std::cout<<"PASS reduced_walk 800 exhaustive-truth comparisons; SAT "<<sats<<"; found "<<models<<"; zero false models\n";
}
int main(){
    reduced_tests();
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
    std::cout<<"PASS local_walk 1200 exhaustive-truth comparisons; SAT "<<sats<<"; found "<<found<<"; zero false models\n";
}
