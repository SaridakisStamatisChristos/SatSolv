#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include <stdexcept>

namespace satsolv {
// Bounded positive-only reason-DAG closure, shared by both CDCL lanes.
// A reason is live, contains the assigned pivot, and every nonpivot literal
// is false under an earlier trail assignment. Backtracking retains the order
// of surviving assignments. Thus a proof can depend only on earlier nodes.
// A removed learned member has itself been proved from earlier nodes;
// recursively substituting these proofs preserves the closure when membership
// shrinks. Failed/incomplete proofs are never cached. No learned clauses,
// assignments or reasons are changed by this workspace.
class ReasonClosure {
    struct Frame {
        int lit;
        int reason;
        std::size_t next;
        bool pivot;
    };
    std::vector<std::uint8_t> state_; // 0 unseen, 1 active, 2 proved
    std::vector<std::size_t> touched_;
    std::vector<Frame> stack_;
    static std::size_t index(int lit) noexcept {
        return static_cast<std::size_t>(lit<0?-lit:lit);
    }
    bool abort() noexcept {
        for(const auto& f:stack_)state_[index(f.lit)]=0;
        stack_.clear();
        return false;
    }
public:
    static constexpr std::uint64_t limit=4096;
    void reset(std::size_t variables){
        state_.assign(variables+1,0);
        touched_.clear();stack_.clear();
        touched_.reserve(static_cast<std::size_t>(limit));
        stack_.reserve(static_cast<std::size_t>(limit));
    }
    void clear() noexcept {
        for(const auto v:touched_)state_[v]=0;
        touched_.clear();stack_.clear();
    }
    std::size_t bytes() const noexcept {
        return state_.capacity()*sizeof(std::uint8_t)+
            touched_.capacity()*sizeof(std::size_t)+stack_.capacity()*sizeof(Frame);
    }
    template<class Reason,class Size,class Literal,class Value,class Level,class Member>
    bool prove(int root,std::uint64_t& budget,std::uint64_t& work,std::uint64_t& hits,
               Reason reason,Size size,Literal literal,Value value,Level level,Member member){
        if(!stack_.empty()||budget>limit)throw std::logic_error("reason closure workspace contract");
        auto charge=[&](){
            if(!budget)return false;
            --budget;++work;return true;
        };
        auto enter=[&](int q){
            const auto v=index(q);
            const int rid=reason(q);
            if(rid<0||value(q)!=0||state_[v]||!charge())return false;
            if(touched_.size()>=static_cast<std::size_t>(limit)||
               stack_.size()>=static_cast<std::size_t>(limit))
                throw std::logic_error("reason closure budget accounting");
            state_[v]=1;touched_.push_back(v);
            stack_.push_back({q,rid,0,false});
            return true;
        };
        if(value(root)!=0)return false;
        if(state_[index(root)]==2){++hits;return true;}
        if(!enter(root))return false;
        while(!stack_.empty()){
            auto& f=stack_.back();
            if(f.next==size(f.reason)){
                if(!f.pivot)return abort();
                state_[index(f.lit)]=2;stack_.pop_back();continue;
            }
            if(!charge())return abort();
            const int q=literal(f.reason,f.next++);
            if(q==-f.lit){f.pivot=true;continue;}
            if(value(q)!=0)return abort();
            const auto v=index(q);
            // Do not mistake an active ancestor for an admissible leaf.
            if(state_[v]==1)return abort();
            if(level(q)==0||member(q))continue;
            if(state_[v]==2){++hits;continue;}
            if(!enter(q))return abort();
        }
        return true;
    }
};
} // namespace satsolv
