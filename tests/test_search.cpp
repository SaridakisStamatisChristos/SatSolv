#include "satsolv/solver.hpp"
#include "satsolv/symmetry.hpp"
#include <algorithm>
#include <random>

#include <cassert>
#include <iostream>
#include <limits>

namespace satsolv {
struct SolverSearchTestAccess {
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
bool sat_model(const F& f,const C& m){
    for(const auto& c:f.clauses){bool ok=false;
        for(int l:c)if(m[static_cast<std::size_t>(sv(l)-1)]==l)ok=true;
        if(!ok)return false;}
    return true;
}
bool exhaustive(const F& f,const F* original=nullptr,const C* mapping=nullptr){
    C vars;
    for(const auto& c:f.clauses)for(int l:c)vars.push_back(sv(l));
    std::sort(vars.begin(),vars.end());vars.erase(std::unique(vars.begin(),vars.end()),vars.end());
    assert(vars.size()<=12);
    bool found=false;
    for(unsigned mask=0;mask<(1U<<vars.size());++mask){
        C m;for(int v=1;v<=f.variables;++v)m.push_back(-v);
        for(std::size_t i=0;i<vars.size();++i)if(mask&(1U<<i))m[static_cast<std::size_t>(vars[i]-1)]=vars[i];
        if(!sat_model(f,m))continue;
        found=true;
        if(original){satsolv::restore_symmetry_model(m,*mapping);assert(sat_model(*original,m));}
    }
    return found;
}
void check_transform(const F& f,std::uint64_t budget,std::uint64_t rounds,bool expect){
    std::vector<C> proof;
    const auto r=satsolv::break_symmetries(f,budget,rounds,[&](const auto& c){proof.push_back(c);},[]{return false;});
    assert(r.work<=budget);
    if(expect)assert(r.symmetries>0&&r.moved_variables>=4);
    if(!r.symmetries){assert(proof.empty());return;}
    assert(r.proof_clauses==proof.size());
    auto db=f.clauses;
    for(auto c:proof){assert(rat(db,c,r.formula.variables));db.push_back(std::move(c));}
    assert(exhaustive(f)==exhaustive(r.formula,&f,&r.representatives));
}
void symmetry_invariants(){
    // Two copies of a rigid signed path. Pinning the first variable forces
    // a simultaneous swap of all four pairs, not independent twins.
    const F f{8,{{1},{-1,2},{-2,3},{-3,4},{-4,2},{5},{-5,6},{-6,7},{-7,8},{-8,6}}};
    check_transform(f,4000000,1,true);
    check_transform(f,4000000,2,true);
    for(std::uint64_t b:{0ULL,1ULL,100ULL,1000ULL,10000ULL,100000ULL})check_transform(f,b,2,false);
    std::mt19937 rng(24910);
    for(int i=0;i<40;++i){
        F x{8,{}};
        for(int j=0;j<10;++j){
            C c;for(int v=1;v<=4;++v)if(rng()%2)c.push_back(rng()%2?v:-v);
            if(c.empty())c.push_back(1);
            x.clauses.push_back(c);
            for(int& l:c)l=l>0?l+4:l-4;
            x.clauses.push_back(c);
        }
        check_transform(x,4000000,2,false);
    }
    // A nontrivial unsatisfiable, non-unit symmetric formula. The
    // original four XOR-blocking clauses have no root contradiction.
    const F u{4,{{1,2},{1,-2},{-1,2},{-1,-2},{3,4},{3,-4},{-3,4},{-3,-4}}};
    check_transform(u,4000000,2,false);
    for(int stop=1;stop<200;++stop){
        int calls=0;std::vector<C> proof;
        const auto r=satsolv::break_symmetries(f,4000000,2,[&](const auto& c){proof.push_back(c);},[&]{return ++calls>=stop;});
        if(!r.symmetries)assert(proof.empty());
        else {auto db=f.clauses;for(const auto& c:proof){assert(rat(db,c,r.formula.variables));db.push_back(c);}
            assert(exhaustive(r.formula,&f,&r.representatives));}
    }
    satsolv::SolverConfig config;config.symmetry=true;config.symmetry_rounds=2;config.literal_cache=true;config.fast_core=true;
    satsolv::Solver solver(config);
    const auto a=solver.solve(f);assert(a.result==satsolv::SolveResult::Sat&&sat_model(f,a.model));
    assert(a.stats.symmetry_breaks>0);
    const auto b=solver.solve(u);assert(b.result==satsolv::SolveResult::Unsat);
    const auto c=solver.solve(f);assert(c.model==a.model&&c.stats.symmetry_work==a.stats.symmetry_work);
}
}
int main() {
    symmetry_invariants();
    satsolv::SolverSearchTestAccess::scores_and_tiers();
    satsolv::SolverSearchTestAccess::recent_use_and_locks();
    satsolv::SolverSearchTestAccess::targets_and_reason_budget();
    satsolv::SolverSearchTestAccess::delayed_activation();
    satsolv::SolverSearchTestAccess::root_probing();
    satsolv::SolverSearchTestAccess::literal_cache_invariants();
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
