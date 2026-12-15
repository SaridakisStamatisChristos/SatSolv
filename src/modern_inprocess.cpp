#include "satsolv/solver.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace satsolv {
int Solver::root_inprocess(std::vector<Elimination>& extension){
    ProfileScope profile(*this,ProfilePhase::Inprocessing);
    if(decision_level()!=0)throw std::logic_error("BVE inprocessing requires root");
    if(stats_.inprocess_rounds>=8||timed_out())return timed_out()?-2:-1;
    const int initial=propagate();
    if(initial!=-1)return initial;
    ++stats_.inprocess_rounds;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(250);
    const auto stop=[&](){return timed_out()||std::chrono::steady_clock::now()>=deadline;};
    const auto workspace=std::min<std::uint64_t>(config_.preprocessing_workspace,128ULL*1024*1024);
    std::uint64_t left=workspace/2;
    const auto charge=[&](std::uint64_t n,std::uint64_t width){
        if(n>left/width)return false;
        left-=n*width;return true;
    };
    if(!charge(static_cast<std::uint64_t>(nvars_)+1,8))return -1;
    Formula snapshot;snapshot.variables=nvars_;
    std::vector<std::vector<int>> root_units;
    for(int l:trail_){
        if(!charge(1,64)||stop())return timed_out()?-2:-1;
        root_units.push_back({l});
    }
    for(const auto& c:clauses_){
        if(stop())return timed_out()?-2:-1;
        if(c.deleted)continue;
        if(!charge(1,64)||!charge(c.size,16))return -1;
        if(c.learnt)continue;
        std::vector<int> row;row.reserve(c.size);
        for(std::size_t k=0;k<c.size;++k)row.push_back(clause_lit(c,k));
        snapshot.clauses.push_back(std::move(row));
    }
    for(const auto& unit:root_units){
        log_clause(unit);snapshot.clauses.push_back(unit);
    }
    auto reduced=eliminate_bounded(snapshot,std::min<std::uint64_t>(config_.eliminate_budget,500000),
        [this](const std::vector<int>& c){log_clause(c);},stop,true,workspace/2);
    if(!reduced.applied||stop())return timed_out()?-2:-1;
    if(reduced.formula.clauses.size()==1&&reduced.formula.clauses[0].empty())return add_clause({},false);
    if(reduced.eliminations.empty()&&!reduced.subsumed&&!reduced.ssr_removed)return -1;
    std::vector<std::uint8_t> removed(static_cast<std::size_t>(nvars_)+1,0);
    for(const auto& e:reduced.eliminations)removed[static_cast<std::size_t>(e.variable)]=1;
    struct Retained{std::vector<int> lits;int birth,lbd;double activity;bool used;std::uint8_t tier;};
    std::vector<Retained> kept;
    for(int id:learnt_ids_){
        if(stop())return timed_out()?-2:-1;
        const auto& c=clauses_[static_cast<std::size_t>(id)];
        if(c.deleted)continue;
        std::vector<int> row;row.reserve(c.size);bool eligible=true;
        for(std::size_t k=0;k<c.size;++k){
            const int l=clause_lit(c,k);
            if(removed[static_cast<std::size_t>(var(l))]){eligible=false;break;}
            row.push_back(l);
        }
        if(eligible)kept.push_back({std::move(row),c.birth_lbd,c.lbd,c.activity,c.used,c.tier});
    }
    // Commit at root. Every transformed row has already been emitted if
    // needed. No old clause ID survives the watch database reconstruction.
    for(const auto& e:reduced.eliminations)decision_enabled_[static_cast<std::size_t>(e.variable)]=0;
    stats_.inprocess_eliminated+=reduced.eliminations.size();
    stats_.eliminated_variables+=reduced.eliminations.size();
    stats_.inprocess_subsumed+=reduced.subsumed;stats_.subsumed_clauses+=reduced.subsumed;
    stats_.preprocess_ssr+=reduced.ssr_removed;
    stats_.elimination_work+=reduced.elimination_work;
    stats_.elimination_attempts+=reduced.elimination_attempts;
    stats_.tautological_resolvents+=reduced.tautological_resolvents;
    for(auto& e:reduced.eliminations)extension.push_back(std::move(e));
    if(config_.omega_chrono_replay)omega_replay_barrier();
    clauses_.clear();learnt_ids_.clear();literal_arena_.clear();
    dead_descriptors_=dead_literals_=0;
    for(auto& w:watches_)w.clear();
    for(auto& w:binary_watches_)w.clear();
    std::fill(assigns_.begin(),assigns_.end(),static_cast<std::int8_t>(-1));
    std::fill(literal_values_.begin(),literal_values_.end(),static_cast<std::int8_t>(-1));
    std::fill(levels_.begin(),levels_.end(),0);std::fill(reasons_.begin(),reasons_.end(),-1);
    trail_.clear();trail_lim_.clear();qhead_=0;root_unsat_=false;
    target_depth_=target_shared_prefix_=0;
    if(config_.vmtf)vmtf_cursor_=vmtf_head_;
    order_heap_.reset(activity_,heap_rank_);
    for(int v=1;v<=nvars_;++v)if(decision_enabled_[static_cast<std::size_t>(v)])order_heap_.ensure(v);
    for(const auto& c:reduced.formula.clauses){
        const int id=add_clause(c,false);
        if(root_unsat_)return id;
    }
    for(const auto& r:kept){
        const int id=add_clause(r.lits,true,r.birth);
        auto& c=clauses_[static_cast<std::size_t>(id)];
        c.lbd=r.lbd;c.activity=r.activity;c.used=r.used;c.tier=r.tier;
        if(root_unsat_)return id;
        if(c.size==1&&!enqueue(clause_lit(c,0),id))return id;
    }
    return propagate();
}
} // namespace satsolv
