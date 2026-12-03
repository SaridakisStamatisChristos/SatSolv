#include "satsolv/local_walk.hpp"
#include <cassert>
#include <iostream>
#include <random>
using satsolv::Formula;
using satsolv::repair_model;
using satsolv::walk_model;
bool verify(const Formula& f,const std::vector<int>& m){if(m.size()!=static_cast<std::size_t>(f.variables))return false;for(const auto& c:f.clauses){bool sat=false;for(int l:c)sat|=m[static_cast<std::size_t>((l<0?-l:l)-1)]==l;if(!sat)return false;}return true;}
int main(){const auto never=[](){return false;};
    Formula witness{3,{{1,2},{-1,2},{1,-2},{-2,3}}};
    const std::vector<std::int8_t> hint(4,0);
    const auto w=repair_model(witness,hint,10000,never);assert(w.found&&verify(witness,w.model)&&w.repair_variables==3);
    Formula impossible{2,{{1,2},{-1,2},{1,-2},{-1,-2}}};
    const auto no=repair_model(impossible,{0,0,0},10000,never);assert(!no.found&&no.model.empty());
    for(std::uint64_t cap:{0ULL,1ULL,8ULL,32ULL,128ULL}){const auto q=repair_model(witness,hint,cap,never);assert(q.work<=cap);if(q.found)assert(verify(witness,q.model));}
    assert(!repair_model(witness,{0,0},10000,never).found);
    assert(!repair_model(witness,{0,0,-1,0},10000,never).found);
    assert(!repair_model(witness,hint,10000,[](){return true;}).found);
    std::mt19937 rng(38040);unsigned found=0;
    for(unsigned i=0;i<1000;++i){Formula f;f.variables=1+static_cast<int>(rng()%7U);std::vector<std::int8_t> p(static_cast<std::size_t>(f.variables)+1,0);
        for(int v=1;v<=f.variables;++v)p[static_cast<std::size_t>(v)]=static_cast<std::int8_t>(rng()%2U);
        for(unsigned j=0,m=static_cast<unsigned>(rng()%25U);j<m;++j){std::vector<int> c;for(unsigned k=0,n=static_cast<unsigned>(rng()%5U);k<n;++k){const int v=1+static_cast<int>(rng()%static_cast<unsigned>(f.variables));c.push_back(rng()%2U?v:-v);}f.clauses.push_back(std::move(c));}
        bool sat=false;for(unsigned mask=0;mask<(1U<<f.variables);++mask){std::vector<int> model;for(int v=1;v<=f.variables;++v)model.push_back(mask&(1U<<(v-1))?v:-v);sat|=verify(f,model);}
        const auto x=repair_model(f,p,50000,never),y=repair_model(f,p,50000,never);assert(x.work<=50000&&x.found==y.found&&x.model==y.model&&x.work==y.work);
        if(x.found){assert(sat&&verify(f,x.model));++found;}else assert(x.model.empty());
        for(unsigned mode=1;mode<4;++mode){satsolv::LocalWalkOptions o;o.repair=(mode&1U)!=0;o.probabilistic=(mode&2U)!=0;
            const auto a=walk_model(f,p,i,16000,never,o),b=walk_model(f,p,i,16000,never,o);
            assert(a.work<=16000&&a.work==b.work&&a.model==b.model&&a.found==b.found);
            if(a.found)assert(sat&&verify(f,a.model));else assert(a.model.empty());
        }
    }
    assert(found>0);std::cout<<"PASS 1000 neighborhood truth fixtures and 3000 option comparisons; "<<found<<" repaired models\n";
}
