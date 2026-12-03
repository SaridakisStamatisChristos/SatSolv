#include "satsolv/sweep.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>
using satsolv::Formula;
using Clause=std::vector<int>;
using satsolv::sweep_equivalences;
bool rup(const std::vector<Clause>& db,const Clause& c,int n){
    std::vector<int> a(static_cast<std::size_t>(n)+1,-1);
    auto set=[&](int l){const auto v=static_cast<std::size_t>(l<0?-l:l);const int b=l>0?1:0;if(a[v]>=0)return a[v]==b;a[v]=b;return true;};
    for(int l:c)if(!set(-l))return true;
    bool change=true;
    while(change){change=false;for(const auto& row:db){int last=0,count=0;bool sat=false;for(int l:row){const auto v=static_cast<std::size_t>(l<0?-l:l);if(a[v]<0){last=l;++count;}else if((a[v]!=0)==(l>0)){sat=true;break;}}if(sat)continue;if(!count)return true;if(count==1){if(!set(last))return true;change=true;}}}
    return false;
}
bool sat(const Formula& f,unsigned mask){for(const auto& row:f.clauses){bool ok=false;for(int l:row){const auto v=static_cast<unsigned>(l<0?-l:l);ok|=(((mask>>(v-1))&1U)!=0)==(l>0);}if(!ok)return false;}return true;}
void check(const Formula& f,const satsolv::SweepResult& r){
    auto db=f.clauses;for(const auto& c:r.additions){assert(rup(db,c,f.variables));db.push_back(c);}
    for(unsigned m=0;m<(1U<<f.variables);++m)if(sat(f,m))for(auto [a,b]:r.equivalences){auto val=[&](int l){return (((m>>(static_cast<unsigned>(l<0?-l:l)-1))&1U)!=0)==(l>0);};assert(val(a)==val(b));}
}
int main(){const auto never=[](){return false;};
    Formula f{4,{{1,2,-3},{1,-2,3},{-1,2,3},{-1,-2,-3},{1,2,-4},{1,-2,4},{-1,2,4},{-1,-2,-4}}};
    const auto a=sweep_equivalences(f,3000000,never);check(f,a);
    assert(!a.equivalences.empty()&&a.additions.size()>=6&&a.samples>=4);
    for(std::uint64_t cap:{0ULL,1ULL,32ULL,128ULL,1000ULL,10000ULL}){const auto x=sweep_equivalences(f,cap,never);assert(x.work<=cap);check(f,x);}
    for(int cut=1;cut<=5;++cut){int calls=0;const auto x=sweep_equivalences(f,3000000,[&](){return ++calls>=cut;});check(f,x);}
    std::mt19937 rng(30030);unsigned proved=0;std::uint64_t records=0;
    for(unsigned i=0;i<1000;++i){Formula g;g.variables=2+static_cast<int>(rng()%7U);for(unsigned j=0,m=static_cast<unsigned>(rng()%24U);j<m;++j){Clause row;std::vector<bool> used(static_cast<std::size_t>(g.variables)+1,false);for(unsigned k=0,w=1U+static_cast<unsigned>(rng()%5U);k<w;++k){const int v=1+static_cast<int>(rng()%static_cast<unsigned>(g.variables));if(!used[static_cast<std::size_t>(v)]){used[static_cast<std::size_t>(v)]=true;row.push_back(rng()%2U?v:-v);}}g.clauses.push_back(std::move(row));}const auto x=sweep_equivalences(g,300000,never),y=sweep_equivalences(g,300000,never);assert(x.work<=300000&&x.work==y.work&&x.additions==y.additions&&x.equivalences==y.equivalences);check(g,x);proved+=static_cast<unsigned>(x.equivalences.size());records+=x.additions.size();}
    std::cout<<"PASS clausal sweep: 1000 exhaustive formulas, "<<proved<<" random equivalences, "<<records<<" independently replayed clauses; split witness passed\n";
}
