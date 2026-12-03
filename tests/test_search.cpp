#include "satsolv/solver.hpp"
#include "satsolv/parity.hpp"
#include <algorithm>
#include <bit>
#include <random>

#include <cassert>
#include <iostream>
#include <limits>

namespace satsolv {
struct SolverSearchTestAccess {
    static void learned_factor_proof(const std::filesystem::path& cnf,const std::filesystem::path& proof){
        SolverConfig config;config.fast_core=true;config.literal_cache=true;
        Solver solver(config);solver.reset(14);
        std::ofstream original(cnf);
        if(!original)throw std::runtime_error("cannot write factor proof fixture");
        original<<"p cnf 14 12\n";
        for(int i=3;i<=10;++i){
            const std::vector<int> row{1,2,i,11};
            for(int l:row)original<<l<<' ';
            original<<"0\n";
            solver.add_clause(row,false);
            solver.add_clause(row,true,4);
        }
        for(const auto& row:std::vector<std::vector<int>>{{13,14},{13,-14},{-13,14},{-13,-14}}){
            for(int l:row)original<<l<<' ';
            original<<"0\n";solver.add_clause(row,false);
        }
        original.close();if(original.fail())throw std::runtime_error("factor fixture write failed");
        solver.proof_.open(proof,std::ios::out|std::ios::trunc|std::ios::binary);
        if(!solver.proof_)throw std::runtime_error("cannot write factor proof");
        solver.proof_enabled_=true;
        assert(solver.factor_learned_database(100000)==-1);
        assert(solver.stats_.learned_factor_extensions==1&&solver.nvars_==15&&solver.stats_.learned_factor_removed==8);
        solver.compact_clause_arena();
        // The independent two-variable contradictory component makes this
        // final unit RUP; its propagated conflict then justifies the empty row.
        solver.log_clause({13});
        const int reason=solver.add_clause({13},true,1);
        assert(solver.enqueue(13,reason));
        assert(solver.propagate()>=0);
        solver.log_empty();solver.flush_proof();solver.proof_.close();
        if(solver.proof_.fail())throw std::runtime_error("factor proof write failed");
        solver.proof_enabled_=false;
        assert(std::filesystem::file_size(proof)==solver.stats_.proof_bytes);
    }
    static void learned_factor_invariants(){
        SolverConfig config;config.fast_core=true;config.literal_cache=true;
        config.target_phases=true;config.reason_bump=true;config.deep_minimize=true;config.reach_minimize=true;
        Solver solver(config);solver.reset(12);
        // All parents are original constraints in this private structural
        // fixture, also inserted as learned rows to exercise retirement.
        for(int i=3;i<=10;++i){
            const std::vector<int> row{1,2,i,11};
            solver.add_clause(row,false);solver.add_clause(row,true,4);
        }
        assert(solver.factor_learned_database(0)==-1&&solver.nvars_==12);
        assert(solver.factor_learned_database(100000)==-1);
        assert(solver.nvars_==13&&solver.stats_.learned_factor_extensions==1&&solver.stats_.learned_factor_removed==8);
        assert(solver.literal_values_.size()==26&&solver.reach_marks_.size()==26&&solver.deep_marks_.size()==14&&solver.target_phase_.size()==14);
        solver.compact_clause_arena();
        // Exercise extension-variable propagation and root reason retention.
        assert(solver.enqueue(-1,-1)&&solver.enqueue(-2,-1));
        assert(solver.propagate()==-1&&solver.value_lit(-13)==1);
        assert(solver.reasons_[13]>=0);
        solver.reset(3);assert(solver.nvars_==3&&solver.stats_.learned_factor_extensions==0);
    }
    static void coordinated_probe_invariants(){
        SolverConfig config;config.fast_core=true;config.literal_cache=true;
        Solver solver(config);solver.reset(5);
        for(const auto& c:std::vector<std::vector<int>>{{-1,2},{1,3},{-2,4},{-3,4},{4,5}})solver.add_clause(c,false);
        assert(solver.coordinated_probe_database(0)==-1&&solver.stats_.coordinated_probe_rounds==0);
        const auto result=solver.coordinated_probe_database(100000);
        assert(result==-1&&solver.value_lit(4)==1&&solver.decision_level()==0&&!solver.probing_);
        assert(solver.stats_.split_probe_work>0&&solver.stats_.coordinated_probe_work==solver.stats_.probe_work+solver.stats_.vivify_work);
        assert(solver.stats_.coordinated_probe_work<=100000&&solver.stats_.coordinated_probe_rounds==1);
        solver.reset(3);
        solver.add_clause({1},false);solver.add_clause({-1,2},false);solver.add_clause({-2,3},false);
        assert(solver.value_lit(3)<0);
        assert(solver.coordinated_probe_database(1)==-1&&solver.value_lit(3)==1);
        assert(solver.stats_.coordinated_probe_work<=1&&solver.decision_level()==0);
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
int main(int argc,char** argv) {
    if(argc==4&&std::string(argv[1])=="--factor-proof"){
        satsolv::SolverSearchTestAccess::learned_factor_proof(argv[2],argv[3]);
        return 0;
    }
    if(argc!=1)return 2;
    parity_invariants();
    satsolv::SolverSearchTestAccess::learned_factor_invariants();
    satsolv::SolverSearchTestAccess::coordinated_probe_invariants();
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
