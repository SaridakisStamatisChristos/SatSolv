#include "satsolv/functional.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Clause=std::vector<int>;
using Id=std::size_t;
using Bits=std::uint32_t;
struct Stop {};
struct Work {
    std::uint64_t& used,cap;
    const std::function<bool()>& interrupted;
    void take(std::uint64_t k=1){
        if(k>cap-used)throw Stop{};
        const auto old=used;used+=k;
        if((old>>10U)!=(used>>10U)&&interrupted())throw Stop{};
    }
};
int var(int l){return l<0?-l:l;}
Bits full(Id n){return (1U<<(1U<<n))-1U;}
struct Cut {
    Clause vars;
    Bits table=0;
    bool operator<(const Cut& other)const{
        return vars!=other.vars?vars<other.vars:table<other.table;
    }
};
bool contains(const Clause& c,int v){return std::binary_search(c.begin(),c.end(),v);}
Clause unite(const Clause& a,const Clause& b){
    Clause r;std::set_union(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(r));return r;
}
bool normalized(Clause& c){
    std::sort(c.begin(),c.end());c.erase(std::unique(c.begin(),c.end()),c.end());
    for(int l:c)if(contains(c,-l))return false;
    return true;
}
bool evaluate(const Cut& c,const Clause& support,unsigned mask,int substitute=0,bool value=false){
    unsigned index=0;
    for(Id i=0;i<c.vars.size();++i){
        const int v=c.vars[i];bool bit=value;
        if(v!=substitute){
            const auto it=std::lower_bound(support.begin(),support.end(),v);
            if(it==support.end()||*it!=v)throw std::logic_error("cut evaluation missing variable");
            bit=(mask&(1U<<static_cast<unsigned>(it-support.begin())))!=0;
        }
        if(bit)index|=1U<<i;
    }
    return (c.table&(1U<<index))!=0;
}
class Engine {
    const Formula& input_;
    FunctionalResult& result_;
    Work& work_;
    std::vector<Clause> clauses_;
    std::vector<std::vector<Id>> occurrences_;
    std::vector<std::set<Cut>> cuts_;
    std::vector<Clause> proof_,lemmas_;
    std::set<Clause> known_;
    std::map<Cut,int> functions_;
    static constexpr Id max_cuts=12, max_candidates=24, max_occurrences=192;
    static constexpr Id max_records=150000,max_lemmas=4096;

    // A definition is accepted only when every assignment to its support
    // falsifies a clause for exactly one output value. This supplies a
    // unit-propagation witness, not merely a semantic truth-table guess.
    bool extract(int output,const Clause& support,Cut& cut){
        Bits forced_true=0,forced_false=0;
        for(Id id:occurrences_[static_cast<Id>(output)]){
            work_.take();
            const auto& c=clauses_[id];
            int outlit=0;unsigned pos=0,neg=0;bool subset=true;
            for(int l:c){
                work_.take();
                if(var(l)==output){outlit=l;continue;}
                const auto it=std::lower_bound(support.begin(),support.end(),var(l));
                if(it==support.end()||*it!=var(l)){subset=false;break;}
                const auto bit=1U<<static_cast<unsigned>(it-support.begin());
                if(l>0)pos|=bit;else neg|=bit;
            }
            if(!subset||!outlit)continue;
            for(unsigned m=0;m<(1U<<support.size());++m){
                work_.take();
                if((m&pos)!=0||(m&neg)!=neg)continue;
                if(outlit>0)forced_true|=1U<<m;else forced_false|=1U<<m;
            }
            if(forced_true&forced_false)return false;
        }
        if((forced_true|forced_false)!=full(support.size()))return false;
        cut={support,forced_true};return true;
    }
    void split(Clause& c,const Clause& vars,Id at,std::vector<Clause>& local){
        work_.take(1+c.size());
        if(proof_.size()+local.size()>=max_records)throw Stop{};
        if(at<vars.size()){
            c.push_back(vars[at]);split(c,vars,at+1,local);
            c.back()=-vars[at];split(c,vars,at+1,local);c.pop_back();
        }
        auto d=c;
        if(normalized(d)&&!known_.contains(d))local.push_back(std::move(d));
    }
    bool relation(int v,int w,const Clause& support){
        if(v==w)return false;
        std::vector<Clause> targets;
        if(w==0)targets.push_back({-v});
        else targets={{-v,w},{v,-w}};
        std::vector<Clause> local,final;
        for(auto c:targets){
            if(!normalized(c)||known_.contains(c))continue;
            Clause split_vars;
            for(int s:support)if(s!=var(v)&&(w==0||s!=var(w)))split_vars.push_back(s);
            split(c,split_vars,0,local);
            final.push_back(std::move(c));
        }
        if(final.empty())return false;
        if(lemmas_.size()+final.size()>max_lemmas)throw Stop{};
        // All guards are derived before their parent. A cancelled relation
        // changes neither the proof buffer nor the augmented input.
        if(work_.interrupted())throw Stop{};
        for(auto& c:local)if(known_.insert(c).second)proof_.push_back(std::move(c));
        for(auto& c:final)lemmas_.push_back(std::move(c));
        return true;
    }
    void register_cut(int v,const Cut& c){
        const Bits all=full(c.vars.size());
        if(!c.table||c.table==all){
            if(relation(c.table?-v:v,0,c.vars))++result_.units;
            // A constant true output yields {v}; false yields {-v}.
            return;
        }
        for(Id k=0;k<c.vars.size();++k){
            Bits identity=0;
            for(unsigned m=0;m<(1U<<c.vars.size());++m)if(m&(1U<<k))identity|=1U<<m;
            if(c.table==identity||c.table==(identity^all)){
                if(relation(v,c.table==identity?c.vars[k]:-c.vars[k],c.vars))++result_.equivalences;
                return;
            }
        }
        const bool flip=(c.table&1U)!=0;
        Cut key{c.vars,flip?c.table^all:c.table};
        const int signed_v=flip?-v:v;
        const auto [it,inserted]=functions_.emplace(std::move(key),signed_v);
        if(!inserted&&var(it->second)!=v&&relation(signed_v,it->second,c.vars))++result_.equivalences;
    }
public:
    Engine(const Formula& input,FunctionalResult& result,Work& work)
        :input_(input),result_(result),work_(work),occurrences_(static_cast<Id>(input.variables)+1),cuts_(static_cast<Id>(input.variables)+1){}
    void run(){
        for(auto c:input_.clauses){
            work_.take(1+c.size());
            for(int l:c){
                const auto magnitude=l<0?-static_cast<std::int64_t>(l):l;
                if(magnitude<=0||magnitude>input_.variables)throw std::invalid_argument("functional literal range");
            }
            if(c.empty()||c.size()>5||!normalized(c))continue;
            const auto id=clauses_.size();
            for(int l:c)occurrences_[static_cast<Id>(var(l))].push_back(id);
            known_.insert(c);clauses_.push_back(std::move(c));
        }
        for(int v=1;v<=input_.variables;++v){
            work_.take();
            const auto& occ=occurrences_[static_cast<Id>(v)];
            if(occ.empty()||occ.size()>max_occurrences)continue;
            std::set<Clause> support_set;
            for(Id id:occ){
                work_.take();
                Clause s;
                for(int l:clauses_[id])if(var(l)!=v)s.push_back(var(l));
                std::sort(s.begin(),s.end());
                if(s.size()<=4)support_set.insert(std::move(s));
            }
            std::vector<Clause> candidates(support_set.begin(),support_set.end());
            std::sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.size()!=b.size()?a.size()<b.size():a<b;});
            if(candidates.size()>max_candidates)candidates.resize(max_candidates);
            const auto direct=candidates.size();
            // MUX and decomposed small functions may not have a single
            // clause containing their full support.
            for(Id i=0;i<std::min<Id>(direct,8)&&candidates.size()<max_candidates;++i)
                for(Id j=i+1;j<std::min<Id>(direct,8)&&candidates.size()<max_candidates;++j){
                    work_.take();auto s=unite(candidates[i],candidates[j]);
                    if(s.size()<=4&&support_set.insert(s).second)candidates.push_back(std::move(s));
                }
            auto& out=cuts_[static_cast<Id>(v)];
            for(const auto& support:candidates){
                if(out.size()>=max_cuts)break;
                Cut c;
                if(extract(v,support,c)&&out.insert(c).second){++result_.definitions;register_cut(v,c);}
            }
        }
        // Each stored cut has a finite derivation from original complete
        // definitions. Composing one child cut yields a finite UP witness
        // under every assignment of the union support. Cycles cannot be
        // used circularly: only already constructed cuts are composed.
        for(int round=0;round<2;++round){
            for(int v=1;v<=input_.variables;++v){
                work_.take();
                auto& out=cuts_[static_cast<Id>(v)];
                if(out.empty()||out.size()>=max_cuts)continue;
                const auto snapshot=out;
                for(const auto& c:snapshot){
                    for(int x:c.vars){
                        if(x==v)throw std::logic_error("self-referential cut");
                        const auto& child=cuts_[static_cast<Id>(x)];
                        for(const auto& g:child){
                            work_.take();
                            if(out.size()>=max_cuts)break;
                            if(contains(g.vars,v))continue;
                            Clause rest=c.vars;rest.erase(std::lower_bound(rest.begin(),rest.end(),x));
                            auto support=unite(rest,g.vars);
                            if(support.size()>4||contains(support,v))continue;
                            Cut candidate{support,0};
                            for(unsigned m=0;m<(1U<<support.size());++m){
                                work_.take();
                                const bool value=evaluate(g,support,m);
                                if(evaluate(c,support,m,x,value))candidate.table|=1U<<m;
                            }
                            if(out.insert(candidate).second){++result_.compositions;register_cut(v,candidate);}
                        }
                    }
                }
            }
        }
    }
    void finish(const std::function<void(const Clause&)>& emit){
        if(lemmas_.empty())return;
        result_.formula=input_;
        result_.formula.clauses.insert(result_.formula.clauses.end(),lemmas_.begin(),lemmas_.end());
        for(const auto& c:proof_)emit(c);
        result_.proof_clauses=proof_.size();result_.applied=true;
    }
};
}
FunctionalResult functional_cuts(const Formula& input,std::uint64_t budget,
    const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted){
    FunctionalResult result;
    if(input.variables<1||input.variables>100000||input.clauses.size()>500000||budget==0||interrupted())return result;
    Work work{result.work,budget,interrupted};
    Engine engine(input,result,work);
    try{engine.run();}catch(const Stop&){}
    engine.finish(emit);return result;
}
}
