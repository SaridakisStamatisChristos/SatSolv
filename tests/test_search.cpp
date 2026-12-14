#include "satsolv/solver.hpp"
#include "satsolv/parity.hpp"
#include "satsolv/residual_separator.hpp"
#include <algorithm>
#include <bit>
#include <random>
#include <set>

#include <cassert>
#include <iostream>
#include <limits>

namespace satsolv {
struct SolverSearchTestAccess {
    static void separator_invariants(){
        SolverConfig config;config.congruence=false;config.residual_separator_branch=true;
        Solver solver(config);solver.reset(80);
        for(int v=1;v<80;++v)solver.add_clause({v,v+1},false);
        assert(solver.propagate()==-1);
        assert(solver.pick_residual_separator()==40);
        solver.trail_lim_.push_back(0);assert(solver.enqueue(40,-1));
        assert(solver.propagate()==-1);
        const int child=solver.pick_residual_separator();
        assert(child>0&&child!=40);
        solver.cancel_until(0);
        assert(solver.pick_residual_separator()==40);
        // A live bridge must prevent a false separation. This deliberately
        // tests the graph builder on a synthetic database, not a proof.
        solver.add_clause({1,80},true);
        assert(solver.pick_residual_separator()==0);
        assert(solver.stats_.separator_choices==3);
        for(int i=0;i<8;++i)assert(solver.pick_residual_separator()==0);
        assert(solver.stats_.separator_attempts==8);
        solver.reset(32768);
        std::vector<int> wide(32768);
        for(int i=0;i<32768;++i)wide[static_cast<std::size_t>(i)]=i+1;
        for(int i=0;i<9;++i)solver.add_clause(wide,false);
        assert(solver.pick_residual_separator()==0);
        assert(solver.stats_.separator_scan_work==262144&&solver.stats_.separator_choices==0);
        solver.reset(80);assert(solver.stats_.separator_attempts==0);
        Formula f;f.variables=80;
        for(int v=1;v<80;++v)f.clauses.push_back({v,v+1});
        auto out=solver.solve(f);
        assert(out.result==SolveResult::Sat&&out.stats.separator_choices>0);
        for(const auto& c:f.clauses)assert(out.model[static_cast<std::size_t>(c[0]-1)]==c[0]||
                                          out.model[static_cast<std::size_t>(c[1]-1)]==c[1]);
        auto again=solver.solve(f);
        assert(out.model==again.model&&out.stats.separator_choices==again.stats.separator_choices);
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
// Independent connectivity oracle: remove each variable and count remaining
// components by explicit graph traversals rather than DFS low-link values.
static void separator_graph_oracle(){
    using G=std::vector<std::vector<int>>;
    const auto edge=[](G& g,int a,int b){g[a].push_back(b);g[b].push_back(a);};
    const auto mass=[](const G& g,int vars,int start,int banned,std::vector<int>& seen){
        std::vector<int> q{start};seen[start]=1;int count=0;
        for(std::size_t i=0;i<q.size();++i){
            const int v=q[i];count+=v<vars;
            for(int w:g[v])if(w!=banned&&!seen[w]){seen[w]=1;q.push_back(w);}
        }
        return count;
    };
    std::mt19937 rng(91452);int active=0;
    for(int i=0;i<5000;++i){
        const int n=2+static_cast<int>(rng()%36),m=1+static_cast<int>(rng()%65);
        G g(static_cast<std::size_t>(n+m));
        for(int c=n;c<n+m;++c){
            const int width=1+static_cast<int>(rng()%5);std::vector<int> used(static_cast<std::size_t>(n));
            for(int k=0;k<width;++k){const int v=static_cast<int>(rng()%static_cast<unsigned>(n));
                if(!used[v]){edge(g,v,c);used[v]=1;}}
        }
        int best=-1,bgain=0;
        for(int v=0;v<n;++v){
            if(g[v].empty())continue;
            std::vector<int> seen(g.size());const int total=mass(g,n,v,-1,seen);
            if(total<2)continue;
            std::vector<int> done(g.size());int largest=0;
            for(int w:g[v])if(!done[w])largest=std::max(largest,mass(g,n,w,v,done));
            const int gain=total-1-largest;
            if(gain>=(total+3)/4&&gain>bgain){best=v;bgain=gain;}
        }
        const int actual=satsolv::residual_separator(g,n,2);
        assert(actual==best);active+=actual>=0;
    }
    assert(active>0);
}
int main() {
    separator_graph_oracle();
    satsolv::SolverSearchTestAccess::separator_invariants();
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
