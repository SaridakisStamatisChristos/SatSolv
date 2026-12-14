#include "satsolv/solver.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
namespace satsolv {
void apply_qualified_profile(SolverConfig& c){
    c.target_phases=true;c.search_warmup=1000000;c.fast_core=true;
    c.fast_bcp=true;c.literal_cache=true;
    c.parity_refutation=true;c.parity_compact=true;c.parity_locality=true;
    c.parity_lrat_output=true;c.parity_or_collapse=true;c.parity_cardinality=true;c.parity_sparse_hall=true;
    c.local_walk=true;c.split_probe=true;c.reach_minimize=true;c.quotient_reach=true;
    c.specialized_hotpath=true;c.walk_tick_trigger=true;c.walk_reduced=true;
    c.x_cooperate=true;c.x_walk_decision_gap=131072;
}
void set_modern_feature(SolverConfig& c,const std::string& f,bool enabled){
    if(f=="retention"){c.modern_reduction=enabled?ReductionSchedule::Linear:ReductionSchedule::Fixed;c.modern_pressure=enabled;}
    else if(f=="pressure")c.modern_pressure=enabled;
    else if(f=="chrono")c.chronological=enabled;
    else if(f=="reuse")c.trail_reuse=enabled;
    else if(f=="vmtf")c.vmtf=enabled;
    else if(f=="rephase")c.rephase=enabled;
    else if(f=="locality")c.locality=enabled;
    else if(f=="preprocess")c.modern_preprocess=enabled;
    else if(f=="inprocess"){c.modern_inprocess=enabled;c.root_probe=enabled;}
    else if(f=="minimize"){c.deep_minimize=enabled;c.binary_minimize=enabled;}
    else if(f=="shrink")c.watched_vivify=enabled;
    else throw std::invalid_argument("unknown modern feature: "+f);
}
void apply_modern_profile(SolverConfig& c){
    for(const char* f:{"retention","chrono","reuse","vmtf","rephase","locality","preprocess","inprocess","minimize","shrink"})
        set_modern_feature(c,f,true);
    c.clause_decay=0.999;
}
std::uint64_t Solver::reduction_gap(ReductionSchedule mode,std::uint64_t k) noexcept {
    if(mode==ReductionSchedule::Sqrt)
        return static_cast<std::uint64_t>(1000.0L*std::sqrt(static_cast<long double>(k)+1.0L));
    const std::uint64_t base=mode==ReductionSchedule::Linear3000?3000:2000;
    const auto max=std::numeric_limits<std::uint64_t>::max();
    return k>(max-base)/300?max:base+300*k;
}
void Solver::advance_reduction(){
    reduce_database();
    const auto gap=reduction_gap(config_.modern_reduction,stats_.reductions);
    const auto max=std::numeric_limits<std::uint64_t>::max();
    next_reduce_=gap>max-stats_.conflicts?max:stats_.conflicts+gap;
    stats_.next_reduction=next_reduce_;
}
bool Solver::focused_vmtf() const noexcept{return config_.vmtf&&!x_search_.stable();}
void Solver::vmtf_touch(int v){
    if(v==vmtf_head_)return;
    const auto i=static_cast<std::size_t>(v);
    const int prev=vmtf_prev_[i],next=vmtf_next_[i];
    if(prev)vmtf_next_[static_cast<std::size_t>(prev)]=next;
    if(next)vmtf_prev_[static_cast<std::size_t>(next)]=prev;
    vmtf_prev_[i]=0;vmtf_next_[i]=vmtf_head_;
    if(vmtf_head_)vmtf_prev_[static_cast<std::size_t>(vmtf_head_)]=v;
    vmtf_head_=vmtf_cursor_=v;
    if(vmtf_clock_==std::numeric_limits<std::uint64_t>::max()){
        vmtf_clock_=static_cast<std::uint64_t>(nvars_);
        auto stamp=vmtf_clock_;
        for(int u=vmtf_head_;u;u=vmtf_next_[static_cast<std::size_t>(u)])
            vmtf_stamp_[static_cast<std::size_t>(u)]=stamp--;
    }else vmtf_stamp_[i]=++vmtf_clock_;
}
int Solver::conflict_level(int cid) const{
    const auto& c=clauses_[static_cast<std::size_t>(cid)];
    int level=0;
    for(std::size_t i=0;i<c.size;++i)
        level=std::max(level,levels_[static_cast<std::size_t>(var(clause_lit(c,i)))]);
    return level;
}
int Solver::restart_level() const{
    if(decision_level()<2||nvars_>262144)return 0;
    const auto better=[&](int a,int b){
        const auto i=static_cast<std::size_t>(a),j=static_cast<std::size_t>(b);
        if(focused_vmtf())return vmtf_stamp_[i]>vmtf_stamp_[j];
        return activity_[i]!=activity_[j]?activity_[i]>activity_[j]:
            heap_rank_[i]!=heap_rank_[j]?heap_rank_[i]<heap_rank_[j]:a<b;
    };
    int best=0;
    for(int v=1;v<=nvars_;++v){
        const auto i=static_cast<std::size_t>(v);
        if(assigns_[i]<0&&decision_enabled_[i]&&(!best||better(v,best)))best=v;
    }
    if(!best)return 0;
    int level=0;
    while(level<decision_level()-1){
        const auto p=trail_lim_[static_cast<std::size_t>(level)];
        if(p>=trail_.size()||!better(var(trail_[p]),best))break;
        ++level;
    }
    return level;
}
void Solver::remember_phase(){
    if(trail_.size()<=best_phase_depth_)return;
    best_phase_depth_=trail_.size();best_phase_=saved_phase_;
    for(int lit:trail_)best_phase_[static_cast<std::size_t>(var(lit))]=static_cast<std::int8_t>(lit>0);
}
void Solver::apply_rephase(){
    if(decision_level()!=0)throw std::logic_error("rephase requires root");
    switch(stats_.rephases%4){
        case 0:saved_phase_=best_phase_;break;
        case 1:saved_phase_=original_phase_;break;
        case 2:saved_phase_=original_phase_;for(auto& p:saved_phase_)p=static_cast<std::int8_t>(1-p);break;
        default:saved_phase_=walker_phase_.size()==saved_phase_.size()?walker_phase_:best_phase_;break;
    }
    for(int lit:trail_)saved_phase_[static_cast<std::size_t>(var(lit))]=static_cast<std::int8_t>(lit>0);
    std::fill(target_phase_.begin(),target_phase_.end(),static_cast<std::int8_t>(-1));
    target_depth_=target_shared_prefix_=best_phase_depth_=0;
    ++stats_.rephases;
    const auto max=std::numeric_limits<std::uint64_t>::max();
    const auto base=std::min<std::uint64_t>(1000000,config_.rephase_interval);
    const auto gap=std::min<std::uint64_t>(1000000,base+std::min<std::uint64_t>(stats_.rephases,198)*std::max<std::uint64_t>(1,base/2));
    next_rephase_=gap>max-stats_.conflicts?max:stats_.conflicts+gap;
}
void Solver::repack_literals(){
    // Preserve IDs, reasons, watch order and each clause's watched prefix.
    // Reorder only literal backing ranges by watched variable and size.
    if(timed_out()||literal_arena_.size()>8000000||clauses_.size()>1000000)return;
    if(dead_descriptors_)compact_clause_arena();
    std::vector<std::size_t> ids(clauses_.size());std::iota(ids.begin(),ids.end(),std::size_t{0});
    const auto key=[&](std::size_t id){const auto& c=clauses_[id];return c.size?var(clause_lit(c,0)):0;};
    std::sort(ids.begin(),ids.end(),[&](std::size_t a,std::size_t b){
        const int x=key(a),y=key(b);
        if(x!=y)return x<y;
        if(clauses_[a].size!=clauses_[b].size)return clauses_[a].size<clauses_[b].size;
        return a<b;
    });
    if(timed_out())return;
    std::vector<int> arena;arena.reserve(literal_arena_.size());
    for(auto id:ids){auto& c=clauses_[id];const auto old=c.offset;c.offset=arena.size();
        arena.insert(arena.end(),literal_arena_.begin()+static_cast<std::ptrdiff_t>(old),
            literal_arena_.begin()+static_cast<std::ptrdiff_t>(old+c.size));}
    literal_arena_.swap(arena);
    ++stats_.locality_repacks;stats_.locality_literals+=literal_arena_.size();
}
} // namespace satsolv
