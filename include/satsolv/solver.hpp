#pragma once

#include "satsolv/parser.hpp"
#include "satsolv/indexed_heap.hpp"
#include "satsolv/simplifier.hpp"
#include "satsolv/congruence.hpp"
#include "satsolv/strengthen.hpp"
#include "satsolv/adaptive_search.hpp"
#include "satsolv/reason_closure.hpp"

#include <chrono>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <optional>
#include <queue>
#include <string>
#include <vector>

namespace satsolv {

struct LocalWalkResult;

enum class SolveResult { Sat, Unsat, Unknown };
struct ProofBudgetExceeded {};
enum class ProfilePhase : std::size_t {
    Setup, Propagation, Analysis, Backtrack, Reduction, Compaction,
    Branch, Insert, Proof, Inprocessing, Heuristics, Other, Finalization, Preprocessing, LocalSearch, Allocation, Count
};
inline constexpr std::array<const char*, static_cast<std::size_t>(ProfilePhase::Count)> profile_names{
    "setup", "propagation", "analysis", "backtrack", "reduction", "compaction",
    "branch", "insert", "proof", "inprocessing", "heuristics", "other", "finalization", "preprocessing", "local_search", "allocation"
};

enum class ReductionSchedule : std::uint8_t { Fixed, Linear, Sqrt, Linear3000 };
struct SolverConfig {
    std::uint64_t seed = 1;
    double time_limit_seconds = 0.0;
    int restart_base = 100;
    int reduce_interval = 2000;
    ReductionSchedule modern_reduction=ReductionSchedule::Fixed;
    bool modern_pressure=false, chronological=false, trail_reuse=false, vmtf=false, rephase=false, locality=false;
    bool modern_preprocess=false, modern_inprocess=false;
    std::uint64_t preprocessing_workspace=256ULL*1024*1024;
    std::uint64_t inprocess_interval=20000,rephase_interval=10000;
    int chronological_gap=8;
    std::uint64_t pressure_threshold=512ULL*1024*1024;
    std::function<bool()> stop_requested;
    std::function<void(const std::vector<int>&)> learned_callback;
    double var_decay = 0.95;
    double clause_decay = 1.0;
    bool binary_minimize = false;
    bool simplify = false;
    bool telemetry = false;
    bool profile_core = false;
    bool omega_compact_watch_cache = false;
    bool omega_indexed_watches = false;
    bool omega_analysis = false, omega_reason_closure = false;
    bool omega_chrono_replay = false;
    bool congruence = true;
    bool watched_vivify = false;
    bool bounded_eliminate = false;
    bool dynamic_lbd = false;
    bool fixed_lbd_tier = false;
    bool rank_lbd = false;
    bool target_phases = false;
    bool reason_bump = false;
    bool recent_use = false;
    bool short_ssr = false;
    bool implication_strengthen = false;
    bool strengthen_keep_activity = false;
    bool root_probe = false;
    bool split_probe = false;
    std::uint64_t split_probe_budget = 2000000;
    std::uint64_t split_probe_start = 200000;
    bool experimental_bva = false;
    bool bva_multicenter = false;
    bool fast_core = false;
    bool fast_bcp = false;
    bool literal_cache = false;
    bool parity_refutation = false;
    bool parity_compact = false;
    bool parity_locality = false;
    bool parity_sliced = false;
    bool parity_lrat_output = false;
    bool parity_or_collapse = false;
    bool parity_cardinality = false;
    bool parity_sparse_hall = false;
    bool deep_minimize = false;
    bool reach_minimize = false;
    bool quotient_reach = false;
    std::uint64_t reach_minimize_start = 500000;
    std::uint64_t reach_minimize_budget = 96;
    bool local_walk = false;
    bool specialized_hotpath=false, walk_tick_trigger=false, walk_reduced=false;
    bool x_restarts=false, x_branch=false, x_cooperate=false, x_retention=false, x_inprocess=false;
    bool x_no_feedback=false; // causal ablation only; preserve walker work accounting
    std::uint64_t x_walk_decision_gap=0; // 0 preserves conflict-only cadence
    std::uint32_t compact_gc_clauses=8192;
    std::uint64_t x_proof_byte_cap=0; // opt-in, zero is unlimited
    std::uint64_t walk_start_ticks=200000000;
    std::uint64_t walk_budget = 250000000;
    std::uint64_t walk_start_conflicts = 1000000;
    std::uint64_t deep_minimize_budget = 2048;
    std::uint64_t parity_budget = 100000000;
    std::uint64_t bva_budget = 2000000;
    std::uint64_t bva_max_variables = 16;
    std::uint64_t probe_start = 1000000;
    std::uint64_t probe_budget = 1000000;
    std::uint64_t strengthen_budget = 8000000;
    std::uint64_t target_window = 10000;
    std::uint64_t reason_bump_budget = 128;
    std::uint64_t search_warmup = 0;
    double search_warmup_seconds = 0.0;
    std::uint64_t eliminate_budget = 8000000;
    std::uint64_t vivify_budget = 16000000;
    std::uint64_t congruence_budget = 4000000;
    std::uint64_t binary_minimize_budget = 128;
    std::uint64_t simplify_budget = 1000000;

};

struct SolverStats {
    double solve_seconds = 0.0;
    std::uint64_t omega_indexed_watches=0, omega_analysis=0, omega_reason_closure=0;
    std::uint64_t omega_chrono_replay=0, omega_replay_skipped=0, omega_replay_uses=0,
        omega_replay_fallbacks=0, omega_replay_invalidations=0, omega_replay_checkpoints=0, omega_replay_workspace_bytes=0;
    std::uint64_t omega_reason_work=0, omega_reason_attempts=0, omega_reason_removed=0,
        omega_reason_hits=0, omega_reason_budget_stops=0, omega_reason_workspace_bytes=0;
    std::uint64_t compact_watch_cache=0, compact_cache_bytes=0, compact_cached_hits=0, compact_cached_binary=0;
    std::uint64_t compact_path=0, compact_input_clauses=0, compact_input_literals=0, compact_storage_bytes=0, compact_lucky_attempts=0, compact_lucky_success=0;
    std::uint64_t compact_gc_cycles=0, compact_gc_literals=0, compact_minimized_literals=0, compact_storage_stop=0, proof_budget_stop=0;
    std::uint64_t hybrid_route=0, hybrid_estimated_bytes=0, compact_parse_ns=0, compact_probe_ns=0;
    std::array<std::uint64_t, static_cast<std::size_t>(ProfilePhase::Count)> profile_ns{};
    std::uint64_t profile_clock_switches = 0;
    std::uint64_t conflicts = 0;
    std::uint64_t decisions = 0;
    std::uint64_t propagations = 0;
    std::uint64_t restarts = 0;
    std::uint64_t learnt_clauses = 0;
    std::uint64_t deleted_learnt_clauses = 0;
    std::size_t max_trail = 0;
    std::uint64_t proof_bytes = 0;
    std::uint64_t congruence_equivalences = 0;
    std::uint64_t congruence_and_gates = 0;
    std::uint64_t congruence_work = 0;
    std::uint64_t congruence_rounds = 0;
    std::uint64_t watch_visits = 0;
    std::uint64_t blocker_hits = 0;
    std::uint64_t descriptor_scans = 0;
    std::uint64_t descriptor_compactions = 0;
    std::uint64_t heap_updates = 0;
    std::uint64_t peak_heap_entries = 0;
    std::uint64_t binary_edges_scanned = 0;
    std::uint64_t binary_literals_removed = 0;
    std::uint64_t simplified_literals = 0;
    std::uint64_t eliminated_variables = 0;
    std::uint64_t elimination_work = 0;
    std::uint64_t elimination_attempts = 0;
    std::uint64_t tautological_resolvents = 0;
    std::uint64_t lbd_improvements = 0;
    std::uint64_t lbd_tier_crossings = 0;
    std::uint64_t reductions = 0;
    std::uint64_t peak_protected_clauses = 0;
    std::uint64_t peak_protected_literals = 0;
    std::uint64_t peak_birth_protected_clauses = 0;
    std::uint64_t recent_use_kept = 0;
    std::uint64_t tier_promotions=0,tier_demotions=0,pressure_reductions=0,next_reduction=0;
    std::uint64_t chrono_backtracks=0,chrono_retained=0,trail_reused_restarts=0,trail_reused_levels=0;
    std::uint64_t vmtf_decisions=0,rephases=0,locality_repacks=0,locality_literals=0;
    std::uint64_t inprocess_rounds=0,inprocess_eliminated=0,inprocess_subsumed=0;
    std::uint64_t preprocess_workspace=0,preprocess_ssr=0,portfolio_threads=0,portfolio_worker_errors=0;
    std::uint64_t x_mode_switches=0, x_stable_conflicts=0, x_feedback=0, x_feedback_variables=0, x_probe_backoffs=0, x_utility_reductions=0;
    std::uint64_t x_decision_triggers=0;
    std::uint64_t walk_search_ticks=0, walk_trigger_conflicts=0, walk_trigger_kind=0;
    std::uint64_t walk_reduced_rounds=0, walk_snapshot_work=0, walk_original_checks=0, walk_rejected_models=0;
    std::uint64_t walk_attempts=0, walk_work=0, walk_flips=0, walk_initial_unsat=0, walk_best_unsat=0, walk_fixed=0, walk_found=0;
    std::uint64_t target_captures = 0;
    std::uint64_t target_phase_writes = 0;
    std::uint64_t target_decisions = 0;
    std::uint64_t target_resets = 0;
    std::uint64_t reason_bump_scans = 0;
    std::uint64_t reason_bumps = 0;
    std::uint64_t search_activations = 0;
    std::uint64_t strengthen_work = 0;
    std::uint64_t ssr_removed = 0;
    std::uint64_t implication_removed = 0;
    std::uint64_t binary_failed_units = 0;
    std::uint64_t probe_work = 0;
    std::uint64_t probe_attempts = 0;
    std::uint64_t probe_rounds = 0;
    std::uint64_t bva_work = 0;
    std::uint64_t bva_variables_added = 0;
    std::uint64_t bva_clauses_removed = 0;
    std::uint64_t bva_literals_saved = 0;
    std::uint64_t parity_work=0, parity_equations=0, parity_dependency_rows=0, parity_extensions=0, parity_refuted=0, parity_proof_clauses=0;
    std::uint64_t quotient_reach_removed_variables=0, quotient_reach_enabled=0;
    std::uint64_t reach_minimize_attempts=0, reach_minimize_work=0, reach_minimize_removed=0;
    std::uint64_t deep_minimize_work=0, deep_minimize_attempts=0, deep_minimize_removed=0;
    bool proof_is_lrat=false;
    std::uint64_t parity_collapsed_pairs=0, parity_collapsed_clauses=0;
    std::uint64_t cardinality_rows=0, cardinality_columns=0, cardinality_kind=0;
    std::uint64_t parity_attempted_records=0, parity_attempted_literals=0, parity_abort_reason=0, parity_deletions=0, parity_pruned_records=0;
    std::uint64_t split_probe_rounds=0, split_probe_work=0, split_probe_pairs=0, split_probe_units=0, split_probe_binaries=0;
    std::uint64_t probe_units = 0;
    std::uint64_t probe_binaries = 0;
    std::array<std::uint64_t, 16> birth_lbd_histogram{};
    std::array<std::uint64_t, 16> reuse_score_histogram{};
    std::uint64_t subsumed_clauses = 0;
    std::uint64_t probed_units = 0;
    std::uint64_t vivified_clauses = 0;
    std::uint64_t vivify_attempts = 0;
    std::uint64_t vivify_work = 0;
    std::uint64_t vivify_removed = 0;
    std::uint64_t live_clauses = 0;
    std::uint64_t clause_descriptors = 0;

};

struct SolveOutput {
    SolveResult result = SolveResult::Unknown;
    std::vector<int> model;
    SolverStats stats;
};

class Solver {
public:
    explicit Solver(SolverConfig config = {});
    SolveOutput solve(const Formula& formula, const std::optional<std::filesystem::path>& proof_path = std::nullopt);

private:
    friend struct SolverSearchTestAccess;
    struct Clause {
        std::size_t offset = 0;
        double activity = 0.0;
        std::uint32_t size = 0;
        std::uint32_t scan_cursor = 2;
        std::uint32_t reason_refs = 0;
        int lbd = 0;
        int birth_lbd = 0;
        bool learnt = false;
        bool deleted = false;
        bool used = false;
        std::uint8_t tier=2; // local=2, middle=1, core=0
    };

    struct Watcher {
        int clause = -1;
        int blocker = 0;
    };

    struct BinaryWatcher {
        int clause = -1;
        int implied = 0;
    };

    SolverConfig config_;
    AdaptiveSearch x_search_;
    SolverStats stats_{};
    int nvars_ = 0;
    std::vector<Clause> clauses_;
    std::vector<int> learnt_ids_;
    std::size_t dead_descriptors_ = 0;
    std::vector<int> literal_arena_;
    std::size_t dead_literals_ = 0;
    std::vector<std::vector<Watcher>> watches_;
    std::vector<std::vector<BinaryWatcher>> binary_watches_;
    std::vector<std::int8_t> assigns_;
    std::vector<std::int8_t> literal_values_;
    std::vector<int> levels_;
    std::vector<int> reasons_;
    std::vector<int> trail_;
    std::vector<std::size_t> trail_lim_;
    std::size_t qhead_ = 0;
    struct ReplayCheckpoint { std::uint64_t epoch=0; std::size_t prefix=0; };
    static constexpr std::size_t omega_replay_depth_limit_=65536;
    std::uint64_t omega_replay_epoch_=1;
    std::vector<ReplayCheckpoint> omega_replay_checkpoints_;
    void omega_replay_barrier(bool preserve_queue=false) noexcept;
    void omega_record_fixed_point();
    std::size_t omega_replay_prefix(int level,std::size_t boundary);
    std::vector<double> activity_;
    std::vector<std::uint64_t> heap_rank_;
    std::vector<std::uint8_t> decision_enabled_;
    std::vector<std::int8_t> saved_phase_;
    std::vector<std::int8_t> target_phase_;
    std::size_t target_depth_ = 0;
    std::size_t target_shared_prefix_ = 0;
    std::uint64_t next_target_reset_ = 0;
    std::uint64_t target_window_ = 0;
    std::vector<std::uint64_t> reason_bump_marks_;
    std::uint64_t reason_bump_epoch_ = 0;
    bool search_active_ = true;
    IndexedHeap order_heap_;
    double var_inc_ = 1.0;
    double clause_inc_ = 1.0;

    std::vector<std::uint8_t> analyze_seen_;
    ReasonClosure omega_closure_;
    void omega_minimize_clause(std::vector<int>& clause);
    std::vector<std::uint64_t> level_marks_;
    std::uint64_t level_epoch_ = 0;
    std::vector<std::uint64_t> literal_marks_;
    std::uint64_t literal_epoch_ = 0;
    std::vector<int> reach_queue_;
    std::vector<std::uint64_t> reach_marks_;
    std::uint64_t reach_epoch_=0;
    bool reach_redundant(int lit,std::uint64_t& budget);
    bool reach_policy_enabled() const noexcept;
    void configure_quotient_reach();
    std::vector<int> deep_stack_;
    std::vector<std::uint64_t> deep_marks_;
    std::uint64_t deep_epoch_=0;
    bool deep_redundant(int lit,std::uint64_t& budget);

    std::ofstream proof_;
    std::vector<char> proof_buffer_;
    bool proof_enabled_ = false;
    bool root_unsat_ = false;
    std::chrono::steady_clock::time_point start_time_{};
    std::chrono::steady_clock::time_point profile_last_{};
    ProfilePhase profile_phase_ = ProfilePhase::Setup;
    void profile_switch(ProfilePhase phase) noexcept;
    class ProfileScope {
        Solver* owner_;
        ProfilePhase previous_;
    public:
        ProfileScope(Solver& owner, ProfilePhase phase) noexcept
            : owner_(owner.config_.profile_core ? &owner : nullptr),
              previous_(owner.profile_phase_) {
            if (owner_) owner_->profile_switch(phase);
        }
        ~ProfileScope() { if (owner_) owner_->profile_switch(previous_); }
        ProfileScope(const ProfileScope&) = delete;
        ProfileScope& operator=(const ProfileScope&) = delete;
    };
    std::uint64_t restart_index_ = 1;
    std::uint64_t conflicts_since_restart_ = 0;
    std::uint64_t next_restart_ = 100;
    std::uint64_t next_reduce_=2000,next_rephase_=10000,next_inprocess_=20000,vmtf_clock_=0;
    int vmtf_head_=0,vmtf_cursor_=0;
    std::vector<int> vmtf_prev_,vmtf_next_;
    std::vector<std::uint64_t> vmtf_stamp_;
    std::vector<std::int8_t> original_phase_,best_phase_,walker_phase_;
    std::size_t best_phase_depth_=0;
    void vmtf_touch(int v);
    bool focused_vmtf() const noexcept;
    int restart_level() const;
    void remember_phase();
    void apply_rephase();
    void repack_literals();
    static std::uint64_t reduction_gap(ReductionSchedule,std::uint64_t) noexcept;
    void advance_reduction();
    int conflict_level(int cid) const;
    int root_inprocess(std::vector<Elimination>& extension);
    int vivify_ignored_ = -1;
    std::uint64_t vivify_left_ = 0;
    std::uint64_t next_vivify_ = 2000;
    bool probing_ = false;
    std::uint64_t probe_left_ = 0;
    std::uint64_t next_probe_ = 1000000;

    static int var(int lit) noexcept { return lit < 0 ? -lit : lit; }
    int lit_index(int lit) const noexcept;
    int encode_watch_literal(int lit) const noexcept;
    int decode_watch_literal(int stored) const noexcept;
    static int decode_indexed_literal(int index) noexcept {
        const int v=index/2+1;
        return (index&1)?-v:v;
    }
    int value_lit(int lit) const noexcept;
    int decision_level() const noexcept { return static_cast<int>(trail_lim_.size()); }
    bool timed_out() const;
    int clause_lit(const Clause& clause, std::size_t index) const noexcept;
    int& clause_lit(Clause& clause, std::size_t index) noexcept;

    void reset(int variables);
    int add_clause(const std::vector<int>& lits, bool learnt, int lbd = 0, bool asserting=false);
    bool enqueue(int lit, int reason);
    void enqueue_unassigned(int lit, int reason);
    template<bool Cached> void enqueue_unassigned_impl(int lit, int reason);
    LocalWalkResult reduced_walk(const Formula&,const SimplifyResult&,const SimplifyResult&,const CongruenceResult&,
                                 const std::function<bool()>&,const std::function<bool()>&);
    int propagate();
    int propagate_dispatch();
    int propagate_budgeted();
    template<bool Vivifying, bool Fast = false, bool Cached = false, bool CountTicks = false, bool NoTelemetry = false, bool Indexed = false> int propagate_impl();
    int vivify_database(std::uint64_t budget);
    int probe_database(std::uint64_t budget);
    int split_probe_database(std::uint64_t budget);
    void cancel_until(int level);
    int pick_branch_lit();
    void bump_variable(int variable);
    void decay_activities();
    void rescale_activities();
    void analyze(int conflict_clause, std::vector<int>& learnt, int& backtrack);
    template<bool Extras,bool Omega=false> void analyze_impl(int conflict_clause, std::vector<int>& learnt, int& backtrack);
    int compute_lbd(const std::vector<int>& clause);
    int compute_antecedent_lbd(const Clause& clause, int implied_variable);
    bool protected_clause(const Clause& clause) const noexcept;
    void capture_target();
    void bump_reason_variables(const std::vector<int>& learnt);
    void activate_search();
    void maybe_activate_search();
    void minimize_clause(std::vector<int>& clause);
    void reduce_database();
    bool clause_locked(int cid) const noexcept;
    void compact_clause_arena();
    void log_clause(const std::vector<int>& clause);
    void log_empty();
    void log_record(const std::vector<int>& clause, bool deletion);
    void flush_proof();
    void append_proof_byte(char byte);
    void write_binary_literal(int lit);
    static std::uint64_t luby(std::uint64_t index);
};

std::string result_name(SolveResult result);
void apply_qualified_profile(SolverConfig&);
void apply_modern_profile(SolverConfig&);
void set_modern_feature(SolverConfig&,const std::string&,bool);
SolveOutput solve_portfolio(const Formula&,const SolverConfig&,unsigned,
    const std::optional<std::filesystem::path>& proof_path=std::nullopt);

} // namespace satsolv

