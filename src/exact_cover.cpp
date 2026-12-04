#include "satsolv/local_walk.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <limits>
#include <stdexcept>
namespace satsolv {
namespace {
using U=std::uint32_t;
using Id=std::size_t;
Id var(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
struct Stop {};
struct Candidate { U v=0; std::uint64_t gain=0,risk=0; bool impossible=false; };
struct Branch { Id mark; U v; bool second=false; };
class Search {
    const Formula& original;
    const std::vector<std::int8_t>& phase;
    ExactCoverResult& out;
    const std::uint64_t budget;
    const std::function<bool()>& stop;
    std::uint64_t limit,poll=0;
    bool invert=false;
    const Id n;
    std::vector<std::vector<U>> covers,incidence,graph;
    std::vector<std::uint8_t> forbidden,mark,hit;
    std::vector<std::int8_t> assignment,hint;
    std::vector<U> open,sat,blocked,touched,trail,units;
    Id qhead=0,uhead=0,uncovered=0;
    void take(std::uint64_t k=1){
        if(k>limit-out.walk.work)throw Stop{};
        out.walk.work+=k;
        if(out.walk.work>=poll){
            poll=out.walk.work+std::min<std::uint64_t>(2048,std::numeric_limits<std::uint64_t>::max()-out.walk.work);
            if(stop())throw Stop{};
        }
    }
    void dedup(std::vector<U>& row){
        take(static_cast<std::uint64_t>(row.size())*(1+std::bit_width(row.size())));
        std::sort(row.begin(),row.end());row.erase(std::unique(row.begin(),row.end()),row.end());
    }
    bool recognize(){
        bool positive=true,negative=true;
        Id pos_rows=0,neg_rows=0,edges_pos=0,edges_neg=0;
        std::uint64_t literals=0;
        for(const auto& row:original.clauses){
            take(1+row.size());
            if(row.empty()||row.size()>4096||row.size()>4000000-literals)return false;
            literals+=row.size();
            bool p=true,m=true;
            for(int l:row){if(!l||var(l)>n)return false;p&=l>0;m&=l<0;}
            if(!p&&!m)return false;
            if(p){++pos_rows;if(row.size()==2&&row[0]!=row[1])++edges_pos;if(row.size()>2)negative=false;}
            if(m){++neg_rows;if(row.size()==2&&row[0]!=row[1])++edges_neg;if(row.size()>2)positive=false;}
            if(!positive&&!negative)return false;
        }
        if(positive&&pos_rows&&edges_neg)invert=false;
        else if(negative&&neg_rows&&edges_pos)invert=true;
        else return false;
        take(3*(n+1)+original.clauses.size());
        incidence.resize(n+1);graph.resize(n+1);forbidden.assign(n+1,0);
        for(const auto& row:original.clauses){
            take(1+row.size());
            if((row.front()>0)!=invert){
                std::vector<U> clean;clean.reserve(row.size());
                for(int l:row)clean.push_back(static_cast<U>(var(l)));
                dedup(clean);
                const auto c=static_cast<U>(covers.size());
                for(U v:clean){take();incidence[v].push_back(c);}
                covers.push_back(std::move(clean));
            }else{
                const auto v=static_cast<U>(var(row.front())),u=static_cast<U>(var(row.back()));
                if(row.size()==1||v==u)forbidden[v]=1;
                else{graph[v].push_back(u);graph[u].push_back(v);}
            }
        }
        for(auto& row:graph){take();dedup(row);}
        out.eligible=true;out.min_uncovered=covers.size();return true;
    }
    bool hinted(U v)const{return v<hint.size()&&hint[v]==static_cast<std::int8_t>(invert?0:1);}
    // Counts describe the complete current partial assignment, including
    // pending implications. Even a conflicting assignment is fully applied
    // so undo can restore it exactly.
    bool assign(U v,std::int8_t value){
        take();
        if(assignment[v]>=0)return assignment[v]==value;
        assignment[v]=value;trail.push_back(v);
        bool ok=true;
        for(U c:incidence[v]){
            take();if(!open[c])throw std::logic_error("cover open underflow");
            --open[c];
            if(value==1){if(sat[c]++==0)--uncovered;}
            else if(!sat[c]){
                if(!open[c])ok=false;
                else if(open[c]==1)units.push_back(c);
            }
        }
        return ok;
    }
    bool force(U v,std::int8_t value){
        if(assignment[v]<0)++out.forced;
        return assign(v,value);
    }
    bool propagate(){
        while(qhead<trail.size()||uhead<units.size()){
            while(qhead<trail.size()){
                take();const U v=trail[qhead++];
                if(assignment[v]!=1)continue;
                if(forbidden[v])return false;
                for(U u:graph[v]){take();if(!force(u,0))return false;}
            }
            if(uhead<units.size()){
                take();const U c=units[uhead++];
                if(sat[c])continue;
                if(!open[c])return false;
                if(open[c]!=1)continue;
                U v=0;
                for(U u:covers[c]){take();if(assignment[u]<0){v=u;break;}}
                if(!v)throw std::logic_error("cover unit invariant");
                if(!force(v,1))return false;
            }
        }
        units.clear();uhead=0;
        out.min_uncovered=std::min<std::uint64_t>(out.min_uncovered,uncovered);
        return true;
    }
    void undo(Id mark_trail){
        while(trail.size()>mark_trail){
            take();const U v=trail.back();trail.pop_back();
            const auto value=assignment[v];
            for(U c:incidence[v]){
                take();++open[c];
                if(value==1){if(!sat[c])throw std::logic_error("cover sat underflow");if(--sat[c]==0)++uncovered;}
            }
            assignment[v]=-1;
        }
        qhead=trail.size();units.clear();uhead=0;
    }
    bool initialize(const std::vector<U>& assumptions){
        take(n+1+6*covers.size());
        assignment.assign(n+1,-1);open.resize(covers.size());sat.assign(covers.size(),0);
        blocked.assign(covers.size(),0);mark.assign(covers.size(),0);hit.assign(covers.size(),0);touched.clear();
        trail.clear();units.clear();qhead=uhead=0;uncovered=covers.size();
        for(Id c=0;c<covers.size();++c){
            take();open[c]=static_cast<U>(covers[c].size());if(open[c]==1)units.push_back(static_cast<U>(c));
        }
        for(Id v=1;v<=n;++v){take();if(forbidden[v]&&!force(static_cast<U>(v),0))return false;}
        for(U v:assumptions){take();if(!force(v,1))return false;}
        return propagate();
    }
    void touch(U c){
        if(!mark[c]){mark[c]=1;touched.push_back(c);}
    }
    // A selected candidate covers its own rows and forbids every neighbor.
    // If a different uncovered row loses every remaining possible item,
    // the candidate is impossible under the current prefix. This is a
    // sound one-step support test on the 0/1 covering inequalities.
    Candidate evaluate(U v){
        Candidate result;result.v=v;
        for(U c:incidence[v]){take();if(!sat[c]){touch(c);hit[c]=1;++result.gain;}}
        for(U u:graph[v]){
            take();if(assignment[u]==1){result.impossible=true;continue;}
            if(assignment[u]>=0)continue;
            for(U c:incidence[u]){take();if(!sat[c]){touch(c);++blocked[c];}}
        }
        for(U c:touched){
            take();
            if(!hit[c]&&blocked[c]){
                if(blocked[c]>=open[c])result.impossible=true;
                else result.risk+=1024ULL*blocked[c]/open[c];
            }
            blocked[c]=0;hit[c]=0;mark[c]=0;
        }
        touched.clear();++out.candidates;return result;
    }
    bool better(const Candidate& a,const Candidate& b)const{
        if(!b.v)return true;
        // Exact integer cross-products; with <=1M rows and <=4M input
        // literals, numerator<=1.025e9 and risk<=1.024e9.
        const auto x=(1024*a.gain+(hinted(a.v)?512U:0U))*(1024+b.risk);
        const auto y=(1024*b.gain+(hinted(b.v)?512U:0U))*(1024+a.risk);
        return x>y||(x==y&&a.v<b.v);
    }
    bool accept(){
        take(n+1);std::vector<int> model;model.reserve(n);
        for(Id v=1;v<=n;++v){const auto l=static_cast<int>(v);model.push_back((assignment[v]==1)!=invert?l:-l);}
        for(const auto& row:original.clauses){
            take(1+row.size());bool valid=false;for(int l:row)if(model[var(l)-1]==l){valid=true;break;}
            if(!valid)throw std::logic_error("exact cover reconstruction failed");
        }
        if(stop())throw Stop{};
        out.walk.model=std::move(model);out.walk.found=true;out.walk.best_unsat=0;return true;
    }
    bool attempt(const std::vector<U>& assumptions){
        ++out.attempts;
        bool ok=initialize(assumptions);
        std::vector<Branch> branches;
        while(true){
            take();
            if(ok){
                ++out.nodes;
                if(!uncovered)return accept();
                Id row=covers.size();U width=std::numeric_limits<U>::max();
                for(Id c=0;c<covers.size();++c){
                    take();if(!sat[c]&&open[c]<width){row=c;width=open[c];}
                }
                if(row==covers.size()||width<2)throw std::logic_error("cover fixed point invariant");
                Candidate best;U excluded=0;
                for(U v:covers[row]){
                    take();if(assignment[v]>=0)continue;
                    const auto a=evaluate(v);
                    if(a.impossible){excluded=v;break;}
                    if(better(a,best))best=a;
                }
                if(excluded){
                    ++out.exclusions;
                    ok=force(excluded,0)&&propagate();
                    continue;
                }
                if(!best.v)throw std::logic_error("empty cover branch");
                // Binary split is exhaustive; the false branch is explored
                // after undoing every implication of the true branch.
                branches.push_back({trail.size(),best.v,false});++out.decisions;
                ok=assign(best.v,1)&&propagate();
            }else{
                bool resumed=false;
                while(!branches.empty()){
                    auto& b=branches.back();undo(b.mark);++out.backtracks;
                    if(!b.second){
                        b.second=true;ok=assign(b.v,0)&&propagate();resumed=true;break;
                    }
                    branches.pop_back();
                }
                if(!resumed)return false;
            }
        }
    }
    std::vector<U> neighborhood(){
        // Preserve only selected hints outside uncovered rows/conflicting
        // endpoints and their selected blockers. False hints remain free.
        // This is a restricted search, not an inference; unrestricted
        // search subsequently drops ALL assumptions.
        take(2*(n+1));std::vector<std::uint8_t> affected(n+1,0);
        for(const auto& row:covers){
            take(1+row.size());bool covered=false;
            for(U v:row)covered|=hinted(v);
            if(!covered)for(U v:row)affected[v]=1;
        }
        for(Id v=1;v<=n;++v){
            take();if(!hinted(static_cast<U>(v)))continue;
            if(forbidden[v])affected[v]=1;
            for(U u:graph[v]){take();if(hinted(u)){affected[v]=1;affected[u]=1;}}
        }
        const auto initial=affected;
        for(Id v=1;v<=n;++v){
            take();if(!initial[v])continue;
            for(U u:graph[v]){take();if(hinted(u))affected[u]=1;}
        }
        std::vector<U> fixed;
        for(Id v=1;v<=n;++v){take();if(!affected[v]&&hinted(static_cast<U>(v)))fixed.push_back(static_cast<U>(v));}
        return fixed;
    }
public:
    Search(const Formula& f,const std::vector<std::int8_t>& p,ExactCoverResult& o,
        std::uint64_t cap,const std::function<bool()>& interrupted):
        original(f),phase(p),out(o),budget(cap),stop(interrupted),limit(cap),n(static_cast<Id>(f.variables)){}
    void run(std::uint64_t seed,bool guided,const std::function<bool()>& hint_stop){
        if(!recognize())return;
        if(guided){
            const auto cap=(budget-out.walk.work)/2;
            auto h=walk_model_hint(original,phase,seed,cap,hint_stop);
            out.hint_work=h.walk.work;out.hint_best=h.walk.best_unsat;
            out.walk.work+=h.walk.work;out.walk.flips=h.walk.flips;
            out.walk.initial_unsat=h.walk.initial_unsat;out.walk.best_unsat=h.walk.best_unsat;out.walk.fixed=h.walk.fixed;
            if(h.walk.found){out.hint_found=true;out.min_uncovered=0;out.walk.found=true;out.walk.model=std::move(h.walk.model);return;}
            if(h.phase.size()==n+1)hint=std::move(h.phase);
        }
        if(hint.empty()){take(std::min<Id>(phase.size(),n+1));hint.assign(phase.begin(),phase.begin()+static_cast<std::ptrdiff_t>(std::min<Id>(phase.size(),n+1)));}
        if(guided){
            // Reserve half the remaining effort for unrestricted search,
            // even if the restricted attempt is difficult or interrupted.
            limit=out.walk.work+(budget-out.walk.work)/2;
            try{
                const auto fixed=neighborhood();out.restricted_fixed=fixed.size();
                if(!fixed.empty()&&attempt(fixed)){out.restricted_found=true;return;}
            }catch(const Stop&){}
            limit=budget;
            if(stop())return;
        }
        if(!attempt({}))out.exhausted=true;
    }
};
}
ExactCoverResult exact_cover(const Formula& f,const std::vector<std::int8_t>& phase,
    std::uint64_t seed,std::uint64_t budget,bool guided,
    const std::function<bool()>& interrupted,const std::function<bool()>& hint_interrupted){
    ExactCoverResult out;
    if(!budget||f.variables<1||f.variables>100000||f.clauses.size()>1000000||interrupted())return out;
    try{Search(f,phase,out,budget,interrupted).run(seed,guided,hint_interrupted?hint_interrupted:interrupted);}
    catch(const Stop&){out.walk.found=false;out.walk.model.clear();}
    return out;
}
}
