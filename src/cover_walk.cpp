#include "satsolv/local_walk.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace satsolv {
namespace {
using U=std::uint32_t;
using Id=std::size_t;
constexpr U absent=std::numeric_limits<U>::max();
Id variable(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
struct Stop {};
struct Random {
    std::uint64_t state;
    std::uint64_t draw(){
        state+=0x9e3779b97f4a7c15ULL;auto x=state;
        x=(x^(x>>30U))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27U))*0x94d049bb133111ebULL;
        return x^(x>>31U);
    }
    Id pick(Id n){return static_cast<Id>(draw()%n);}
};
struct Score { std::int64_t weighted=0, raw=0; Id evicted=0; };
class Search {
    const Formula& formula;
    const std::vector<std::int8_t>& phase;
    CoverWalkResult& out;
    const std::uint64_t budget;
    const std::function<bool()>& interrupted;
    Random rng;
    std::uint64_t next_poll=0;
    bool invert=false;
    Id n=0;
    std::vector<std::vector<U>> covers, incidence, graph;
    std::vector<std::uint8_t> selected, forbidden;
    std::vector<U> count, weight, pos, bad, order;
    std::vector<std::int32_t> delta;
    std::vector<std::uint8_t> marked;
    std::vector<U> touched;
    std::vector<std::uint64_t> tabu;
    void take(std::uint64_t k=1){
        if(k>budget-out.walk.work)throw Stop{};
        out.walk.work+=k;
        if(out.walk.work>=next_poll){
            next_poll=out.walk.work+std::min<std::uint64_t>(4096,std::numeric_limits<std::uint64_t>::max()-out.walk.work);
            if(interrupted())throw Stop{};
        }
    }
    void dedup(std::vector<U>& row){
        take(static_cast<std::uint64_t>(row.size())*(1+std::bit_width(row.size())));
        std::sort(row.begin(),row.end());row.erase(std::unique(row.begin(),row.end()),row.end());
    }
    bool recognize(){
        // Scan before allocating graph storage. Both global polarities are
        // supported; a mixed-polarity row is outside this exact class.
        bool positive=true,negative=true;
        Id pos_rows=0,neg_rows=0,pos_edges=0,neg_edges=0;
        std::uint64_t literals=0;
        for(const auto& row:formula.clauses){
            take(1+row.size());
            if(row.empty()||row.size()>4096||row.size()>4000000-literals)return false;
            literals+=row.size();
            bool p=true,m=true;
            for(int l:row){if(!l||variable(l)>n)return false;p&=l>0;m&=l<0;}
            if(!p&&!m)return false;
            if(p){++pos_rows;if(row.size()<=2)++neg_edges;else negative=false;}
            if(m){++neg_rows;if(row.size()<=2)++pos_edges;else positive=false;}
            if(!positive&&!negative)return false;
        }
        if(positive&&pos_rows&&pos_edges)invert=false;
        else if(negative&&neg_rows&&neg_edges)invert=true;
        else return false;
        take(4*(n+1)+formula.clauses.size());
        incidence.resize(n+1);graph.resize(n+1);forbidden.assign(n+1,0);
        Id edges=0;
        for(const auto& row:formula.clauses){
            take(1+row.size());
            if((row.front()>0)!=invert){
                std::vector<U> clean;clean.reserve(row.size());
                for(int l:row)clean.push_back(static_cast<U>(variable(l)));
                dedup(clean);
                const auto cid=static_cast<U>(covers.size());
                for(U v:clean){take();incidence[v].push_back(cid);}
                covers.push_back(std::move(clean));
            }else{
                const auto v=static_cast<U>(variable(row.front()));
                const auto u=static_cast<U>(variable(row.back()));
                if(row.size()==1||v==u)forbidden[v]=1;
                else{graph[v].push_back(u);graph[u].push_back(v);++edges;}
            }
        }
        for(auto& row:graph){take();dedup(row);}
        if(!edges||covers.empty())return false;
        out.eligible=true;return true;
    }
    void add_bad(U c){
        if(pos[c]!=absent)throw std::logic_error("duplicate uncovered row");
        pos[c]=static_cast<U>(bad.size());bad.push_back(c);
    }
    void remove_bad(U c){
        if(pos[c]==absent)throw std::logic_error("missing uncovered row");
        const auto i=pos[c],last=bad.back();
        bad[i]=last;pos[last]=i;bad.pop_back();pos[c]=absent;
    }
    void insert(U v){
        if(selected[v]||forbidden[v])throw std::logic_error("invalid cover insertion");
        for(U c:incidence[v]){take();if(count[c]++==0)remove_bad(c);}
        selected[v]=1;
    }
    void erase(U v){
        if(!selected[v])throw std::logic_error("invalid cover removal");
        for(U c:incidence[v]){take();if(!count[c])throw std::logic_error("cover count");if(--count[c]==0)add_bad(c);}
        selected[v]=0;
    }
    bool compatible(U v){
        if(forbidden[v]||selected[v]||incidence[v].empty())return false;
        for(U u:graph[v]){take();if(selected[u])return false;}
        return true;
    }
    void initialize(bool warm){
        take(3*(n+1)+3*covers.size());
        selected.assign(n+1,0);tabu.assign(n+1,0);
        count.assign(covers.size(),0);pos.assign(covers.size(),absent);bad.clear();
        for(Id c=0;c<covers.size();++c)add_bad(static_cast<U>(c));
        order.resize(n);std::iota(order.begin(),order.end(),U{1});
        for(Id i=order.size();i>1;--i){take();std::swap(order[i-1],order[rng.pick(i)]);}
        if(warm)for(U v:order){
            take();if(v<phase.size()&&phase[v]==static_cast<std::int8_t>(invert?0:1)&&compatible(v))insert(v);
        }
        for(U v:order){take();if(compatible(v))insert(v);}
    }
    void change(U c,std::int32_t d){
        take();if(!marked[c]){marked[c]=1;touched.push_back(c);}
        delta[c]+=d;
    }
    Score score(U v){
        Score s;
        for(U c:incidence[v])change(c,1);
        for(U u:graph[v]){
            take();if(!selected[u])continue;
            ++s.evicted;for(U c:incidence[u])change(c,-1);
        }
        for(U c:touched){
            take();const auto after=static_cast<std::int64_t>(count[c])+delta[c];
            if(after<0)throw std::logic_error("cover exchange count");
            const auto diff=static_cast<std::int64_t>(after==0)-static_cast<std::int64_t>(count[c]==0);
            s.raw+=diff;s.weighted+=diff*weight[c];
            delta[c]=0;marked[c]=0;
        }
        touched.clear();++out.candidates;return s;
    }
    void exchange(U v){
        // All selected conflicting neighbors must be removed, not just
        // one. Each completed state is independent in the conflict graph.
        for(U u:graph[v]){
            take();if(!selected[u])continue;erase(u);++out.evictions;++out.walk.flips;
            tabu[u]=out.moves+4+rng.pick(8);
        }
        insert(v);++out.moves;++out.walk.flips;
    }
    bool accept(){
        // Independently verify the original input, not the structural view
        // or incremental scores. No partial or reduced model is returned.
        take(n+1);std::vector<int> model;model.reserve(n);
        for(Id v=1;v<=n;++v){const auto l=static_cast<int>(v);model.push_back((selected[v]!=0)!=invert?l:-l);}
        for(const auto& row:formula.clauses){
            take(1+row.size());bool sat=false;
            for(int l:row)if(model[variable(l)-1]==l){sat=true;break;}
            if(!sat)return false;
        }
        if(interrupted())return false;
        out.walk.model=std::move(model);out.walk.found=true;out.walk.best_unsat=0;return true;
    }
public:
    Search(const Formula& f,const std::vector<std::int8_t>& p,CoverWalkResult& o,
        std::uint64_t seed,std::uint64_t cap,const std::function<bool()>& stop):
        formula(f),phase(p),out(o),budget(cap),interrupted(stop),rng{seed},n(static_cast<Id>(f.variables)){}
    void run(){
        if(!recognize())return;
        take(4*covers.size());
        weight.assign(covers.size(),1);delta.assign(covers.size(),0);marked.assign(covers.size(),0);
        initialize(true);out.walk.initial_unsat=out.walk.best_unsat=bad.size();
        std::uint64_t stale=0;
        std::vector<U> candidates;
        while(!bad.empty()){
            take();const U row=bad[rng.pick(bad.size())];candidates.clear();
            for(U v:covers[row]){take();if(!forbidden[v]&&!selected[v])candidates.push_back(v);}
            if(candidates.empty())return;
            U choice=0,fallback=0;Score best{},fallback_score{};
            Id ties=0,fallback_ties=0;
            const auto better=[](const Score& a,const Score& b){return a.weighted<b.weighted||(a.weighted==b.weighted&&a.evicted<b.evicted);};
            const auto equal=[](const Score& a,const Score& b){return a.weighted==b.weighted&&a.evicted==b.evicted;};
            if(rng.pick(100)<(stale>=128?20U:8U)){
                choice=candidates[rng.pick(candidates.size())];
            }else{
                for(U v:candidates){
                    take();const auto s=score(v);
                    if(!fallback||better(s,fallback_score)){fallback=v;fallback_score=s;fallback_ties=1;}
                    else if(equal(s,fallback_score)&&rng.pick(++fallback_ties)==0)fallback=v;
                    const bool aspiration=static_cast<std::int64_t>(bad.size())+s.raw<static_cast<std::int64_t>(out.walk.best_unsat);
                    if(tabu[v]>out.moves&&!aspiration)continue;
                    if(!choice||better(s,best)){choice=v;best=s;ties=1;}
                    else if(equal(s,best)&&rng.pick(++ties)==0)choice=v;
                }
                if(!choice)choice=fallback;
            }
            exchange(choice);
            if(bad.size()<out.walk.best_unsat){out.walk.best_unsat=bad.size();stale=0;}
            else ++stale;
            if(bad.empty())break;
            if(stale&&stale%16==0)for(U c:bad){take();if(weight[c]<1024)++weight[c];}
            if(stale>=2048){
                // Diversify with a new maximal independent set; retain
                // historical best objective only, not a stale assignment.
                ++out.restarts;stale=0;
                for(auto& w:weight){take();w=1+w/2;}
                initialize(false);
                out.walk.best_unsat=std::min<std::uint64_t>(out.walk.best_unsat,bad.size());
            }
        }
        (void)accept();
    }
};
}
CoverWalkResult cover_walk(const Formula& f,const std::vector<std::int8_t>& phase,
    std::uint64_t seed,std::uint64_t budget,const std::function<bool()>& interrupted){
    CoverWalkResult out;
    if(!budget||f.variables<1||f.variables>100000||f.clauses.size()>1000000||interrupted())return out;
    try{Search(f,phase,out,seed,budget,interrupted).run();}
    catch(const Stop&){out.walk.found=false;out.walk.model.clear();}
    return out;
}
}
