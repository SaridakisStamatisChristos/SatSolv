#include "satsolv/local_walk.hpp"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace satsolv {
namespace {
using U=std::uint32_t;
using Id=std::size_t;
constexpr U absent=std::numeric_limits<U>::max();
struct Stop {};
struct Work {
    LocalWalkResult& out;
    std::uint64_t budget;
    const std::function<bool()>& stop;
    std::uint64_t next=0;
    void take(std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next){
            next=out.work>std::numeric_limits<std::uint64_t>::max()-4096?
                std::numeric_limits<std::uint64_t>::max():out.work+4096;
            if(stop())throw Stop{};
        }
    }
};
struct Random {
    std::uint64_t state;
    std::uint64_t draw(){
        state+=0x9e3779b97f4a7c15ULL;
        auto x=state;
        x=(x^(x>>30U))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27U))*0x94d049bb133111ebULL;
        return x^(x>>31U);
    }
    Id pick(Id n){return static_cast<Id>(draw()%n);}
};
Id var(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
class Walker {
    const Formula& original;
    const std::vector<std::int8_t>& phase;
    Work& w;
    Random rng;
    std::vector<std::vector<int>> clauses;
    std::vector<std::vector<U>> occ; // (clause ID << 1) | positive
    std::vector<std::int8_t> fixed;
    std::vector<std::uint8_t> value,frozen;
    std::vector<U> count,weight,position,bad;
    bool lit_true(int l) const {return (value[var(l)]!=0)==(l>0);}
    void add_bad(U c){
        if(position[c]!=absent)throw std::logic_error("duplicate local-walk unsat clause");
        position[c]=static_cast<U>(bad.size());bad.push_back(c);
    }
    void remove_bad(U c){
        const U p=position[c];
        if(p==absent)throw std::logic_error("missing local-walk unsat clause");
        const U last=bad.back();bad[p]=last;position[last]=p;bad.pop_back();position[c]=absent;
    }
    bool normalize(){
        const Id n=static_cast<Id>(original.variables);
        w.take(n+original.clauses.size());
        occ.resize(n+1);fixed.assign(n+1,-1);value.resize(n+1);
        std::vector<std::uint8_t> mark(n+1,0);
        std::uint64_t raw_literals=0;
        clauses.reserve(original.clauses.size());
        for(const auto& row:original.clauses){
            w.take(1+row.size());
            if(row.empty()||row.size()>4096||row.size()>8000000-raw_literals)return false;
            raw_literals+=row.size();
            std::vector<int> clean;clean.reserve(row.size());bool taut=false;
            for(int l:row){
                w.take();const Id v=var(l);if(!v||v>n)return false;
                const auto bit=static_cast<std::uint8_t>(l>0?1:2);
                if(mark[v]&&mark[v]!=bit)taut=true;
                if(!mark[v]){mark[v]=bit;clean.push_back(l);}
            }
            for(int l:clean){w.take();mark[var(l)]=0;}
            if(taut)continue;
            const U cid=static_cast<U>(clauses.size());
            for(int l:clean){w.take();occ[var(l)].push_back(2U*cid+static_cast<U>(l>0));}
            clauses.push_back(std::move(clean));
        }
        return true;
    }
    // Root unit propagation on the ORIGINAL normalized clauses. Conflicts
    // terminate only the incomplete SAT lane, never return UNSAT.
    bool propagate_units(){
        w.take(3*clauses.size()+fixed.size());
        frozen.assign(clauses.size(),0);
        std::vector<U> open(clauses.size());std::vector<Id> queue;
        auto force=[&](int l){
            const Id v=var(l);const auto a=static_cast<std::int8_t>(l>0?1:0);
            if(fixed[v]>=0)return fixed[v]==a;
            fixed[v]=a;queue.push_back(v);return true;
        };
        for(Id i=0;i<clauses.size();++i){
            w.take();open[i]=static_cast<U>(clauses[i].size());
            if(open[i]==1&&!force(clauses[i][0]))return false;
        }
        for(Id head=0;head<queue.size();++head){
            w.take();const Id v=queue[head];
            for(U edge:occ[v]){
                w.take();const U c=edge>>1U;if(frozen[c])continue;
                if((edge&1U)==static_cast<U>(fixed[v])){frozen[c]=1;continue;}
                if(--open[c]==0)return false;
                if(open[c]==1){
                    for(int l:clauses[c]){
                        w.take();if(fixed[var(l)]<0){if(!force(l))return false;break;}
                    }
                }
            }
        }
        w.out.fixed=queue.size();
        return true;
    }
    void initialize(){
        w.take(3*clauses.size()+value.size());
        count.assign(clauses.size(),0);weight.assign(clauses.size(),1);
        position.assign(clauses.size(),absent);bad.reserve(clauses.size());
        for(Id v=1;v<value.size();++v){
            w.take();value[v]=static_cast<std::uint8_t>(fixed[v]>=0?fixed[v]:
                v<phase.size()&&phase[v]>=0?phase[v]!=0:rng.draw()&1ULL);
        }
        for(Id i=0;i<clauses.size();++i){
            w.take();if(frozen[i])continue;
            for(int l:clauses[i]){w.take();if(lit_true(l))++count[i];}
            if(!count[i])add_bad(static_cast<U>(i));
        }
        w.out.initial_unsat=w.out.best_unsat=bad.size();w.out.initialized=true;
    }
    std::int64_t score(Id v){
        std::int64_t delta=0;
        for(U edge:occ[v]){
            w.take();const U c=edge>>1U;if(frozen[c])continue;
            const bool before=(edge&1U)==value[v];
            if(before&&count[c]==1)delta+=weight[c];
            else if(!before&&count[c]==0)delta-=weight[c];
        }
        return delta;
    }
    void flip(Id v){
        for(U edge:occ[v]){
            w.take();const U c=edge>>1U;if(frozen[c])continue;
            if((edge&1U)==value[v]){
                if(!count[c])throw std::logic_error("local-walk count underflow");
                if(--count[c]==0)add_bad(c);
            }else if(count[c]++==0)remove_bad(c);
        }
        value[v]^=1U;++w.out.flips;
    }
    bool accept(){
        // Independently scan every unnormalized input clause. The indexed
        // counters, propagation state and weighted objective are NOT trusted.
        for(const auto& row:original.clauses){
            w.take();bool sat=false;
            for(int l:row){w.take();if(lit_true(l)){sat=true;break;}}
            if(!sat)return false;
        }
        w.take(value.size());if(w.stop())return false;
        std::vector<int> model;model.reserve(value.size()-1);
        for(Id v=1;v<value.size();++v){
            const int lit=static_cast<int>(v);model.push_back(value[v]?lit:-lit);
        }
        w.out.model=std::move(model);w.out.found=true;return true;
    }
public:
    Walker(const Formula& f,const std::vector<std::int8_t>& p,Work& work,std::uint64_t seed):
        original(f),phase(p),w(work),rng{seed}{}
    void run(){
        if(!normalize()||!propagate_units())return;
        initialize();std::uint64_t stale=0;
        std::vector<Id> candidates;
        while(!bad.empty()){
            w.take();const U c=bad[rng.pick(bad.size())];candidates.clear();
            for(int l:clauses[c]){w.take();if(fixed[var(l)]<0)candidates.push_back(var(l));}
            if(candidates.empty())return;
            Id choice=candidates.front();
            // Focused random walk / weighted make-break, with noise increasing
            // on plateaus. Stable input-independent policy and seeded ties.
            if(rng.pick(100)<(stale>=1024?45U:20U)){
                choice=candidates[rng.pick(candidates.size())];
            }else{
                auto best=std::numeric_limits<std::int64_t>::max();Id ties=0;
                for(Id v:candidates){
                    w.take();const auto delta=score(v);
                    if(delta<best){best=delta;choice=v;ties=1;}
                    else if(delta==best&&rng.pick(++ties)==0)choice=v;
                }
            }
            flip(choice);
            if(bad.size()<w.out.best_unsat){w.out.best_unsat=bad.size();stale=0;}
            else ++stale;
            if(!bad.empty()&&stale&&stale%128==0){
                for(U id:bad){w.take();if(weight[id]<1024)++weight[id];}
            }
            if(w.out.flips%4096==0){
                for(Id i=0;i<weight.size();++i){w.take();if(count[i]&&weight[i]>1)--weight[i];}
            }
        }
        (void)accept();
    }
};
}
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted){
    LocalWalkResult out;
    if(!budget||formula.variables<0||formula.variables>1000000||formula.clauses.size()>2000000||interrupted())return out;
    out.lanes=1;
    Work work{out,budget,interrupted};
    try{Walker(formula,phase,work,seed).run();}
    catch(const Stop&){out.found=false;out.model.clear();}
    if(out.found)out.winner=1;
    return out;
}

LocalWalkResult walk_portfolio(const Formula& formula,const std::vector<std::int8_t>& phase,
                               const std::vector<std::int8_t>& recent,
                               const std::vector<std::int8_t>& earlier,
                               std::uint64_t seed,std::uint64_t budget,
                               const std::function<bool()>& interrupted){
    if(!budget||interrupted())return {};
    if(formula.variables<0||formula.variables>1000000||formula.clauses.size()>2000000)return {};
    const std::vector<std::int8_t>* starts[3]={&phase,nullptr,nullptr};
    std::size_t count=1;
    if(!recent.empty()&&recent!=phase)starts[count++]=&recent;
    if(!earlier.empty()&&earlier!=phase&&(count==1||earlier!=*starts[1]))starts[count++]=&earlier;
    if(count==1)return walk_model(formula,phase,seed,budget,interrupted);
    LocalWalkResult out;
    // Primary receives half; distinct alternatives share the remainder.
    // Carry unused work forward; every lane shares the original deadline.
    for(std::size_t i=0;i<count;++i){
        if(out.work>=budget||interrupted())break;
        const auto remaining=budget-out.work;
        const auto allocation=i==0?budget/2:remaining/static_cast<std::uint64_t>(count-i);
        if(!allocation)continue;
        auto lane=walk_model(formula,*starts[i],seed,allocation,interrupted);
        out.work+=lane.work;out.flips+=lane.flips;out.lanes+=lane.lanes;
        if(lane.initialized){
            if(!out.initialized){out.initial_unsat=lane.initial_unsat;out.best_unsat=lane.best_unsat;out.initialized=true;}
            else out.best_unsat=std::min(out.best_unsat,lane.best_unsat);
            out.fixed=lane.fixed;
        }
        if(lane.found){
            out.found=true;out.winner=static_cast<std::uint64_t>(i)+1;out.model=std::move(lane.model);return out;
        }
    }
    return out;
}
}
