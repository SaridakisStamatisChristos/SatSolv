#include "satsolv/solver.hpp"
#include "satsolv/parity.hpp"
#include <algorithm>
#include <bit>
#include <random>
#include <set>

#include <cassert>
#include <iostream>
#include <limits>

namespace satsolv {
struct SolverSearchTestAccess {
    static void component_integration(){
        SolverConfig cfg;cfg.residual_component_solve=true;cfg.congruence=false;
        Solver solver(cfg);solver.reset(40);
        solver.start_time_=std::chrono::steady_clock::now();
        // A connected root formula separates only after decision +1.
        for(int x:{-2,2})for(int y:{-3,3})solver.add_clause({-1,x,y},false);
        for(int v=4;v<40;v+=2)solver.add_clause({-1,v,v+1},false);
        assert(solver.propagate()==-1);
        SolveOutput out;
        assert(solver.try_components(out)==-1&&out.result==SolveResult::Unknown);
        solver.trail_lim_.push_back(solver.trail_.size());++solver.stats_.decisions;
        assert(solver.enqueue(1,-1)&&solver.propagate()==-1);
        const int conflict=solver.try_components(out);
        assert(conflict>=0&&solver.stats_.component_conditional_lemmas==1);
        std::vector<int> learned;int backtrack=-1;
        solver.analyze(conflict,learned,backtrack);
        assert(learned==std::vector<int>{-1}&&backtrack==0);
        solver.cancel_until(backtrack);
        const int learned_id=solver.add_clause(learned,true,1);
        assert(solver.enqueue(-1,learned_id)&&solver.propagate()==-1);
        // Same solver object must not retain old cache/attempt state.
        Formula f;f.variables=40;
        for(int v=1;v<40;v+=2)f.clauses.push_back({v,v+1});
        const auto first=solver.solve(f);
        assert(first.result==SolveResult::Sat&&first.stats.component_models==1);
        assert(first.stats.component_lemmas==0);
        for(const auto& c:f.clauses){
            bool ok=false;for(int l:c)ok|=first.model[static_cast<std::size_t>(l-1)]==l;
            assert(ok);
        }
        const auto second=solver.solve(f);
        assert(second.model==first.model&&second.stats.component_cache_hits==0&&second.stats.component_attempts==1);
    }
    static std::vector<int> quotient_reach_witness(){
        SolverConfig config;config.reach_minimize=true;config.quotient_reach=true;
        config.reach_minimize_start=0;config.reach_minimize_budget=96;
        Solver solver(config);solver.reset(12);
        solver.add_clause({-2,3},false);solver.add_clause({-3,4},false);
        // Original clause {1,2,4,5} is itself RUP using these two parents.
        solver.add_clause({1,2,4,5,6},false);solver.add_clause({1,2,4,5,-6},false);
        std::vector<int> c{1,2,4,5};
        solver.configure_quotient_reach();
        assert(!solver.reach_policy_enabled()&&solver.reach_marks_.empty());
        solver.minimize_clause(c);assert(c.size()==4&&solver.stats_.reach_minimize_work==0);
        for(int v=7;v<=11;++v)solver.decision_enabled_[static_cast<std::size_t>(v)]=0;
        solver.configure_quotient_reach();
        assert(!solver.reach_policy_enabled()&&solver.stats_.quotient_reach_removed_variables==5);
        solver.decision_enabled_[12]=0;
        solver.configure_quotient_reach();
        assert(solver.reach_policy_enabled()&&solver.stats_.quotient_reach_removed_variables==6);
        solver.minimize_clause(c);
        assert((c==std::vector<int>{1,4,5}));
        assert(solver.stats_.reach_minimize_removed==1&&solver.stats_.reach_minimize_work>0);
        solver.reset(12);assert(!solver.reach_policy_enabled()&&solver.reach_marks_.empty());
        return c;
    }
    static void reach_minimize_invariants(){
        SolverConfig config;config.reach_minimize=true;config.reach_minimize_start=0;config.reach_minimize_budget=64;
        Solver solver(config);solver.reset(6);
        // 2 -> 3 -> 4. In a clause containing 2 and 4, 2 is redundant.
        solver.add_clause({-2,3},false);solver.add_clause({-3,4},false);
        std::vector<int> c{1,2,4,5};
        solver.minimize_clause(c);
        assert((c==std::vector<int>{1,4,5}));
        assert(solver.stats_.reach_minimize_removed==1&&solver.stats_.reach_minimize_work<=64);
        solver.config_.reach_minimize_budget=1;c={1,2,4,5};
        solver.minimize_clause(c);assert((c==std::vector<int>{1,2,4,5}));
        solver.config_.reach_minimize_budget=64;c={1,2,5,6};
        solver.minimize_clause(c);assert((c==std::vector<int>{1,2,5,6}));
        solver.reach_epoch_=std::numeric_limits<std::uint64_t>::max();
        c={1,2,4,5};solver.minimize_clause(c);assert(c.size()==3);
        solver.reset(6);assert(solver.reach_epoch_==0&&solver.stats_.reach_minimize_removed==0);
        // A failed-literal path alone is deliberately not used.
        solver.add_clause({-2,3},false);solver.add_clause({-3,-2},false);
        c={1,2,4};solver.minimize_clause(c);assert((c==std::vector<int>{1,2,4}));
        solver.config_.reach_minimize_start=1;c={1,2,4};
        solver.minimize_clause(c);assert(c.size()==3);
    }
    static void split_probe_invariants(){
        SolverConfig config;config.fast_core=true;config.literal_cache=true;
        Solver solver(config);solver.reset(5);
        // Neither branch is inconsistent; both entail 4 via different paths.
        for(const auto& c:std::vector<std::vector<int>>{{-1,2},{1,3},{-2,4},{-3,4},{4,5}})
            solver.add_clause(c,false);
        assert(solver.split_probe_database(0)==-1&&solver.stats_.split_probe_work==0);
        const auto old=solver.saved_phase_;
        assert(solver.split_probe_database(100000)==-1);
        assert(solver.value_lit(4)==1&&solver.stats_.split_probe_units>0&&solver.stats_.split_probe_binaries>=2);
        assert(solver.decision_level()==0&&!solver.probing_&&solver.stats_.split_probe_work<=100000);
        for(int v=1;v<=5;++v)if(solver.assigns_[static_cast<std::size_t>(v)]<0)
            assert(solver.saved_phase_[static_cast<std::size_t>(v)]==old[static_cast<std::size_t>(v)]);
        solver.reset(4);
        for(const auto& c:std::vector<std::vector<int>>{{-1,2},{-1,-2},{1,3},{1,-3}})solver.add_clause(c,false);
        assert(solver.split_probe_database(100000)>=0);
        assert(solver.decision_level()==0&&!solver.probing_);
        solver.reset(4);
        solver.add_clause({-1,2},false);solver.add_clause({1,3},false);
        for(std::uint64_t budget:{1ULL,8ULL,32ULL}){
            const auto before=solver.stats_.split_probe_work;
            assert(solver.split_probe_database(budget)==-1);
            assert(solver.stats_.split_probe_work-before<=budget&&solver.decision_level()==0&&!solver.probing_);
        }
    }
    static void scores_and_tiers() {
        SolverConfig config; config.rank_lbd = true;
        Solver solver(config); solver.reset(3);
        solver.levels_ = {0, 3, 2, 1};
        const std::vector<int> literals{-1, -2, -3};
        const int birth = solver.compute_lbd(literals);
        assert(birth == 3);
        const int cid = solver.add_clause(literals, true, birth);
        auto& clause = solver.clauses_[static_cast<std::size_t>(cid)];
        assert(clause.birth_lbd == 3 && clause.lbd == 2);
        assert(!solver.protected_clause(clause));
        solver.levels_[1] = 2; // UIP asserted at the backjump level.
        assert(solver.compute_lbd(literals) == 2);
        assert(solver.compute_antecedent_lbd(clause, 1) == 2);
        solver.levels_[2] = 1;
        assert(solver.compute_antecedent_lbd(clause, 1) == 1);
        clause.lbd = 1;
        assert(!solver.protected_clause(clause)); // ranking never promotes.
        solver.level_epoch_ = std::numeric_limits<std::uint64_t>::max();
        assert(solver.compute_antecedent_lbd(clause, 1) == 1);
        assert(clause.birth_lbd == 3);
        solver.config_.rank_lbd = false;
        assert(solver.protected_clause(clause)); // legacy admission, preserved.
        solver.config_.fixed_lbd_tier = true;
        assert(!solver.protected_clause(clause));
        clause.birth_lbd = 2;
        assert(solver.protected_clause(clause));
        assert(sizeof(Solver::Clause) <= 40); // no per-clause memory expansion on this ABI.
    }

    static void recent_use_and_locks() {
        SolverConfig config; config.recent_use = true;
        Solver solver(config); solver.reset(8);
        for (int i = 0; i < 6; ++i) solver.add_clause({1, 2, i + 3}, true, 4);
        solver.clauses_[0].used = true;
        solver.clauses_[1].used = true; solver.clauses_[1].reason_refs = 1;
        solver.clauses_[2].birth_lbd = solver.clauses_[2].lbd = 2;
        solver.clauses_[2].used = true;
        solver.reduce_database();
        assert(!solver.clauses_[0].deleted && !solver.clauses_[0].used);
        assert(!solver.clauses_[1].deleted && !solver.clauses_[1].used);
        assert(!solver.clauses_[2].deleted && !solver.clauses_[2].used);
        assert(solver.stats_.recent_use_kept == 1);
        solver.reduce_database();
        assert(solver.clauses_[0].deleted); // stale use does not mean forever protected.
        assert(!solver.clauses_[1].deleted && !solver.clauses_[2].deleted);
    }

    static void targets_and_reason_budget() {
        SolverConfig config; config.target_phases = true; config.reason_bump = true;
        Solver solver(config); solver.reset(5);
        solver.trail_lim_.push_back(0);
        assert(solver.enqueue(1, -1)); assert(solver.enqueue(2, -1));
        solver.capture_target(); assert(solver.stats_.target_phase_writes == 2);
        solver.cancel_until(0); assert(solver.target_shared_prefix_ == 0);
        solver.trail_lim_.push_back(0);
        assert(solver.enqueue(-1, -1)); assert(solver.enqueue(3, -1)); assert(solver.enqueue(4, -1));
        solver.capture_target();
        assert(solver.stats_.target_phase_writes == 5 && solver.target_phase_[1] == 0);
        solver.cancel_until(0);
        const int decision = solver.pick_branch_lit();
        assert(decision == -1 && solver.stats_.target_decisions == 1);
        solver.reset(5); // no target or reason marks leak between solve calls.
        assert(solver.target_depth_ == 0 && solver.target_shared_prefix_ == 0);
        assert(solver.target_phase_[1] == -1 && solver.stats_.target_decisions == 0);
        const int cid = solver.add_clause({1, 2, 4}, false);
        solver.reasons_[4] = cid; solver.levels_ = {0, 1, 2, 0, 2, 0};
        solver.config_.reason_bump_budget = 0;
        solver.bump_reason_variables({-4}); assert(solver.stats_.reason_bump_scans == 0);
        solver.config_.reason_bump_budget = 6;
        solver.bump_reason_variables({-4, -4});
        assert(solver.stats_.reason_bump_scans == 6 && solver.stats_.reason_bumps == 2);
        solver.reason_bump_epoch_ = std::numeric_limits<std::uint64_t>::max();
        solver.bump_reason_variables({-4}); assert(solver.stats_.reason_bumps == 4);
    }

    static void delayed_activation() {
        SolverConfig config; config.rank_lbd = config.target_phases = config.reason_bump = config.recent_use = true;
        config.search_warmup = 1000;
        Solver solver(config); solver.reset(4);
        assert(!solver.search_active_);
        const int cid = solver.add_clause({1, 2, 3}, true, 3);
        auto& c = solver.clauses_[static_cast<std::size_t>(cid)];
        assert(c.lbd == 3 && !solver.protected_clause(c));
        solver.stats_.conflicts = 1000;
        solver.activate_search();
        assert(c.lbd == 2 && c.birth_lbd == 3 && !solver.protected_clause(c));
        assert(solver.search_active_ && solver.stats_.search_activations == 1);
        assert(solver.next_target_reset_ == 1000 + config.target_window);
        solver.activate_search(); assert(solver.stats_.search_activations == 1);
        const int fresh = solver.add_clause({1,2,4}, true, 3);
        assert(solver.clauses_[static_cast<std::size_t>(fresh)].lbd == 2);
        solver.reset(4); assert(!solver.search_active_ && solver.stats_.search_activations == 0);
        solver.config_.search_warmup = 0;
        solver.config_.search_warmup_seconds = 1.0;
        solver.start_time_ = std::chrono::steady_clock::now();
        solver.maybe_activate_search(); assert(!solver.search_active_);
        solver.start_time_ -= std::chrono::seconds(2);
        solver.maybe_activate_search(); assert(solver.search_active_ && solver.stats_.search_activations == 1);
    }

    // Independent scalar-value BCP versus specialized cached and uncached
    // assignment paths: compare the full observable search state, including
    // conflict selection, reason references, watcher movement and budget stop.
    // The lower-level literal -5 is removed by minimization. Clearing
    // marks from the *minimized* clause would leak its mark into the next
    // conflict. Repeat the same valid two-level implication DAG to detect it.
    static void uip_cleanup_before_minimization() {
        for (bool specialized : {false,true}) {
            SolverConfig config;
            config.specialized_hotpath=specialized;
            config.fast_core=true;
            Solver solver(config);solver.reset(5);
            const int lower=solver.add_clause({-1,5},false);
            const int left=solver.add_clause({-2,3},false);
            const int right=solver.add_clause({-2,4},false);
            const int conflict=solver.add_clause({-1,-5,-3,-4},false);
            for (int repeat=0;repeat<32;++repeat) {
                solver.trail_lim_.push_back(solver.trail_.size());
                assert(solver.enqueue(1,-1));assert(solver.enqueue(5,lower));
                solver.trail_lim_.push_back(solver.trail_.size());
                assert(solver.enqueue(2,-1));
                assert(solver.enqueue(3,left));assert(solver.enqueue(4,right));
                std::vector<int> learnt;int backtrack=-1;
                solver.analyze(conflict,learnt,backtrack);
                assert((learnt==std::vector<int>{-2,-1})&&backtrack==1);
                assert(std::all_of(solver.analyze_seen_.begin(),solver.analyze_seen_.end(),
                                   [](auto mark){return mark==0;}));
                solver.cancel_until(0);
                assert(solver.trail_.empty());
                for(const auto& c:solver.clauses_)assert(c.reason_refs==0);
            }
        }
    }

    static void propagation_assignment_equivalence() {
        std::mt19937 rng(0x424350);
        for (bool cached : {false,true}) {
            for (int trial=0; trial<100; ++trial) {
                SolverConfig reference_config;
                SolverConfig fast_config;
                fast_config.fast_bcp=true;
                fast_config.literal_cache=cached;
                Solver reference(reference_config), fast(fast_config);
                constexpr int n=16;
                reference.reset(n);fast.reset(n);
                for (int ci=0;ci<40;++ci) {
                    const auto width=static_cast<std::size_t>(2+rng()%4);
                    std::vector<int> clause;
                    std::set<int> used;
                    while (clause.size()<width) {
                        const int v=1+static_cast<int>(rng()%n);
                        if(used.insert(v).second) clause.push_back(rng()&1U?v:-v);
                    }
                    assert(reference.add_clause(clause,false)==fast.add_clause(clause,false));
                }
                auto equal=[&](){
                    assert(reference.assigns_==fast.assigns_&&reference.levels_==fast.levels_);
                    assert(reference.reasons_==fast.reasons_&&reference.trail_==fast.trail_);
                    assert(reference.saved_phase_==fast.saved_phase_&&reference.trail_lim_==fast.trail_lim_);
                    assert(reference.qhead_==fast.qhead_&&reference.literal_arena_==fast.literal_arena_);
                    assert(reference.stats_.propagations==fast.stats_.propagations);
                    assert(reference.stats_.max_trail==fast.stats_.max_trail);
                    assert(reference.clauses_.size()==fast.clauses_.size());
                    for(std::size_t i=0;i<reference.clauses_.size();++i){
                        assert(reference.clauses_[i].reason_refs==fast.clauses_[i].reason_refs);
                        assert(reference.clauses_[i].scan_cursor==fast.clauses_[i].scan_cursor);
                    }
                    assert(reference.watches_.size()==fast.watches_.size());
                    for(std::size_t i=0;i<reference.watches_.size();++i){
                        const auto& a=reference.watches_[i];const auto& b=fast.watches_[i];
                        assert(a.size()==b.size());
                        for(std::size_t j=0;j<a.size();++j)
                            assert(a[j].clause==b[j].clause&&a[j].blocker==b[j].blocker);
                    }
                    if(cached){
                        for(int v=1;v<=n;++v) for(int lit:{v,-v})
                            assert(reference.value_lit(lit)==fast.literal_values_[static_cast<std::size_t>(fast.lit_index(lit))]);
                    }else assert(fast.literal_values_.empty());
                };
                equal();
                for(int step=0;step<40;++step){
                    std::vector<int> free;
                    for(int v=1;v<=n;++v)if(reference.assigns_[static_cast<std::size_t>(v)]<0)free.push_back(v);
                    if(free.empty()){reference.cancel_until(0);fast.cancel_until(0);equal();continue;}
                    int lit=free[rng()%free.size()];if(rng()&1U)lit=-lit;
                    reference.trail_lim_.push_back(reference.trail_.size());
                    fast.trail_lim_.push_back(fast.trail_.size());
                    assert(reference.enqueue(lit,-1)&&fast.enqueue(lit,-1));
                    int a,b;
                    if(step%3==0){
                        const std::uint64_t budget=1+rng()%100;
                        reference.probing_=fast.probing_=true;
                        reference.probe_left_=fast.probe_left_=budget;
                        a=reference.propagate_budgeted();b=fast.propagate_budgeted();
                        reference.probing_=fast.probing_=false;
                        assert(reference.probe_left_==fast.probe_left_);
                        assert(reference.stats_.probe_work==fast.stats_.probe_work);
                    }else{
                        a=reference.propagate();b=fast.propagate();
                    }
                    assert(a==b);equal();
                    if(a!=-1||step%5==4){
                        reference.cancel_until(0);fast.cancel_until(0);equal();
                    }
                }
                reference.cancel_until(0);fast.cancel_until(0);equal();
                reference.reset(0);fast.reset(0);
                assert(reference.literal_values_.empty()&&fast.literal_values_.empty());
            }
        }
    }

    static void literal_cache_invariants() {
        SolverConfig config; config.literal_cache = true; config.fast_bcp = true;
        Solver solver(config); solver.reset(5);
        auto check = [&]() {
            for (int v = 1; v <= 5; ++v) for (int lit : {v,-v})
                assert(solver.value_lit(lit) == solver.literal_values_[static_cast<std::size_t>(solver.lit_index(lit))]);
        };
        check();
        solver.add_clause({1}, false);
        solver.add_clause({-1,2}, false);
        solver.add_clause({-2,-3,4}, false);
        assert(solver.propagate() == -1);
        check();
        solver.trail_lim_.push_back(solver.trail_.size());
        assert(solver.enqueue(3,-1));
        assert(solver.propagate() == -1 && solver.assigns_[4] == 1);
        check(); solver.cancel_until(0); check();
        assert(solver.assigns_[3] < 0 && solver.assigns_[4] < 0 && solver.assigns_[2] == 1);
        solver.reset(5); check();
    }

    static void deep_minimization(){
        SolverConfig config;config.deep_minimize=true;config.deep_minimize_budget=64;
        Solver solver(config);solver.reset(5);
        solver.add_clause({-1,2},false);solver.add_clause({-2,3},false);
        solver.trail_lim_.push_back(0);assert(solver.enqueue(1,-1));assert(solver.propagate()==-1);
        assert(solver.value_lit(3)==1);
        solver.trail_lim_.push_back(solver.trail_.size());assert(solver.enqueue(5,-1));
        std::vector<int> learnt{-5,-3,-1};
        solver.minimize_clause(learnt);assert((learnt==std::vector<int>{-5,-1}));
        assert(solver.stats_.deep_minimize_removed==1&&solver.stats_.deep_minimize_work<=64);
        solver.config_.deep_minimize_budget=1;learnt={-5,-3,-1};solver.minimize_clause(learnt);
        assert((learnt==std::vector<int>{-5,-3,-1}));
        solver.config_.deep_minimize_budget=64;learnt={-5,-3,-4};solver.minimize_clause(learnt);
        assert((learnt==std::vector<int>{-5,-3,-4}));
        solver.deep_epoch_=std::numeric_limits<std::uint64_t>::max();
        learnt={-5,-3,-1};solver.minimize_clause(learnt);assert(learnt.size()==2);
        solver.reset(5);assert(solver.deep_epoch_==0&&solver.stats_.deep_minimize_removed==0);
    }
    static void root_probing() {
        SolverConfig config; config.root_probe = true; config.probe_start = 0;
        Solver solver(config); solver.reset(4);
        solver.add_clause({-1, 2}, false); solver.add_clause({-1, 3}, false);
        solver.add_clause({-2, -3, 4}, false);
        const auto phases = solver.saved_phase_;
        assert(solver.probe_database(10000) == -1);
        assert(solver.stats_.probe_binaries > 0 && solver.stats_.probe_attempts > 0);
        assert(solver.decision_level() == 0 && solver.trail_.empty());
        assert(solver.saved_phase_ == phases);
        for (const auto& c : solver.clauses_) assert(c.reason_refs == 0);
        solver.reset(4);
        assert(!solver.probing_ && solver.probe_left_ == 0 && solver.next_probe_ == 0);
        assert(solver.stats_.probe_attempts == 0 && solver.stats_.probe_binaries == 0);
        solver.add_clause({-1, 2}, false); solver.add_clause({-1, 3}, false);
        solver.add_clause({-2, -3, 4}, false);
        assert(solver.probe_database(1) == -1);
        assert(solver.stats_.probe_work <= 1 && solver.decision_level() == 0 && solver.trail_.empty());
        assert(solver.saved_phase_ == phases);
        const auto f = parse_dimacs_text("p cnf 4 3\n-1 2 0\n-1 3 0\n-2 -3 4 0\n");
        const auto first = solver.solve(f), second = solver.solve(f);
        assert(first.result == SolveResult::Sat && second.result == SolveResult::Sat);
        assert(first.model == second.model && first.stats.probe_binaries == second.stats.probe_binaries);
    }
};
}

namespace {
using C=std::vector<int>;
using F=satsolv::Formula;
int sv(int l){return l<0?-l:l;}
bool rup(const std::vector<C>& database,const C& clause,int n) {
    std::vector<int> a(static_cast<std::size_t>(n)+1,-1);
    auto assign=[&](int l) {
        auto& v=a[static_cast<std::size_t>(sv(l))];
        if(v>=0)return v==(l>0?1:0);
        v=l>0?1:0;return true;
    };
    for(int l:clause)if(!assign(-l))return true;
    bool changed=true;
    while(changed){
        changed=false;
        for(const auto& c:database){
            bool sat=false;int count=0,last=0;
            for(int l:c){const auto v=a[static_cast<std::size_t>(sv(l))];
                if(v<0){++count;last=l;}else if(v==(l>0?1:0)){sat=true;break;}}
            if(sat)continue;
            if(count==0)return true;
            if(count==1){if(!assign(last))return true;changed=true;}
        }
    }
    return false;
}
bool rat(const std::vector<C>& db,const C& c,int n){
    if(rup(db,c,n))return true;
    if(c.empty())return false;
    const int pivot=c.front();
    for(const auto& d:db){
        if(std::find(d.begin(),d.end(),-pivot)==d.end())continue;
        C resolvent;
        for(int l:c)if(l!=pivot)resolvent.push_back(l);
        for(int l:d)if(l!=-pivot)resolvent.push_back(l);
        std::sort(resolvent.begin(),resolvent.end());
        resolvent.erase(std::unique(resolvent.begin(),resolvent.end()),resolvent.end());
        if(!rup(db,resolvent,n))return false;
    }
    return true;
}
void xor_row(F& f,const C& vars,bool rhs) {
    for(unsigned m=0;m<(1U<<vars.size());++m){
        if(((std::popcount(m)&1)!=0)==rhs)continue;
        C c;for(std::size_t j=0;j<vars.size();++j)c.push_back((m&(1U<<j))?-vars[j]:vars[j]);
        f.clauses.push_back(c);
    }
}
F graph(int n,bool odd){
    F f{n+n/2,{}};
    for(int i=0;i<n;++i)xor_row(f,{i+1,(i+n-1)%n+1,n+1+i%(n/2)},odd&&i==0);
    return f;
}
void check_parity(const F& f,bool expected){
    const auto x=satsolv::refute_parity(f,100000000,[]{return false;});
    assert(x.refuted==expected&&x.work<=100000000);
    if(!expected){assert(x.proof.empty());return;}
    assert(!x.proof.empty()&&x.proof.back().empty());
    auto db=f.clauses;
    for(const auto& c:x.proof){assert(rat(db,c,x.proof_variables));db.push_back(c);}
}
void compact_parity_invariants(){
    auto empty=graph(6,true);empty.clauses.push_back({});
    for(const auto& f:{graph(6,true),graph(8,true),F{1,{{1},{-1}}},empty}){
        for(int policy:{0,1,2}){
        const auto r=satsolv::refute_parity(f,100000000,[]{return false;},true,false,policy>0,policy==2);
        assert(r.refuted&&!r.proof.empty()&&r.proof.back().empty());
        auto db=f.clauses;std::size_t cursor=0;
        for(std::size_t i=0;i<r.proof.size();++i){
            const auto& c=r.proof[i];assert(rat(db,c,r.proof_variables));db.push_back(c);
            while(cursor<r.deletions.size()&&r.deletions[cursor].first==i){
                const auto index=r.deletions[cursor++].second;assert(index<=i);
                auto key=r.proof[index];std::sort(key.begin(),key.end());
                const auto it=std::find_if(db.begin(),db.end(),[&](auto x){std::sort(x.begin(),x.end());return x==key;});
                assert(it!=db.end()&&key.size()>1);db.erase(it);
            }
        }
        assert(cursor==r.deletions.size());
        if(f.variables>1)assert(cursor>0);
        if(policy==2){
            assert(r.hints.size()==r.proof.size());
            assert(r.proof.size()+r.pruned_records==r.attempted_records);
        }
        }
    }
}
void parity_invariants(){
    compact_parity_invariants();
    check_parity(graph(6,true),true);
    check_parity(graph(6,false),false);
    F f{6,{}};
    xor_row(f,{1,2,3},false);xor_row(f,{2,3,4},false);
    xor_row(f,{1,4},true);xor_row(f,{4,5,6},false);
    // Component has odd-degree variables, so sparse elimination is required.
    check_parity(f,true);
    auto incomplete=graph(6,true);incomplete.clauses.pop_back();
    check_parity(incomplete,false);
    F duplicate{3,{{1,2,3},{1,2,3},{1,2,3},{1,2,3}}};
    check_parity(duplicate,false);
    F wide{6,{}};xor_row(wide,{1,2,3,4,5,6},true);xor_row(wide,{1,2,3,4,5,6},false);
    check_parity(wide,true);
    F single{1,{{1},{-1}}};check_parity(single,true);
    const auto g=graph(8,true);
    for(std::uint64_t budget:{0ULL,1ULL,100ULL,1000ULL,10000ULL}){
        const auto x=satsolv::refute_parity(g,budget,[]{return false;});
        assert(x.work<=budget);
        if(!x.refuted)assert(x.proof.empty());
        else {auto db=g.clauses;for(const auto& c:x.proof){assert(rat(db,c,x.proof_variables));db.push_back(c);}}
    }
    for(int stop=1;stop<25;++stop){
        int calls=0;
        const auto x=satsolv::refute_parity(g,100000000,[&]{return ++calls>=stop;});
        if(!x.refuted)assert(x.proof.empty());
        else assert(x.proof.back().empty());
    }
    std::mt19937 rng(2911);
    for(int k=0;k<8;++k){
        auto x=graph(6,true);
        for(auto& c:x.clauses)std::shuffle(c.begin(),c.end(),rng);
        std::shuffle(x.clauses.begin(),x.clauses.end(),rng);
        check_parity(x,true);
    }
    satsolv::SolverConfig config;config.parity_refutation=true;config.fast_core=true;config.literal_cache=true;
    satsolv::Solver solver(config);
    const auto a=solver.solve(g);assert(a.result==satsolv::SolveResult::Unsat&&a.stats.parity_refuted==1&&a.stats.conflicts==0);
    const auto b=solver.solve(graph(6,false));assert(b.result==satsolv::SolveResult::Sat&&b.stats.parity_refuted==0);
    const auto c=solver.solve(g);assert(c.stats.parity_proof_clauses==a.stats.parity_proof_clauses&&c.stats.parity_work==a.stats.parity_work);
}
}
// Differential check against the general update API AND an independent
// linear priority oracle. Exercise ties, absent keys, reset, score decreases
// through the general API, monotone increases, and global rebuilds.
static void specialized_heap_invariants() {
    std::mt19937_64 g(0x48454150);
    for (int n : {1,2,3,7,31,127}) {
        for (int repeat=0;repeat<4;++repeat) {
            std::vector<double> scores(static_cast<std::size_t>(n)+1,0.0);
            std::vector<std::uint64_t> ranks(scores.size(),0);
            satsolv::IndexedHeap reference, candidate;
            reference.reset(scores,ranks); candidate.reset(scores,ranks);
            std::set<int> active;
            auto best=[&](){
                int b=*active.begin();
                for(int v:active){
                    const auto i=static_cast<std::size_t>(v),j=static_cast<std::size_t>(b);
                    if(scores[i]>scores[j]||(scores[i]==scores[j]&&
                       (ranks[i]<ranks[j]||(ranks[i]==ranks[j]&&v<b))))b=v;
                }
                return b;
            };
            for(int step=0;step<5000;++step){
                const int v=1+static_cast<int>(g()%static_cast<std::uint64_t>(n));
                const auto i=static_cast<std::size_t>(v);
                const auto op=g()%100;
                const bool fast=(g()&1U)!=0;
                if(op<25&&!active.empty()){
                    const int b=best();assert(reference.pop()==b);assert(candidate.pop()==b);active.erase(b);
                }else if(op<30){
                    for(int x=1;x<=n;++x){
                        scores[static_cast<std::size_t>(x)]=static_cast<double>(g()%8);
                        ranks[static_cast<std::size_t>(x)]=g()%5;
                    }
                    reference.rebuild();candidate.rebuild();
                }else if(op<55){
                    reference.update(v,fast);candidate.ensure(v);active.insert(v);
                }else if(op<90){
                    scores[i]+=static_cast<double>(g()%16);
                    reference.update(v,fast);candidate.increase(v);active.insert(v);
                }else{
                    scores[i]=static_cast<double>(g()%8);
                    reference.update(v,fast);candidate.update(v,fast);active.insert(v);
                }
                assert(reference.size()==active.size()&&candidate.size()==active.size());
            }
            while(!active.empty()){
                const int b=best();assert(reference.pop()==b);assert(candidate.pop()==b);active.erase(b);
            }
            assert(reference.empty()&&candidate.empty());
            for(int v:{-1,n+1}){
                bool rejected=false;try{candidate.ensure(v);}catch(const std::logic_error&){rejected=true;}assert(rejected);
                rejected=false;try{candidate.increase(v);}catch(const std::logic_error&){rejected=true;}assert(rejected);
            }
        }
    }
}
static void component_oracle(){
    using namespace satsolv::component_detail;
    std::mt19937 rng(0x434f4d50);Cache cache;std::uint64_t sat=0,unsat=0;
    for(int i=0;i<3000;++i){
        const int n=2+static_cast<int>(rng()%7);
        CNF cnf;
        for(int j=0,m=1+static_cast<int>(rng()%45);j<m;++j){
            std::vector<int> c;std::set<int> used;
            for(int k=0,w=1+static_cast<int>(rng()%3);k<w;++k){
                const int v=1+static_cast<int>(rng()%static_cast<unsigned>(n));
                if(used.insert(v).second)c.push_back((rng()&1U)?v:-v);
            }
            cnf.push_back(c);
        }
        bool expected=false;
        for(unsigned mask=0;mask<(1U<<n);++mask){
            bool all=true;
            for(const auto& c:cnf){bool ok=false;for(int l:c)ok|=(((mask>>(variable(l)-1))&1U)!=0)==(l>0);all&=ok;}
            if(all){expected=true;break;}
        }
        std::uint64_t work=0,hits=0;cache.clear();
        const auto r=cache.solve(cnf,work,hits);
        assert(r.truth==(expected?Truth::Sat:Truth::Unsat));
        if(expected){
            ++sat;for(const auto& c:cnf){bool ok=false;for(int l:c)ok|=std::find(r.model.begin(),r.model.end(),l)!=r.model.end();assert(ok);}
        }else{
            ++unsat;auto db=cnf;assert(!r.proof.empty()&&r.proof.back().empty());
            for(const auto& c:r.proof){assert(rup(db,c,n));db.push_back(c);}
            const int g=n+1;db=cnf;for(auto& c:db)c.push_back(g);
            for(auto c:r.proof){c.push_back(g);assert(rup(db,c,n+1));db.push_back(c);}
        }
        if(r.proof.size()<=128){
            std::reverse(cnf.begin(),cnf.end());for(auto& c:cnf)std::reverse(c.begin(),c.end());
            const auto reused=cache.solve(cnf,work,hits);assert(hits==1&&reused.truth==r.truth&&reused.model==r.model&&reused.proof==r.proof);
        }
        assert(work<=search_cap);
    }
    assert(sat&&unsat);
    auto groups=partition(8,{{1,-2},{3,4},{-4,5},{2,6}});
    assert(groups.size()==2);
    groups=partition(8,{{1,-2},{3,4},{-4,5},{2,6},{-1,5}});
    assert(groups.size()==1);
    std::uint64_t work=search_cap,hits=0;
    assert(cache.solve({{1,2}},work,hits).truth==Truth::Unknown&&work==search_cap);
    std::cout<<"PASS 3000 independent component truth/RUP/cache checks\n";
}
int main() {
    component_oracle();
    satsolv::SolverSearchTestAccess::component_integration();
    specialized_heap_invariants();
    {
        satsolv::AdaptiveSearch x;
        assert(!x.stable()&&!x.restart_due(63,100));
        for(int i=0;i<2048;++i)x.observe(3,10);
        assert(x.restart_due(1024,100)&&x.restarted()&&x.stable());
        assert(!x.restart_due(511,100)&&x.restart_due(512,100));
        for(int i=0;i<8192;++i)x.observe(3,10);
        assert(x.restarted()&&!x.stable());
        x={};for(int i=0;i<256;++i)x.observe(2,10);
        for(int i=0;i<32;++i)x.observe(32,10);
        assert(x.restart_due(64,100));
    }
    parity_invariants();
    satsolv::SolverSearchTestAccess::split_probe_invariants();
    satsolv::SolverSearchTestAccess::reach_minimize_invariants();
    // Independent RUP replay of the actual native output, without adding the
    // intermediate pre-minimized learned clause to the oracle database.
    const auto witness=satsolv::SolverSearchTestAccess::quotient_reach_witness();
    assert(rup({{-2,3},{-3,4},{1,2,4,5,6},{1,2,4,5,-6}},witness,12));
    satsolv::SolverSearchTestAccess::scores_and_tiers();
    satsolv::SolverSearchTestAccess::recent_use_and_locks();
    satsolv::SolverSearchTestAccess::targets_and_reason_budget();
    satsolv::SolverSearchTestAccess::delayed_activation();
    satsolv::SolverSearchTestAccess::deep_minimization();
    satsolv::SolverSearchTestAccess::root_probing();
    satsolv::SolverSearchTestAccess::literal_cache_invariants();
    satsolv::SolverSearchTestAccess::propagation_assignment_equivalence();
    satsolv::SolverSearchTestAccess::uip_cleanup_before_minimization();
    satsolv::SolverConfig config; config.rank_lbd = config.dynamic_lbd = true;
    bool rejected = false;
    try { satsolv::Solver solver(config); } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    config = {}; config.target_phases = true; config.target_window = 0; rejected = false;
    try { satsolv::Solver solver(config); } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    config = {}; config.rank_lbd = config.target_phases = config.reason_bump = config.recent_use = true;
    config.target_window = 1; config.reduce_interval = 1;
    satsolv::Solver reusable(config);
    const auto formula = satsolv::parse_dimacs_text("p cnf 4 4\n1 2 0\n-1 3 0\n-2 4 0\n-3 -4 0\n");
    const auto first = reusable.solve(formula);
    assert(first.result == satsolv::SolveResult::Sat);
    assert(reusable.solve(satsolv::parse_dimacs_text("p cnf 1 2\n1 0\n-1 0\n")).result == satsolv::SolveResult::Unsat);
    assert(reusable.solve(satsolv::parse_dimacs_text("p cnf 0 0\n")).result == satsolv::SolveResult::Sat);
    const auto second = reusable.solve(formula);
    assert(first.model == second.model && first.stats.conflicts == second.stats.conflicts);
    for (const auto& clause : formula.clauses) {
        bool satisfied = false;
        for (int lit : clause) if (second.model[static_cast<std::size_t>((lit < 0 ? -lit : lit) - 1)] == lit) satisfied = true;
        assert(satisfied);
    }
    std::cout << "PASS: birth/reason score conventions, fixed tiers, recent-use expiration, reason locks, target backtracking/reset, bounded bumps and epoch wrap\n";
}
