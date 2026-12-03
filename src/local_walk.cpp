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
    LocalWalkOptions opt;
    std::vector<std::vector<int>> clauses;
    std::vector<std::vector<U>> occ; // (clause ID << 1) | positive
    std::vector<std::int8_t> fixed;
    std::vector<std::uint8_t> value,frozen;
    std::vector<U> count,weight,position,bad;
    std::vector<Id> true_xor;
    std::vector<std::int64_t> cached;
    std::vector<std::uint8_t> pair_seen;
    std::vector<std::int8_t> pair_change;
    std::vector<U> touched;
    std::vector<std::uint8_t> active;
    Id full_bad=0,activation_cursor=0;
    bool selected(Id c)const{return !opt.progressive||active[c]!=0;}
    Id unsatisfied()const{return opt.progressive?full_bad:bad.size();}
    // Monotone activation: work on a bounded batch of currently violated
    // constraints, then add further violated clauses when the active set
    // is satisfied. All original counts remain current, including inactive
    // rows. This is a SAT-only relaxation, not a proof of UNSAT.
    void activate_more(){
        constexpr Id batch=32;
        Id added=0;
        for(Id scanned=0;scanned<clauses.size()&&added<batch;++scanned){
            w.take();const Id c=activation_cursor;
            if(++activation_cursor==clauses.size())activation_cursor=0;
            if(frozen[c]||active[c]||count[c])continue;
            active[c]=1;add_bad(static_cast<U>(c));
            if(opt.cached_scores)contribution(c,weight[c]);
            ++added;++w.out.activated_clauses;
        }
        if(!added&&full_bad)throw std::logic_error("local-walk activation invariant");
        if(added)++w.out.activation_rounds;
    }
    // For normalized, unfrozen clauses: the contribution to weighted
    // break-minus-make is -w for every variable at count=0, +w for
    // the unique true variable at count=1, and zero otherwise.
    void contribution(Id c,std::int64_t delta){
        if(!selected(c))return;
        if(!count[c]){
            for(int l:clauses[c]){w.take();cached[var(l)]-=delta;}
        }else if(count[c]==1){w.take();cached[true_xor[c]]+=delta;}
    }
    void change_weight(Id c,U next_weight){
        if(opt.cached_scores)contribution(c,static_cast<std::int64_t>(next_weight)-static_cast<std::int64_t>(weight[c]));
        weight[c]=next_weight;
    }
    void remember(){
        const auto remaining=unsatisfied();
        if(remaining>=w.out.best_unsat)return;
        w.out.best_unsat=remaining;
        if(opt.feedback||opt.repair){
            // Charge the complete copy before publishing a snapshot. A
            // cancellation during a flip leaves the previous snapshot valid.
            w.take(value.size());
            std::vector<std::int8_t> snapshot(value.begin(),value.end());
            w.out.best_phase.swap(snapshot);w.out.hint_unsat=remaining;
        }
    }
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
        if(opt.progressive){w.take(clauses.size());active.assign(clauses.size(),0);}
        for(Id i=0;i<clauses.size();++i){
            w.take();if(frozen[i])continue;
            for(int l:clauses[i]){w.take();if(lit_true(l))++count[i];}
            if(!count[i]){if(opt.progressive)++full_bad;else add_bad(static_cast<U>(i));}
        }
        w.out.initial_unsat=w.out.best_unsat=unsatisfied();
        if(opt.repair){w.take(value.size());w.out.best_phase.assign(value.begin(),value.end());w.out.hint_unsat=w.out.initial_unsat;}
        if(opt.cached_scores){
            w.take(value.size()+clauses.size());
            cached.assign(value.size(),0);true_xor.assign(clauses.size(),0);
            for(Id i=0;i<clauses.size();++i){
                w.take();if(frozen[i])continue;
                for(int l:clauses[i]){w.take();if(lit_true(l))true_xor[i]^=var(l);}
                contribution(i,weight[i]);
            }
        }
        if(opt.pair_moves){
            w.take(2*clauses.size());
            pair_seen.assign(clauses.size(),0);pair_change.assign(clauses.size(),0);
        }
        if(opt.progressive&&full_bad)activate_more();
        audit();
    }
    std::int64_t scan_score(Id v){
        std::int64_t delta=0;
        for(U edge:occ[v]){
            w.take();const U c=edge>>1U;if(frozen[c])continue;
            if(!selected(c))continue;
            const bool before=(edge&1U)==value[v];
            if(before&&count[c]==1)delta+=weight[c];
            else if(!before&&count[c]==0)delta-=weight[c];
        }
        return delta;
    }
    std::int64_t score(Id v){
        if(!opt.cached_scores)return scan_score(v);
        w.take();return cached[v];
    }
    void audit(){
        if(!opt.audit_scores||!opt.cached_scores)return;
        for(Id v=1;v<value.size();++v){
            w.take();
            if(cached[v]!=scan_score(v))throw std::logic_error("local-walk cached score mismatch");
            ++w.out.score_checks;
        }
    }
    // Compute the exact simultaneous two-flip change in weighted unsatisfied
    // objective. Count shared clauses once, even when both literals occur.
    std::int64_t pair_score(Id a,Id b){
        touched.clear();
        for(Id v:{a,b})for(U edge:occ[v]){
            w.take();const U c=edge>>1U;if(frozen[c])continue;
            if(!selected(c))continue;
            if(!pair_seen[c]){pair_seen[c]=1;pair_change[c]=0;touched.push_back(c);}
            pair_change[c]=static_cast<std::int8_t>(pair_change[c]+((edge&1U)==value[v]?-1:1));
        }
        std::int64_t delta=0;
        for(U c:touched){
            w.take();const auto after=static_cast<std::int64_t>(count[c])+pair_change[c];
            if(after<0||after>static_cast<std::int64_t>(clauses[c].size()))throw std::logic_error("local-walk pair count");
            delta+=(static_cast<std::int64_t>(after==0)-static_cast<std::int64_t>(count[c]==0))*weight[c];
            pair_seen[c]=0;
        }
        ++w.out.pair_attempts;
        return delta;
    }
    Id partner(Id a){
        // Bounded neighborhoods of clauses that a singleton would break.
        // No speculative flips, no global pair enumeration, no fixed vars.
        constexpr Id edge_cap=64,literal_scan_cap=64,partner_cap=8,degree_cap=256;
        if(occ[a].size()>degree_cap)return 0;
        std::vector<Id> candidates;
        Id edges=0,scanned=0;
        for(U edge:occ[a]){
            if(edges++>=edge_cap||scanned>=literal_scan_cap||candidates.size()>=partner_cap)break;
            w.take();const U c=edge>>1U;
            if(frozen[c]||!selected(c)||count[c]!=1||(edge&1U)!=value[a])continue;
            for(int l:clauses[c]){
                if(scanned++>=literal_scan_cap||candidates.size()>=partner_cap)break;
                w.take();const Id b=var(l);
                if(b==a||fixed[b]>=0||occ[b].size()>degree_cap-occ[a].size())continue;
                if(std::find(candidates.begin(),candidates.end(),b)==candidates.end())candidates.push_back(b);
            }
        }
        Id selected=0;auto best=std::min<std::int64_t>(0,score(a));
        for(Id b:candidates){
            const auto delta=pair_score(a,b);
            if(delta<best){best=delta;selected=b;}
        }
        return selected;
    }
    std::uint64_t break_weight(Id v){
        std::uint64_t breaks=0;
        for(U edge:occ[v]){
            w.take();const U c=edge>>1U;
            if(!frozen[c]&&selected(c)&&count[c]==1&&(edge&1U)==value[v])++breaks;
        }
        // Integer exponential distribution, every candidate stays reachable.
        return std::uint64_t{1}<<(24-std::min<std::uint64_t>(24,breaks));
    }
    void flip(Id v){
        for(U edge:occ[v]){
            w.take();const U c=edge>>1U;if(frozen[c])continue;
            if(opt.cached_scores)contribution(c,-static_cast<std::int64_t>(weight[c]));
            if((edge&1U)==value[v]){
                if(!count[c])throw std::logic_error("local-walk count underflow");
                if(--count[c]==0){
                    if(opt.progressive)++full_bad;
                    if(selected(c))add_bad(c);
                }
            }else if(count[c]++==0){
                if(opt.progressive){if(!full_bad)throw std::logic_error("local-walk full count underflow");--full_bad;}
                if(selected(c))remove_bad(c);
            }
            if(opt.cached_scores){true_xor[c]^=v;contribution(c,weight[c]);}
        }
        value[v]^=1U;++w.out.flips;
        audit();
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
    Walker(const Formula& f,const std::vector<std::int8_t>& p,Work& work,std::uint64_t seed,LocalWalkOptions options):
        original(f),phase(p),w(work),rng{seed},opt(options){}
    void run(){
        if(!normalize()||!propagate_units())return;
        initialize();std::uint64_t stale=0;
        std::vector<Id> candidates;
        std::vector<std::uint64_t> probabilities;
        while(unsatisfied()){
            if(bad.empty()){
                if(!opt.progressive)throw std::logic_error("local-walk bad list invariant");
                activate_more();stale=0;audit();
            }
            w.take();const U c=bad[rng.pick(bad.size())];candidates.clear();
            for(int l:clauses[c]){w.take();if(fixed[var(l)]<0)candidates.push_back(var(l));}
            if(candidates.empty())return;
            Id choice=candidates.front();
            // Focused random walk / weighted make-break, with noise increasing
            // on plateaus. Stable input-independent policy and seeded ties.
            if(opt.probabilistic){
                probabilities.clear();std::uint64_t sum=0;
                for(Id v:candidates){w.take();const auto weight_value=break_weight(v);probabilities.push_back(weight_value);sum+=weight_value;}
                auto draw=rng.draw()%sum;
                for(Id i=0;i<candidates.size();++i){w.take();if(draw<probabilities[i]){choice=candidates[i];break;}draw-=probabilities[i];}
            }else if(rng.pick(100)<(stale>=1024?45U:20U)){
                choice=candidates[rng.pick(candidates.size())];
            }else{
                auto best=std::numeric_limits<std::int64_t>::max();Id ties=0;
                for(Id v:candidates){
                    w.take();const auto delta=score(v);
                    if(delta<best){best=delta;choice=v;ties=1;}
                    else if(delta==best&&rng.pick(++ties)==0)choice=v;
                }
            }
            const auto before_flips=w.out.flips;
            const auto before_best=w.out.best_unsat;
            const Id second=opt.pair_moves&&stale>=opt.pair_stale?partner(choice):0;
            flip(choice);
            // Never move away from a complete model found by the first flip.
            // Publish any completed improved intermediate state before a
            // second flip can be interrupted.
            remember();
            if(second&&unsatisfied()&&!bad.empty()){
                flip(second);++w.out.pair_moves;remember();
            }
            if(w.out.best_unsat<before_best)stale=0;
            else ++stale;
            if(!bad.empty()&&stale&&stale%128==0){
                for(U id:bad){w.take();if(weight[id]<1024)change_weight(id,weight[id]+1);}
                audit();
            }
            if(w.out.flips/4096!=before_flips/4096){
                for(Id i=0;i<weight.size();++i){w.take();if(count[i]&&weight[i]>1)change_weight(i,weight[i]-1);}
                audit();
            }
        }
        (void)accept();
    }
};
}
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted,LocalWalkOptions options,
                           const std::function<bool()>& repair_interrupted){
    LocalWalkResult out;
    if(!budget||formula.variables<0||formula.variables>1000000||formula.clauses.size()>2000000||interrupted())return out;
    const auto walk_budget=options.repair?budget-budget/4:budget;
    Work work{out,walk_budget,interrupted};
    try{Walker(formula,phase,work,seed,options).run();}
    catch(const Stop&){out.found=false;out.model.clear();}
    const auto& repair_stop=repair_interrupted?repair_interrupted:interrupted;
    if(options.repair&&!out.found&&!out.best_phase.empty()&&out.work<budget&&!repair_stop()){
        auto repair=repair_model(formula,out.best_phase,budget-out.work,repair_stop);
        out.work+=repair.work;out.repair_work=repair.work;out.repair_attempts=repair.repair_attempts;
        out.repair_found=repair.repair_found;out.repair_variables=repair.repair_variables;
        if(repair.found){out.found=true;out.best_unsat=0;out.model=std::move(repair.model);}
    }
    return out;
}
}
