#include "satsolv/solver.hpp"
#include "satsolv/bva.hpp"
#include "satsolv/parity.hpp"
#include "satsolv/local_walk.hpp"
#include "satsolv/persistent_walk.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace satsolv {
namespace {
std::uint64_t seed_hash(std::uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31U);
}
}


Solver::Solver(SolverConfig config) : config_(config) {
    if(config_.omega_chrono_replay&&!config_.chronological)throw std::invalid_argument("incremental replay requires chronological backtracking");
    if(config_.omega_indexed_watches&&!config_.literal_cache)throw std::invalid_argument("indexed watches require literal cache");
    if(config_.modern_reduction!=ReductionSchedule::Fixed){
        if(config_.rank_lbd||config_.fixed_lbd_tier||config_.x_retention||config_.recent_use)
            throw std::invalid_argument("conflicting retention policies");
        config_.dynamic_lbd=true;
        if(!config_.pressure_threshold)throw std::invalid_argument("invalid pressure threshold");
    }
    if(config_.modern_pressure&&config_.modern_reduction==ReductionSchedule::Fixed)
        throw std::invalid_argument("modern pressure requires growing reductions");
    if(config_.vmtf){config_.x_branch=true;config_.x_restarts=true;}
    if(config_.modern_preprocess)config_.bounded_eliminate=true;
    if(config_.modern_inprocess)config_.root_probe=true;
    if(!config_.inprocess_interval||!config_.rephase_interval||config_.chronological_gap<1)throw std::invalid_argument("invalid modern search interval");

    if (!std::isfinite(config_.search_warmup_seconds) || config_.search_warmup_seconds < 0.0)
        throw std::invalid_argument("invalid search warmup time");
    if (config_.rank_lbd && config_.dynamic_lbd)
        throw std::invalid_argument("rank LBD and legacy dynamic LBD are mutually exclusive");
    if (config_.target_phases && config_.target_window == 0)
        throw std::invalid_argument("target phase window must be positive");
    if (!(config_.var_decay > 0.0 && config_.var_decay < 1.0)) {
        throw std::invalid_argument("var_decay must be in (0,1)");
    }
    if (!(config_.clause_decay > 0.0 && config_.clause_decay <= 1.0)) throw std::invalid_argument("clause_decay must be in (0,1]");
    if (config_.restart_base <= 0 || config_.reduce_interval <= 0 || !std::isfinite(config_.time_limit_seconds) || config_.time_limit_seconds < 0.0) {
        throw std::invalid_argument("invalid solver configuration");
    }
}

std::string result_name(SolveResult result) {
    switch (result) {
        case SolveResult::Sat: return "SAT";
        case SolveResult::Unsat: return "UNSAT";
        case SolveResult::Unknown: return "UNKNOWN";
    }
    return "UNKNOWN";
}

int Solver::lit_index(int lit) const noexcept {
    const int v = var(lit) - 1;
    return 2 * v + (lit < 0 ? 1 : 0);
}

int Solver::encode_watch_literal(int lit) const noexcept {
    return config_.omega_indexed_watches?lit_index(lit):lit;
}
int Solver::decode_watch_literal(int stored) const noexcept {
    return config_.omega_indexed_watches?decode_indexed_literal(stored):stored;
}

int Solver::value_lit(int lit) const noexcept {
    const int v = var(lit);
    const std::int8_t a = assigns_[static_cast<std::size_t>(v)];
    if (a < 0) return -1;
    const bool truth = (a == 1);
    const bool lit_truth = lit > 0 ? truth : !truth;
    return lit_truth ? 1 : 0;
}

int Solver::clause_lit(const Clause& clause, std::size_t index) const noexcept {
    return literal_arena_[clause.offset + index];
}

int& Solver::clause_lit(Clause& clause, std::size_t index) noexcept {
    return literal_arena_[clause.offset + index];
}

bool Solver::timed_out() const {
    if(config_.stop_requested&&config_.stop_requested())return true;
    if (config_.time_limit_seconds <= 0.0) return false;
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time_).count();
    return elapsed >= config_.time_limit_seconds;
}

void Solver::profile_switch(ProfilePhase phase) noexcept {
    if (!config_.profile_core || phase == profile_phase_) return;
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - profile_last_).count();
    stats_.profile_ns[static_cast<std::size_t>(profile_phase_)] +=
        static_cast<std::uint64_t>(std::max<std::int64_t>(0, elapsed));
    profile_phase_ = phase;
    profile_last_ = now;
    ++stats_.profile_clock_switches;
}

void Solver::reset(int variables) {
    nvars_ = variables;
    stats_ = {};
    stats_.omega_indexed_watches=config_.omega_indexed_watches?1U:0U;
    stats_.omega_analysis=config_.omega_analysis?1U:0U;
    stats_.omega_reason_closure=config_.omega_reason_closure?1U:0U;
    stats_.omega_chrono_replay=config_.omega_chrono_replay?1U:0U;
    omega_replay_epoch_=1;omega_replay_checkpoints_.clear();
    x_search_ = {};
    next_reduce_=config_.modern_reduction==ReductionSchedule::Fixed?static_cast<std::uint64_t>(config_.reduce_interval):reduction_gap(config_.modern_reduction,0);
    if(config_.modern_reduction!=ReductionSchedule::Fixed)stats_.next_reduction=next_reduce_;
    next_rephase_=config_.rephase_interval;next_inprocess_=config_.inprocess_interval;best_phase_depth_=0;
    original_phase_.clear();best_phase_.clear();walker_phase_.clear();
    vmtf_prev_.clear();vmtf_next_.clear();vmtf_stamp_.clear();
    vmtf_head_=vmtf_cursor_=0;vmtf_clock_=0;
    if(config_.vmtf){
        const auto n=static_cast<std::size_t>(variables)+1;
        vmtf_prev_.resize(n);vmtf_next_.resize(n);vmtf_stamp_.resize(n);
        for(int v=1;v<=variables;++v){
            const auto i=static_cast<std::size_t>(v);
            vmtf_prev_[i]=v-1;vmtf_next_[i]=v<variables?v+1:0;
            vmtf_stamp_[i]=static_cast<std::uint64_t>(variables-v+1);
        }
        vmtf_clock_=static_cast<std::uint64_t>(variables);
        vmtf_head_=vmtf_cursor_=variables?1:0;
    }
    profile_phase_ = ProfilePhase::Setup;
    if (config_.profile_core) profile_last_ = std::chrono::steady_clock::now();
    clauses_.clear();
    learnt_ids_.clear();
    dead_descriptors_ = 0;
    proof_buffer_.clear();
    proof_buffer_.reserve(65536);
    literal_arena_.clear();
    dead_literals_ = 0;
    watches_.assign(static_cast<std::size_t>(2 * variables), {});
    binary_watches_.assign(static_cast<std::size_t>(2 * variables), {});
    assigns_.assign(static_cast<std::size_t>(variables + 1), static_cast<std::int8_t>(-1));
    literal_values_.clear();
    if (config_.literal_cache) literal_values_.assign(static_cast<std::size_t>(2 * variables), -1);
    levels_.assign(static_cast<std::size_t>(variables + 1), 0);
    reasons_.assign(static_cast<std::size_t>(variables + 1), -1);
    trail_.clear();
    trail_lim_.clear();
    qhead_ = 0;
    activity_.assign(static_cast<std::size_t>(variables + 1), 0.0);
    heap_rank_.resize(static_cast<std::size_t>(variables + 1));
    decision_enabled_.assign(static_cast<std::size_t>(variables + 1), 1);
    for (int v = 1; v <= variables; ++v)
        heap_rank_[static_cast<std::size_t>(v)] = config_.seed == 1 ? static_cast<std::uint64_t>(v) : seed_hash(config_.seed ^ static_cast<std::uint64_t>(v));
    saved_phase_.assign(static_cast<std::size_t>(variables + 1), static_cast<std::int8_t>(1));
    target_phase_.clear(); reason_bump_marks_.clear();
    if (config_.target_phases) target_phase_.assign(static_cast<std::size_t>(variables + 1), static_cast<std::int8_t>(-1));
    if (config_.reason_bump) reason_bump_marks_.assign(static_cast<std::size_t>(variables + 1), 0);
    target_depth_ = 0; target_shared_prefix_ = 0;
    next_target_reset_ = target_window_ = config_.target_window;
    reason_bump_epoch_ = 0;
    search_active_ = config_.search_warmup == 0 && config_.search_warmup_seconds == 0.0;
    order_heap_.reset(activity_, heap_rank_);
    var_inc_ = 1.0;
    clause_inc_ = 1.0;

    analyze_seen_.assign(static_cast<std::size_t>(variables + 1), 0);
    if(config_.omega_reason_closure){
        omega_closure_.reset(static_cast<std::size_t>(variables));
        stats_.omega_reason_workspace_bytes=omega_closure_.bytes();
    }
    level_marks_.assign(static_cast<std::size_t>(variables + 1), 0);
    level_epoch_ = 0;
    literal_marks_.assign(static_cast<std::size_t>(2 * variables), 0);
    literal_epoch_ = 0;
    reach_queue_.clear();reach_marks_.clear();reach_epoch_=0;
    if(config_.reach_minimize&&config_.reach_minimize_budget&&!config_.quotient_reach){
        reach_marks_.assign(static_cast<std::size_t>(2*variables),0);
        reach_queue_.reserve(97);
    }
    deep_stack_.clear();deep_marks_.clear();deep_epoch_=0;
    if(config_.deep_minimize&&config_.deep_minimize_budget){
        deep_marks_.assign(static_cast<std::size_t>(variables)+1,0);deep_stack_.reserve(64);
    }

    root_unsat_ = false;
    restart_index_ = 1;
    conflicts_since_restart_ = 0;
    next_restart_ = static_cast<std::uint64_t>(config_.restart_base) * luby(restart_index_);
    vivify_ignored_ = -1;
    vivify_left_ = 0;
    next_vivify_ = 2000;
    probing_ = false; probe_left_ = 0; next_probe_ = config_.probe_start;
    for (int v = 1; v <= variables; ++v) {
        if (config_.seed != 1) saved_phase_[static_cast<std::size_t>(v)] = static_cast<std::int8_t>(seed_hash(heap_rank_[static_cast<std::size_t>(v)]) & 1ULL);
        order_heap_.ensure(v);
    }
    if(config_.rephase)original_phase_=best_phase_=saved_phase_;
}

int Solver::add_clause(const std::vector<int>& input, bool learnt, int lbd, bool asserting) {
    ProfileScope profile(*this, ProfilePhase::Insert);
    std::vector<int> normalized;
    const std::vector<int>* source = &input;

    if (!learnt) {
        normalized = input;
        std::sort(normalized.begin(), normalized.end(), [](int a, int b) {
            const int va = a < 0 ? -a : a;
            const int vb = b < 0 ? -b : b;
            if (va != vb) return va < vb;
            return a < b;
        });

        std::size_t out = 0;
        for (int lit : normalized) {
            if (out > 0 && normalized[out - 1] == lit) continue;
            if (out > 0 && var(normalized[out - 1]) == var(lit) && normalized[out - 1] == -lit) {
                return -1;
            }
            normalized[out++] = lit;
        }
        normalized.resize(out);
        source = &normalized;
    }

    if (source->size() > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
        throw std::length_error("clause too large");
    }

    // New constraints may have false watches inside a formerly closed prefix.
    if(config_.omega_chrono_replay){
        // Only the main CDCL insertion is explicitly followed by enqueue of
        // its asserting literal. An arbitrary new attachment can make a
        // previously processed watch relevant immediately, not just after
        // another backtrack. Rewind for every nonasserting insertion.
        const bool safe=asserting&&learnt&&!source->empty()&&value_lit(source->front())!=0&&
            std::all_of(source->begin()+1,source->end(),[this](int l){return value_lit(l)==0;});
        omega_replay_barrier(safe);
    }
    const int cid = static_cast<int>(clauses_.size());
    Clause clause;
    clause.offset = literal_arena_.size();
    clause.size = static_cast<std::uint32_t>(source->size());
    clause.scan_cursor = 2;
    clause.learnt = learnt;
    clause.birth_lbd = lbd;
    if(learnt&&config_.modern_reduction!=ReductionSchedule::Fixed){clause.tier=static_cast<std::uint8_t>(lbd<=2?0:lbd<=6?1:2);clause.used=clause.tier==1;}
    // First-UIP learning has one unique current level, occupied by its UIP.
    // Rank policy counts antecedent levels, excluding that implied variable.
    clause.lbd = learnt && config_.rank_lbd && search_active_ ? std::max(1, lbd - 1) : lbd;
    literal_arena_.insert(literal_arena_.end(), source->begin(), source->end());
    clauses_.push_back(clause);
    if (learnt) learnt_ids_.push_back(cid);

    Clause& stored = clauses_.back();
    if (stored.size == 0) {
        root_unsat_ = true;
        return cid;
    }

    if (stored.size == 1) {
        if (!learnt && !enqueue(clause_lit(stored, 0), cid)) root_unsat_ = true;
        return cid;
    }

    const int first = clause_lit(stored, 0);
    const int second = clause_lit(stored, 1);
    if (stored.size == 2) {
        binary_watches_[static_cast<std::size_t>(lit_index(first))].push_back(BinaryWatcher{cid, encode_watch_literal(second)});
        binary_watches_[static_cast<std::size_t>(lit_index(second))].push_back(BinaryWatcher{cid, encode_watch_literal(first)});
        return cid;
    }

    watches_[static_cast<std::size_t>(lit_index(first))].push_back(Watcher{cid, encode_watch_literal(second)});
    watches_[static_cast<std::size_t>(lit_index(second))].push_back(Watcher{cid, encode_watch_literal(first)});
    return cid;
}

bool Solver::enqueue(int lit, int reason) {
    const int current = value_lit(lit);
    if (current == 1) return true;
    if (current == 0) return false;
    enqueue_unassigned(lit, reason);
    return true;
}

// BCP dispatch already knows whether dual-polarity values are enabled.
template<bool Cached> void Solver::enqueue_unassigned_impl(int lit, int reason) {
    const int v = var(lit);
    assert(config_.literal_cache == Cached);
    assert(assigns_[static_cast<std::size_t>(v)] < 0);
    if (reason >= 0) {
        Clause& c = clauses_[static_cast<std::size_t>(reason)];
        if (c.deleted) throw std::logic_error("deleted clause used as assignment reason");
        ++c.reason_refs;
    }

    const auto phase = static_cast<std::int8_t>(lit > 0 ? 1 : 0);
    assigns_[static_cast<std::size_t>(v)] = phase;
    if constexpr (Cached) {
        // lit_index(+v) is 2*(v-1); lit_index(-v) is the next byte.
        // Store the pair directly instead of encoding both signed literals.
        const auto base = static_cast<std::size_t>(2 * (v - 1));
        literal_values_[base] = phase;
        literal_values_[base + 1] = static_cast<std::int8_t>(1 - phase);
    }
    int assignment_level=decision_level();
    if(config_.chronological&&reason>=0&&!probing_&&vivify_ignored_<0){
        assignment_level=0;const Clause& c=clauses_[static_cast<std::size_t>(reason)];
        for(std::size_t k=0;k<c.size;++k){
            const int r=clause_lit(c,k);if(var(r)==v)continue;
            assignment_level=std::max(assignment_level,levels_[static_cast<std::size_t>(var(r))]);
        }
    }
    levels_[static_cast<std::size_t>(v)] = assignment_level;
    reasons_[static_cast<std::size_t>(v)] = reason;
    saved_phase_[static_cast<std::size_t>(v)] = phase;
    trail_.push_back(lit);
    stats_.max_trail = std::max(stats_.max_trail, trail_.size());
}

void Solver::enqueue_unassigned(int lit, int reason) {
    if (config_.literal_cache) enqueue_unassigned_impl<true>(lit, reason);
    else enqueue_unassigned_impl<false>(lit, reason);
}

// A checkpoint witnesses a complete ordinary BCP fixed point at its
// decision depth and clause generation. Every assignment in its prefix
// survives a later chronological backtrack to that depth. A live clause
// not satisfied at the checkpoint cannot acquire a new watch on one of
// those permanently false literals: relocation requires a nonfalse literal.
// A newly attached/strengthened clause is the exception, so invalidate the
// generation on insertion or reconstruction. Deletion and ID relocation
// alone do not add constraints or move watched literals.
void Solver::omega_replay_barrier(bool preserve_queue) noexcept {
    if(!preserve_queue)qhead_=0;
    if(omega_replay_checkpoints_.empty())return;
    if(++omega_replay_epoch_==0){omega_replay_checkpoints_.clear();omega_replay_epoch_=1;}
    ++stats_.omega_replay_invalidations;
}
void Solver::omega_record_fixed_point(){
    if(probing_||vivify_ignored_>=0||root_unsat_||qhead_!=trail_.size())return;
    const auto depth=static_cast<std::size_t>(decision_level());
    if(depth>=omega_replay_depth_limit_)return;
    if(omega_replay_checkpoints_.size()<=depth)omega_replay_checkpoints_.resize(depth+1);
    omega_replay_checkpoints_[depth]={omega_replay_epoch_,trail_.size()};
    ++stats_.omega_replay_checkpoints;
    stats_.omega_replay_workspace_bytes=omega_replay_checkpoints_.capacity()*sizeof(ReplayCheckpoint);
}
std::size_t Solver::omega_replay_prefix(int level,std::size_t boundary){
    const auto depth=static_cast<std::size_t>(level);
    std::size_t prefix=0;
    if(!probing_&&vivify_ignored_<0&&depth<omega_replay_checkpoints_.size()){
        const auto checkpoint=omega_replay_checkpoints_[depth];
        if(checkpoint.epoch==omega_replay_epoch_&&checkpoint.prefix<=boundary)
            prefix=checkpoint.prefix;
    }
    // A departed decision depth can never certify a later different branch.
    if(omega_replay_checkpoints_.size()>depth+1)omega_replay_checkpoints_.resize(depth+1);
    if(prefix){++stats_.omega_replay_uses;stats_.omega_replay_skipped+=prefix;}
    else ++stats_.omega_replay_fallbacks;
    return prefix;
}

int Solver::propagate(){
    const int result=propagate_dispatch();
    if(config_.omega_chrono_replay&&result==-1)omega_record_fixed_point();
    return result;
}

int Solver::propagate_dispatch() {
    // All dispatch stays outside watched-literal loops. The historical
    // kernel has neither tick updates nor a tick flag branch in its body.
    if(config_.omega_indexed_watches){
        if(config_.walk_tick_trigger&&config_.local_walk&&config_.walk_budget&&!stats_.walk_attempts)
            return propagate_impl<false,true,true,true,false,true>();
        if(config_.specialized_hotpath&&!config_.telemetry)
            return propagate_impl<false,true,true,false,true,true>();
        return propagate_impl<false,true,true,false,false,true>();
    }
    if(config_.walk_tick_trigger&&config_.local_walk&&config_.walk_budget&&!stats_.walk_attempts){
        if(config_.literal_cache) return propagate_impl<false,true,true,true>();
        if(config_.fast_bcp) return propagate_impl<false,true,false,true>();
        return propagate_impl<false,false,false,true>();
    }
    if(config_.specialized_hotpath&&!config_.telemetry){
        if(config_.literal_cache) return propagate_impl<false,true,true,false,true>();
        if(config_.fast_bcp) return propagate_impl<false,true,false,false,true>();
        return propagate_impl<false,false,false,false,true>();
    }
    if (config_.literal_cache) return propagate_impl<false, true, true>();
    if (config_.fast_bcp) return propagate_impl<false, true, false>();
    return propagate_impl<false>();
}

int Solver::propagate_budgeted() {
    if(config_.omega_indexed_watches)return propagate_impl<true,true,true,false,false,true>();
    if (config_.literal_cache) return propagate_impl<true, true, true>();
    if (config_.fast_bcp) return propagate_impl<true, true, false>();
    return propagate_impl<true>();
}

template<bool Vivifying, bool Fast, bool Cached, bool CountTicks, bool NoTelemetry, bool Indexed> int Solver::propagate_impl() {
    static_assert(!Indexed||Cached);
    ProfileScope profile(*this, ProfilePhase::Propagation);
    const auto read_value = [this](int lit) noexcept -> int {
        if constexpr (Cached) return literal_values_[static_cast<std::size_t>(lit_index(lit))];
        else return value_lit(lit);
    };
    const auto read_watch_value=[&](int stored) noexcept -> int {
        if constexpr(Indexed)return literal_values_[static_cast<std::size_t>(stored)];
        else return read_value(stored);
    };
    [[maybe_unused]] const auto charge = [this]() {
        if (probing_) {
            if (probe_left_ == 0) return false;
            --probe_left_; ++stats_.probe_work;
            return (stats_.probe_work & 1023U) != 0U || !timed_out();
        }
        if (vivify_left_ == 0) return false;
        --vivify_left_; ++stats_.vivify_work;
        return (stats_.vivify_work & 1023U) != 0U || !timed_out();
    };
    // Count only in the dedicated kernel; commit even on early conflict.
    std::uint64_t ticks=0;
    struct TickCommit { std::uint64_t& total; const std::uint64_t& delta;
        ~TickCommit(){if constexpr(CountTicks)total+=std::min(delta,std::numeric_limits<std::uint64_t>::max()-total);}
    };
    [[maybe_unused]] TickCommit tick_commit{stats_.walk_search_ticks,ticks};
    while (qhead_ < trail_.size()) {
        if constexpr(CountTicks)++ticks;
        if constexpr (Vivifying) { if (!charge()) return -3; }
        const int p = trail_[qhead_++];
        ++stats_.propagations;
        const std::size_t false_index = static_cast<std::size_t>(lit_index(-p));

        const auto& binary = binary_watches_[false_index];
        for (const BinaryWatcher& watcher : binary) {
            if constexpr(CountTicks)++ticks;
            if constexpr (Vivifying) { if (!charge()) return -3; }
            // Binary clauses are never reduced; the watcher is the implication.
            const int value = read_watch_value(watcher.implied);
            if (value == 0) return watcher.clause;
            if (value < 0) {
                const int implied=Indexed?decode_indexed_literal(watcher.implied):watcher.implied;
                if constexpr (Fast) enqueue_unassigned_impl<Cached>(implied, watcher.clause);
                else if (!enqueue(implied, watcher.clause)) return watcher.clause;
            }
        }

        auto& ws = watches_[false_index];
        std::size_t i = 0;
        while (i < ws.size()) {
            if constexpr(CountTicks)++ticks;
            if constexpr (Vivifying) {
                if (!charge()) return -3;
                if (ws[i].clause == vivify_ignored_) { ++i; continue; }
            }
            if constexpr(!NoTelemetry)if (config_.telemetry) ++stats_.watch_visits;
            if (read_watch_value(ws[i].blocker) == 1) {
                if constexpr(!NoTelemetry)if (config_.telemetry) ++stats_.blocker_hits;
                ++i;
                continue;
            }
            const int cid = ws[i].clause;
            Clause& c = clauses_[static_cast<std::size_t>(cid)];
            if (c.deleted) {
                ws[i] = ws.back();
                ws.pop_back();
                continue;
            }

            int* row=nullptr;
            if constexpr(Indexed)row=literal_arena_.data()+c.offset;
            const auto literal=[&](std::size_t k) noexcept -> int& {
                if constexpr(Indexed)return row[k];
                else return clause_lit(c,k);
            };
            int false_slot = -1;
            if (literal(0) == -p) false_slot = 0;
            else if (literal(1) == -p) false_slot = 1;
            else {
                ws[i] = ws.back();
                ws.pop_back();
                continue;
            }

            const int other_slot = 1 - false_slot;
            const int other_lit = literal(static_cast<std::size_t>(other_slot));
            const int stored_other=Indexed?lit_index(other_lit):other_lit;
            ws[i].blocker = stored_other;
            const int watched_value = read_value(other_lit);
            if (watched_value == 1) {
                ++i;
                continue;
            }

            bool moved = false;
            [[maybe_unused]] bool exhausted = false;
            std::size_t start = static_cast<std::size_t>(c.scan_cursor);
            if (start < 2 || start >= static_cast<std::size_t>(c.size)) start = 2;

            auto try_range = [&](std::size_t begin, std::size_t end) {
                for (std::size_t k = begin; k < end; ++k) {
                    if constexpr(CountTicks)++ticks;
                    if constexpr (Vivifying) { if (!charge()) { exhausted = true; return; } }
                    const int candidate = literal(k);
                    if (read_value(candidate) == 0) continue;

                    std::swap(literal(static_cast<std::size_t>(false_slot)), literal(k));
                    c.scan_cursor = static_cast<std::uint32_t>(k + 1 < static_cast<std::size_t>(c.size) ? k + 1 : 2);
                    const int new_watch = literal(static_cast<std::size_t>(false_slot));
                    const Watcher moved_watcher{cid, stored_other};
                    ws[i] = ws.back();
                    ws.pop_back();
                    watches_[static_cast<std::size_t>(lit_index(new_watch))].push_back(moved_watcher);
                    moved = true;
                    return;
                }
            };

            try_range(start, static_cast<std::size_t>(c.size));
            if (!moved && !exhausted && start > 2) try_range(2, start);
            if constexpr (Vivifying) { if (exhausted) return -3; }
            if (moved) continue;

            if constexpr (Fast) {
                // No assignments change during the replacement scan.
                if (watched_value == 0) return cid;
                enqueue_unassigned_impl<Cached>(other_lit, cid);
            } else {
                const int other_value = value_lit(other_lit);
                if (other_value == 0) return cid;
                if (!enqueue(other_lit, cid)) return cid;
            }
            ++i;
        }

        if ((stats_.propagations & 0x3FFFU) == 0U && timed_out()) return -2;
    }
    return -1;
}

int Solver::probe_database(std::uint64_t budget) {
    ProfileScope profile(*this, ProfilePhase::Inprocessing);
    if (decision_level() != 0) throw std::logic_error("probing requires root level");
    if (budget == 0 || nvars_ > 200000 || timed_out()) return timed_out() ? -2 : -1;
    // Propagate root assignments first; otherwise a probe could accidentally
    // treat a root implication as depending on its temporary assumption.
    int conflict = propagate();
    if (conflict != -1) return conflict;
    ++stats_.probe_rounds;
    const auto phases = saved_phase_;
    std::vector<int> candidates;
    while (!order_heap_.empty() && candidates.size() < 128) {
        const int v = order_heap_.pop();
        if (assigns_[static_cast<std::size_t>(v)] < 0 && decision_enabled_[static_cast<std::size_t>(v)] != 0)
            candidates.push_back(v);
    }
    for (int v : candidates) order_heap_.ensure(v);
    probe_left_ = budget;
    std::vector<int> consequences;
    for (int v : candidates) {
        for (int sign : {1, -1}) {
            if (probe_left_ == 0 || timed_out()) break;
            if (assigns_[static_cast<std::size_t>(v)] >= 0) continue;
            const int assumption = sign * v;
            const std::size_t root_end = trail_.size();
            trail_lim_.push_back(root_end);
            if (!enqueue(assumption, -1)) throw std::logic_error("invalid probe assumption");
            ++stats_.probe_attempts;
            probing_ = true;
            conflict = propagate_budgeted();
            probing_ = false;
            consequences.clear();
            if (conflict < 0) {
                // Every reached consequence is justified even if the work
                // budget exhausted before its own watches were processed.
                for (std::size_t i = root_end + 1; i < trail_.size() && consequences.size() < 8; ++i) {
                    const int implied = trail_[i];
                    bool present = false;
                    for (const auto& edge : binary_watches_[static_cast<std::size_t>(lit_index(-assumption))]) {
                        if (probe_left_ == 0) { present = true; break; }
                        --probe_left_; ++stats_.probe_work;
                        if (decode_watch_literal(edge.implied) == implied) { present = true; break; }
                    }
                    if (!present) consequences.push_back(implied);
                }
            }
            cancel_until(0);
            // Temporary probes must not rephase the actual search.
            saved_phase_ = phases;
            if (conflict >= 0) {
                const std::vector<int> unit{-assumption};
                log_clause(unit);
                const int cid = add_clause(unit, true, 1);
                ++stats_.learnt_clauses; ++stats_.birth_lbd_histogram[1]; ++stats_.probe_units;
                if (!enqueue(-assumption, cid)) return cid;
                conflict = propagate();
                if (conflict != -1) return conflict;
            } else {
                for (int implied : consequences) {
                    const std::vector<int> binary{-assumption, implied};
                    log_clause(binary); add_clause(binary, true, 2);
                    ++stats_.learnt_clauses; ++stats_.birth_lbd_histogram[2]; ++stats_.probe_binaries;
                }
            }
        }
        if (probe_left_ == 0 || timed_out()) break;
    }
    return timed_out() ? -2 : -1;
}

// Root-level two-sided probing. Each recorded consequence has a concrete
// propagation witness under one assumption. Common consequences require
// two RUP conditional binaries before the RUP unit (case split).
int Solver::split_probe_database(std::uint64_t budget) {
    ProfileScope profile(*this, ProfilePhase::Inprocessing);
    if(decision_level()!=0)throw std::logic_error("split probe requires root");
    if(!budget||nvars_>200000||clauses_.size()>1000000||timed_out())
        return timed_out()?-2:-1;
    int conflict=propagate();
    if(conflict!=-1)return conflict;
    ++stats_.split_probe_rounds;
    const auto work_before=stats_.probe_work;
    struct Account {
        SolverStats& stats; std::uint64_t before;
        ~Account(){stats.split_probe_work+=stats.probe_work-before;}
    } account{stats_,work_before};
    probe_left_=budget;
    auto charge=[&](){
        if(!probe_left_)return false;
        --probe_left_;++stats_.probe_work;
        return (stats_.probe_work&1023U)!=0U||!timed_out();
    };
    // Rank by current activity using the existing heap; inspect at most
    // 256 candidates per pass, and restore every popped eligible entry.
    std::vector<int> candidates;
    while(!order_heap_.empty()&&candidates.size()<256&&charge()){
        const int v=order_heap_.pop();
        if(assigns_[static_cast<std::size_t>(v)]<0&&decision_enabled_[static_cast<std::size_t>(v)])
            candidates.push_back(v);
    }
    for(int v:candidates)order_heap_.ensure(v);
    const auto root_phases=saved_phase_;
    std::vector<std::int8_t> positive(static_cast<std::size_t>(nvars_)+1,-1);
    std::vector<int> marked, common;
    auto unit=[&](int lit)->int{
        if(value_lit(lit)==1)return -1;
        log_clause({lit});
        const int cid=add_clause({lit},true,1);
        ++stats_.learnt_clauses;++stats_.birth_lbd_histogram[1];++stats_.split_probe_units;
        if(!enqueue(lit,cid))return cid;
        return propagate();
    };
    for(int v:candidates){
        if(!probe_left_||timed_out())break;
        if(assigns_[static_cast<std::size_t>(v)]>=0)continue;
        marked.clear();common.clear();
        bool complete=true;int failed=0;
        for(int sign:{1,-1}){
            const int assumption=sign*v;
            const auto root=trail_.size();
            trail_lim_.push_back(root);
            if(!enqueue(assumption,-1))throw std::logic_error("split assumption conflict");
            probing_=true;
            const int result=propagate_budgeted();
            probing_=false;
            if(result>=0)failed=assumption;
            else if(result!=-1)complete=false;
            else{
                // A fixed bounded prefix per branch limits workspace and
                // proof growth; no inference is made from absent literals.
                for(std::size_t i=root+1;i<trail_.size();++i){
                    if(!charge()){complete=false;break;}
                    const int l=trail_[i];const auto x=static_cast<std::size_t>(var(l));
                    if(sign>0){
                        if(marked.size()>=4096)break;
                        positive[x]=static_cast<std::int8_t>(l>0);marked.push_back(l);
                    }else if(positive[x]==static_cast<std::int8_t>(l>0)&&common.size()<32){
                        common.push_back(l);
                    }
                }
            }
            for(std::size_t i=root;i<trail_.size();++i){
                const auto x=static_cast<std::size_t>(var(trail_[i]));
                saved_phase_[x]=root_phases[x];
            }
            cancel_until(0);
            if(failed||!complete)break;
        }
        for(int l:marked)positive[static_cast<std::size_t>(var(l))]=-1;
        if(failed){
            conflict=unit(-failed);
            if(conflict!=-1)return conflict;
        }else if(complete){
            ++stats_.split_probe_pairs;
            for(int l:common){
                if(!charge()||timed_out())break;
                if(value_lit(l)==1)continue;
                // Both assumption branches were checked on the current
                // database. Adding clauses cannot invalidate the RUP traces.
                // Keep both binaries live; ordinary reduction retains them.
                log_clause({-v,l});add_clause({-v,l},true,2);
                log_clause({v,l});add_clause({v,l},true,2);
                stats_.learnt_clauses+=2;stats_.birth_lbd_histogram[2]+=2;
                stats_.split_probe_binaries+=2;
                conflict=unit(l);
                if(conflict!=-1)return conflict;
            }
        }
    }
    return timed_out()?-2:-1;
}

int Solver::vivify_database(std::uint64_t budget) {
    ProfileScope profile(*this, ProfilePhase::Inprocessing);
    if (decision_level() != 0) throw std::logic_error("vivification requires root level");
    if (budget == 0 || nvars_ > 200000 || clauses_.size() > 1000000 || literal_arena_.size() > 4000000 || timed_out())
        return timed_out() ? -2 : -1;
    const auto phases = saved_phase_;
    vivify_left_ = budget;
    std::vector<int> candidates;
    for (std::size_t i = 0; i < clauses_.size(); ++i) {
        const Clause& c = clauses_[i];
        if (!c.deleted && c.size >= 3 && c.size <= 64 && c.reason_refs == 0 && (!c.learnt || c.lbd <= 6))
            candidates.push_back(static_cast<int>(i));
    }
    std::stable_sort(candidates.begin(), candidates.end(), [this](int a, int b) {
        const Clause& x = clauses_[static_cast<std::size_t>(a)];
        const Clause& y = clauses_[static_cast<std::size_t>(b)];
        if (x.learnt != y.learnt) return x.learnt;
        return x.size < y.size;
    });
    std::vector<int> original, shortened;
    int root_conflict = -1;
    for (int cid : candidates) {
        if (vivify_left_ == 0 || timed_out()) break;
        const Clause& c = clauses_[static_cast<std::size_t>(cid)];
        if (c.deleted || c.reason_refs != 0) continue;
        original.clear();
        bool satisfied = false;
        for (std::size_t k = 0; k < c.size; ++k) {
            const int lit = clause_lit(c, k);
            original.push_back(lit);
            if (value_lit(lit) == 1) satisfied = true;
        }
        if (satisfied) continue;
        ++stats_.vivify_attempts;
        // Decisions are temporary assumptions. The candidate itself is ignored;
        // completed propagation is the only source of strengthening evidence.
        vivify_ignored_ = cid;
        trail_lim_.push_back(trail_.size());
        shortened.clear();
        bool complete = true;
        for (int lit : original) {
            if (vivify_left_ == 0 || timed_out()) { complete = false; break; }
            --vivify_left_; ++stats_.vivify_work;
            const int val = value_lit(lit);
            if (val == 0) continue;
            shortened.push_back(lit);
            if (val == 1) break;
            if (!enqueue(-lit, -1)) throw std::logic_error("vivification assumption conflict");
            const int conflict = propagate_budgeted();
            if (conflict == -2 || conflict == -3) { complete = false; break; }
            if (conflict >= 0) break;
        }
        cancel_until(0);
        vivify_ignored_ = -1;
        if (!complete || shortened.size() >= original.size()) continue;
        // Addition must precede deletion. If all literals were visited without
        // conflict, the original clause plus the skipped implications supports
        // the shortened clause by RUP as well.
        log_clause(shortened);
        Clause& old = clauses_[static_cast<std::size_t>(cid)];
        const bool learnt = old.learnt;
        const int lbd = old.lbd;
        const int birth_lbd = old.birth_lbd;
        const bool used = old.used;
        const auto tier=old.tier;
        const double activity = old.activity;
        if (old.reason_refs != 0) throw std::logic_error("vivification removed a locked reason");
        log_record(original, true);
        old.deleted = true; ++dead_descriptors_; dead_literals_ += old.size;
        ++stats_.vivified_clauses;
        stats_.vivify_removed += original.size() - shortened.size();
        const int replacement = add_clause(shortened, learnt, birth_lbd);
        clauses_[static_cast<std::size_t>(replacement)].lbd = lbd;
        clauses_[static_cast<std::size_t>(replacement)].used = used;
        clauses_[static_cast<std::size_t>(replacement)].tier=tier;
        clauses_[static_cast<std::size_t>(replacement)].activity = activity;
        if (root_unsat_) { root_conflict = replacement; break; }
        if (shortened.size() == 1 && !enqueue(shortened[0], replacement)) { root_conflict = replacement; break; }
        // New watches must see all persistent roots, including roots whose
        // propagation predates replacement. Never rely on old watch positions.
        qhead_ = 0;
        root_conflict = propagate();
        if (root_conflict != -1) break;
    }
    cancel_until(0);
    vivify_ignored_ = -1;
    saved_phase_ = phases;
    learnt_ids_.erase(std::remove_if(learnt_ids_.begin(), learnt_ids_.end(), [this](int cid) {
        return clauses_[static_cast<std::size_t>(cid)].deleted;
    }), learnt_ids_.end());
    if (root_conflict != -1) return root_conflict;
    return timed_out() ? -2 : -1;
}

void Solver::cancel_until(int level) {
    ProfileScope profile(*this, ProfilePhase::Backtrack);
    if (decision_level() <= level) return;
    const std::size_t target = trail_lim_[static_cast<std::size_t>(level)];
    const bool chronological=config_.chronological;
    const auto replay=(chronological&&config_.omega_chrono_replay)?omega_replay_prefix(level,target):0;
    for (std::size_t i = trail_.size(); i > target; --i) {
        const int lit = trail_[i - 1];
        const int v = var(lit);
        if(chronological&&levels_[static_cast<std::size_t>(v)]<=level)continue;
        const int reason = reasons_[static_cast<std::size_t>(v)];
        if (reason >= 0) {
            Clause& c = clauses_[static_cast<std::size_t>(reason)];
            if (c.reason_refs == 0) throw std::logic_error("reason reference underflow");
            --c.reason_refs;
        }
        assigns_[static_cast<std::size_t>(v)] = -1;
        if (config_.literal_cache) {
            const auto base = static_cast<std::size_t>(2 * (v - 1));
            literal_values_[base] = -1;
            literal_values_[base + 1] = -1;
        }
        levels_[static_cast<std::size_t>(v)] = 0;
        reasons_[static_cast<std::size_t>(v)] = -1;
        if (decision_enabled_[static_cast<std::size_t>(v)] != 0) order_heap_.ensure(v);
    }
    std::size_t kept=target;
    if(chronological){
        for(std::size_t i=target;i<trail_.size();++i){
            const int l=trail_[i];
            if(assigns_[static_cast<std::size_t>(var(l))]>=0){trail_[kept++]=l;++stats_.chrono_retained;}
        }
    }
    trail_.resize(kept);
    if (config_.target_phases) target_shared_prefix_ = std::min(target_shared_prefix_, target);
    trail_lim_.resize(static_cast<std::size_t>(level));
    // Revisit every retained event after the certified fixed prefix.
    // Default and invalidated candidate generations replay from zero.
    qhead_ = chronological?replay:std::min(qhead_, trail_.size());
    if(config_.vmtf)vmtf_cursor_=vmtf_head_;
}

int Solver::pick_branch_lit() {
    ProfileScope profile(*this, ProfilePhase::Branch);
    if(focused_vmtf()){
        for(int v=vmtf_cursor_;v;v=vmtf_cursor_){
            vmtf_cursor_=vmtf_next_[static_cast<std::size_t>(v)];
            if(assigns_[static_cast<std::size_t>(v)]>=0||!decision_enabled_[static_cast<std::size_t>(v)])continue;
            ++stats_.vmtf_decisions;
            return saved_phase_[static_cast<std::size_t>(v)]?v:-v;
        }
        return 0;
    }
    while (!order_heap_.empty()) {
        const int v = order_heap_.pop();
        if (assigns_[static_cast<std::size_t>(v)] != -1 || decision_enabled_[static_cast<std::size_t>(v)] == 0) continue;
        if (config_.target_phases && search_active_ && (!config_.x_branch || x_search_.stable()) && target_phase_[static_cast<std::size_t>(v)] >= 0) {
            ++stats_.target_decisions;
            return target_phase_[static_cast<std::size_t>(v)] != 0 ? v : -v;
        }
        return saved_phase_[static_cast<std::size_t>(v)] != 0 ? v : -v;
    }
    return 0;
}

void Solver::capture_target() {
    ProfileScope profile(*this, ProfilePhase::Heuristics);
    if (trail_.size() <= target_depth_) return;
    // The shared prefix is shortened on every backtrack. Only changed suffixes
    // are copied, avoiding quadratic snapshots on a conflict-free descent.
    for (std::size_t i = target_shared_prefix_; i < trail_.size(); ++i) {
        const int lit = trail_[i];
        target_phase_[static_cast<std::size_t>(var(lit))] = static_cast<std::int8_t>(lit > 0 ? 1 : 0);
        ++stats_.target_phase_writes;
    }
    target_shared_prefix_ = target_depth_ = trail_.size();
    ++stats_.target_captures;
}

void Solver::activate_search() {
    ProfileScope profile(*this, ProfilePhase::Heuristics);
    if (search_active_) return;
    search_active_ = true; ++stats_.search_activations;
    if (config_.rank_lbd) {
        // Before activation these clauses used the unchanged birth score.
        // Normalize every live rank once; protected admission stays immutable.
        for (int cid : learnt_ids_) {
            Clause& c = clauses_[static_cast<std::size_t>(cid)];
            c.lbd = std::max(1, c.birth_lbd - 1);
        }
    }
    const auto limit = std::numeric_limits<std::uint64_t>::max();
    next_target_reset_ = target_window_ > limit - stats_.conflicts ? limit : stats_.conflicts + target_window_;
}

void Solver::maybe_activate_search() {
    if (search_active_ || !(config_.rank_lbd || config_.dynamic_lbd || config_.target_phases || config_.reason_bump || config_.recent_use)) return;
    const bool conflict_budget = config_.search_warmup > 0 && stats_.conflicts >= config_.search_warmup;
    const bool time_budget = config_.search_warmup_seconds > 0.0 &&
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time_).count() >= config_.search_warmup_seconds;
    if (conflict_budget || time_budget) activate_search();
}

int Solver::compute_antecedent_lbd(const Clause& clause, int implied_variable) {
    ++level_epoch_;
    if (level_epoch_ == 0) { std::fill(level_marks_.begin(), level_marks_.end(), 0); level_epoch_ = 1; }
    int distinct = 0;
    for (std::size_t i = 0; i < clause.size; ++i) {
        const int v = var(clause_lit(clause, i));
        if (v == implied_variable) continue;
        const auto level = static_cast<std::size_t>(levels_[static_cast<std::size_t>(v)]);
        if (level == 0 || level_marks_[level] == level_epoch_) continue;
        level_marks_[level] = level_epoch_; ++distinct;
    }
    return std::max(1, distinct);
}

bool Solver::protected_clause(const Clause& clause) const noexcept {
    if(config_.modern_reduction!=ReductionSchedule::Fixed)return clause.size<=2||clause.tier==0;
    const int tier_score = config_.rank_lbd || config_.fixed_lbd_tier ? clause.birth_lbd : clause.lbd;
    return clause.size <= 2 || tier_score <= 2;
}

void Solver::bump_reason_variables(const std::vector<int>& learnt) {
    ProfileScope profile(*this, ProfilePhase::Heuristics);
    ++reason_bump_epoch_;
    if (reason_bump_epoch_ == 0) {
        std::fill(reason_bump_marks_.begin(), reason_bump_marks_.end(), 0); reason_bump_epoch_ = 1;
    }
    std::uint64_t left = config_.reason_bump_budget;
    for (int lit : learnt) {
        const int implied = var(lit);
        const int cid = reasons_[static_cast<std::size_t>(implied)];
        if (cid < 0) continue;
        const Clause& c = clauses_[static_cast<std::size_t>(cid)];
        if (c.deleted) throw std::logic_error("reason bump reached deleted clause");
        for (std::size_t i = 0; i < c.size; ++i) {
            if (left == 0) return;
            --left; ++stats_.reason_bump_scans;
            const int v = var(clause_lit(c, i));
            const auto index = static_cast<std::size_t>(v);
            if (v == implied || levels_[index] == 0 || reason_bump_marks_[index] == reason_bump_epoch_) continue;
            reason_bump_marks_[index] = reason_bump_epoch_;
            bump_variable(v); ++stats_.reason_bumps;
        }
    }
}

void Solver::rescale_activities() {
    for (int v = 1; v <= nvars_; ++v) activity_[static_cast<std::size_t>(v)] *= 1e-100;
    var_inc_ *= 1e-100;
    order_heap_.rebuild();
}

void Solver::bump_variable(int variable) {
    if(config_.vmtf)vmtf_touch(variable);
    activity_[static_cast<std::size_t>(variable)] += var_inc_;
    const bool rescaled = activity_[static_cast<std::size_t>(variable)] > 1e100;
    if (rescaled) rescale_activities();
    if (decision_enabled_[static_cast<std::size_t>(variable)] != 0) {
        // Rescale rebuilds the whole heap; otherwise the positive activity
        // increment can only improve this variable's unchanged-rank key.
        if (rescaled) order_heap_.ensure(variable);
        else order_heap_.increase(variable);
    }
    if (config_.telemetry) {
        ++stats_.heap_updates;
        stats_.peak_heap_entries = std::max(stats_.peak_heap_entries, static_cast<std::uint64_t>(order_heap_.size()));
    }
}

void Solver::decay_activities() {
    var_inc_ /= config_.x_branch ? x_search_.decay() : config_.var_decay;
    clause_inc_ /= config_.clause_decay;
    if (clause_inc_ > 1e100) {
        for (int cid : learnt_ids_) clauses_[static_cast<std::size_t>(cid)].activity *= 1e-100;
        clause_inc_ *= 1e-100;
    }
}

int Solver::compute_lbd(const std::vector<int>& clause) {
    ++level_epoch_;
    if (level_epoch_ == 0) {
        std::fill(level_marks_.begin(), level_marks_.end(), 0);
        level_epoch_ = 1;
    }

    int distinct = 0;
    for (int lit : clause) {
        const int level = levels_[static_cast<std::size_t>(var(lit))];
        const std::size_t index = static_cast<std::size_t>(level);
        if (level_marks_[index] == level_epoch_) continue;
        level_marks_[index] = level_epoch_;
        ++distinct;
    }
    return distinct;
}

// Reasons form an acyclic trail DAG. Recompute marks per candidate,
// because the current learned clause membership changes after removal.
bool Solver::deep_redundant(int lit,std::uint64_t& budget){
    ++stats_.deep_minimize_attempts;
    if(++deep_epoch_==0){std::fill(deep_marks_.begin(),deep_marks_.end(),0);deep_epoch_=1;}
    deep_stack_.clear();deep_stack_.push_back(lit);
    deep_marks_[static_cast<std::size_t>(var(lit))]=deep_epoch_;
    while(!deep_stack_.empty()){
        const int q=deep_stack_.back();deep_stack_.pop_back();
        const auto vi=static_cast<std::size_t>(var(q));
        const int rid=reasons_[vi];
        if(rid<0||value_lit(q)!=0)return false;
        const Clause& reason=clauses_[static_cast<std::size_t>(rid)];
        if(reason.deleted)throw std::logic_error("deep minimization reached deleted reason");
        bool pivot=false;
        for(std::size_t k=0;k<reason.size;++k){
            if(!budget)return false;
            --budget;++stats_.deep_minimize_work;
            const int r=clause_lit(reason,k);
            if(r==-q){pivot=true;continue;}
            if(value_lit(r)!=0)return false;
            const auto ri=static_cast<std::size_t>(var(r));
            if(levels_[ri]==0||literal_marks_[static_cast<std::size_t>(lit_index(r))]==literal_epoch_)continue;
            if(reasons_[ri]<0)return false;
            if(deep_marks_[ri]==deep_epoch_)continue;
            deep_marks_[ri]=deep_epoch_;deep_stack_.push_back(r);
        }
        if(!pivot)return false;
    }
    return true;
}

// Structural policy: aggressive minimization is reserved for a quotient
// whose removed representatives are at least as numerous as the survivors.
// No filename, truth label, instance hash or historical result enters routing.
bool Solver::reach_policy_enabled() const noexcept {
    return config_.reach_minimize&&(!config_.quotient_reach||stats_.quotient_reach_enabled!=0);
}

void Solver::configure_quotient_reach(){
    if(!config_.quotient_reach||!config_.reach_minimize||!config_.reach_minimize_budget)return;
    std::uint64_t removed=0;
    for(int v=1;v<=nvars_;++v)
        if(!decision_enabled_[static_cast<std::size_t>(v)])++removed;
    stats_.quotient_reach_removed_variables=removed;
    const auto total=static_cast<std::uint64_t>(nvars_);
    stats_.quotient_reach_enabled=total>0&&removed>0&&removed>=total-removed?1U:0U;
    if(stats_.quotient_reach_enabled){
        reach_marks_.assign(static_cast<std::size_t>(2*nvars_),0);
        reach_queue_.reserve(97);
    }
}

// The binary graph gives an explicit unit propagation path. If q
// implies another retained literal r, C without q is RUP
// using C and this path. Only complete witnessed paths remove literals.
bool Solver::reach_redundant(int q,std::uint64_t& budget){
    ++stats_.reach_minimize_attempts;
    if(++reach_epoch_==0){std::fill(reach_marks_.begin(),reach_marks_.end(),0);reach_epoch_=1;}
    reach_queue_.clear();reach_queue_.push_back(q);
    reach_marks_[static_cast<std::size_t>(lit_index(q))]=reach_epoch_;
    for(std::size_t head=0;head<reach_queue_.size();++head){
        const int from=reach_queue_[head];
        for(const auto& edge:binary_watches_[static_cast<std::size_t>(lit_index(-from))]){
            if(!budget)return false;
            --budget;++stats_.reach_minimize_work;
            if(clauses_[static_cast<std::size_t>(edge.clause)].deleted)continue;
            const int to=decode_watch_literal(edge.implied);
            if(to!=q&&literal_marks_[static_cast<std::size_t>(lit_index(to))]==literal_epoch_)
                return true;
            const auto idx=static_cast<std::size_t>(lit_index(to));
            if(reach_marks_[idx]==reach_epoch_)continue;
            reach_marks_[idx]=reach_epoch_;
            reach_queue_.push_back(to);
        }
    }
    return false;
}

void Solver::omega_minimize_clause(std::vector<int>& clause){
    if(clause.size()<=2)return;
    std::uint64_t budget=ReasonClosure::limit;
    std::size_t out=1;
    auto reason=[this](int q){return reasons_[static_cast<std::size_t>(var(q))];};
    auto size=[this](int cid){
        const auto& c=clauses_[static_cast<std::size_t>(cid)];
        if(c.deleted)throw std::logic_error("omega closure reached deleted reason");
        return static_cast<std::size_t>(c.size);
    };
    auto literal=[this](int cid,std::size_t k){return clause_lit(clauses_[static_cast<std::size_t>(cid)],k);};
    auto value=[this](int q){return value_lit(q);};
    auto level=[this](int q){return levels_[static_cast<std::size_t>(var(q))];};
    auto member=[this](int q){return literal_marks_[static_cast<std::size_t>(lit_index(q))]==literal_epoch_;};
    for(std::size_t i=1;i<clause.size();++i){
        const int q=clause[i];bool removed=false;
        if(budget&&reason(q)>=0){
            ++stats_.omega_reason_attempts;
            removed=omega_closure_.prove(q,budget,stats_.omega_reason_work,stats_.omega_reason_hits,
                                         reason,size,literal,value,level,member);
            if(!budget&&!removed)++stats_.omega_reason_budget_stops;
        }
        if(removed){
            literal_marks_[static_cast<std::size_t>(lit_index(q))]=0;
            ++stats_.omega_reason_removed;
        }else clause[out++]=q;
    }
    clause.resize(out);
    omega_closure_.clear();
}

void Solver::minimize_clause(std::vector<int>& clause) {
    if (clause.size() <= 2) return;

    ++literal_epoch_;
    if (literal_epoch_ == 0) {
        std::fill(literal_marks_.begin(), literal_marks_.end(), 0);
        literal_epoch_ = 1;
    }
    for (int lit : clause) {
        literal_marks_[static_cast<std::size_t>(lit_index(lit))] = literal_epoch_;
    }

    // Stable in-place filtering. out never exceeds i; unread suffix and
    // literal membership marks are independent of the overwritten prefix.
    std::size_t kept = 1;
    std::uint64_t deep_budget=config_.deep_minimize?config_.deep_minimize_budget:0;

    for (std::size_t i = 1; i < clause.size(); ++i) {
        const int q = clause[i];
        const int v = var(q);
        const int rid = reasons_[static_cast<std::size_t>(v)];
        bool removable = rid >= 0;
        if (removable) {
            const Clause& reason = clauses_[static_cast<std::size_t>(rid)];
            const int assigned_lit = assigns_[static_cast<std::size_t>(v)] == 1 ? v : -v;
            bool found_pivot = false;
            for (std::size_t k = 0; k < static_cast<std::size_t>(reason.size); ++k) {
                const int r = clause_lit(reason, k);
                if (r == assigned_lit) {
                    found_pivot = true;
                    continue;
                }
                if (levels_[static_cast<std::size_t>(var(r))] != 0 &&
                    literal_marks_[static_cast<std::size_t>(lit_index(r))] != literal_epoch_) {
                    removable = false;
                    break;
                }
            }
            removable = removable && found_pivot;
        }

        if(!removable&&rid>=0&&deep_budget&&deep_redundant(q,deep_budget)){
            removable=true;++stats_.deep_minimize_removed;
        }
        if (removable) {
            literal_marks_[static_cast<std::size_t>(lit_index(q))] = 0;
        } else {
            if (kept != i) clause[kept] = q;
            ++kept;
        }
    }

    clause.resize(kept);
    if(config_.omega_reason_closure)omega_minimize_clause(clause);

    if (config_.binary_minimize) {
        std::uint64_t budget = config_.binary_minimize_budget;
        std::size_t out = 1;
        for (std::size_t i = 1; i < clause.size(); ++i) {
            const int q = clause[i];
            bool removable = false;
            for (const auto& edge : binary_watches_[static_cast<std::size_t>(lit_index(-q))]) {
                if (budget == 0) break;
                --budget; ++stats_.binary_edges_scanned;
                const int implied=decode_watch_literal(edge.implied);
                if (implied != q && literal_marks_[static_cast<std::size_t>(lit_index(implied))] == literal_epoch_) {
                    removable = true; break;
                }
            }
            if (removable) {
                literal_marks_[static_cast<std::size_t>(lit_index(q))] = 0;
                ++stats_.binary_literals_removed;
            } else clause[out++] = q;
        }
        clause.resize(out);
    }
    if(reach_policy_enabled()&&config_.reach_minimize_budget&&
       stats_.conflicts>=config_.reach_minimize_start&&clause.size()>2){
        std::uint64_t budget=config_.reach_minimize_budget;
        std::size_t out=1;
        for(std::size_t i=1;i<clause.size();++i){
            const int q=clause[i];
            if(budget&&reach_redundant(q,budget)){
                literal_marks_[static_cast<std::size_t>(lit_index(q))]=0;
                ++stats_.reach_minimize_removed;
            }else clause[out++]=q;
        }
        clause.resize(out);
    }
}

void Solver::analyze(int conflict_clause, std::vector<int>& learnt, int& backtrack) {
    const bool extras=!(config_.specialized_hotpath&&!config_.recent_use&&!config_.dynamic_lbd&&!config_.rank_lbd&&!config_.reason_bump);
    if(config_.omega_analysis){
        if(extras)analyze_impl<true,true>(conflict_clause,learnt,backtrack);
        else analyze_impl<false,true>(conflict_clause,learnt,backtrack);
    }else if(extras)analyze_impl<true>(conflict_clause,learnt,backtrack);
    else analyze_impl<false>(conflict_clause,learnt,backtrack);
}
template<bool Extras,bool Omega> void Solver::analyze_impl(int conflict_clause, std::vector<int>& learnt, int& backtrack) {
    ProfileScope profile(*this, ProfilePhase::Analysis);
    learnt.clear();
    learnt.push_back(0);

    int path_count = 0;
    int p = 0;
    int cid = conflict_clause;
    std::size_t trail_index = trail_.size();
    const int current_level=decision_level();
    const bool chronological=config_.chronological;

    do {
        if (cid < 0) throw std::logic_error("conflict analysis reached decision without resolving UIP");
        Clause& c = clauses_[static_cast<std::size_t>(cid)];
        if (c.deleted) throw std::logic_error("conflict analysis reached deleted clause");
        if (c.learnt) c.activity += clause_inc_;
        if constexpr(Extras){
        const bool modern=config_.modern_reduction!=ReductionSchedule::Fixed;
        if(c.learnt&&((config_.recent_use&&search_active_)||(modern&&c.tier==1)))c.used=true;
        if (config_.dynamic_lbd && (search_active_||modern) && c.learnt && c.lbd > 2) {
            ++level_epoch_;
            if (level_epoch_ == 0) { std::fill(level_marks_.begin(), level_marks_.end(), 0); level_epoch_ = 1; }
            int distinct = 0;
            for (std::size_t k = 0; k < c.size; ++k) {
                const auto level = static_cast<std::size_t>(levels_[static_cast<std::size_t>(var(clause_lit(c,k)))]);
                if (level == 0 || level_marks_[level] == level_epoch_) continue;
                level_marks_[level] = level_epoch_; ++distinct;
            }
            ++stats_.reuse_score_histogram[static_cast<std::size_t>(std::min(15, distinct))];
            if (distinct < c.lbd) {
                if (distinct <= 2) ++stats_.lbd_tier_crossings;
                c.lbd = distinct; ++stats_.lbd_improvements;
                if(modern){const auto tier=static_cast<std::uint8_t>(distinct<=2?0:distinct<=6?1:2);if(tier<c.tier){c.tier=tier;c.used=tier==1;++stats_.tier_promotions;}}
            }
        } else if (config_.rank_lbd && search_active_ && c.learnt && p != 0 && c.lbd > 1) {
            // A conflicting clause has no singled-out implied variable. Update
            // only actual reasons, with the same antecedent convention as birth.
            const int score = compute_antecedent_lbd(c, var(p));
            ++stats_.reuse_score_histogram[static_cast<std::size_t>(std::min(15, score))];
            if (score < c.lbd) { c.lbd = score; ++stats_.lbd_improvements; }
        }
        }

        if constexpr(Omega){
            const int pivot=var(p);
            const int* const row=literal_arena_.data()+c.offset;
            for(std::size_t i=0;i<c.size;++i){
                const int q=row[i],v=var(q);
                const auto vi=static_cast<std::size_t>(v);
                if(v==pivot||analyze_seen_[vi])continue;
                const int level=levels_[vi];
                if(!level)continue;
                analyze_seen_[vi]=1;
                bump_variable(v);
                if(level==current_level)++path_count;
                else learnt.push_back(q);
            }
            std::size_t vi=0;
            do {
                if(!trail_index)throw std::logic_error("conflict analysis trail underflow");
                p=trail_[--trail_index];vi=static_cast<std::size_t>(var(p));
            }while(!analyze_seen_[vi]||(chronological&&levels_[vi]!=current_level));
            analyze_seen_[vi]=0;--path_count;cid=reasons_[vi];
        }else{
            for (std::size_t i = 0; i < static_cast<std::size_t>(c.size); ++i) {
                const int q = clause_lit(c, i);
                const int v = var(q);
                if (p != 0 && v == var(p)) continue;
                if (analyze_seen_[static_cast<std::size_t>(v)] != 0 || levels_[static_cast<std::size_t>(v)] == 0) continue;
                analyze_seen_[static_cast<std::size_t>(v)] = 1;
                bump_variable(v);
                if (levels_[static_cast<std::size_t>(v)] == decision_level()) ++path_count;
                else learnt.push_back(q);
            }
            while (true) {
                if (trail_index == 0) throw std::logic_error("conflict analysis trail underflow");
                p = trail_[--trail_index];
                if (analyze_seen_[static_cast<std::size_t>(var(p))] != 0 && (!config_.chronological||levels_[static_cast<std::size_t>(var(p))]==decision_level())) break;
            }
            analyze_seen_[static_cast<std::size_t>(var(p))] = 0;
            --path_count;
            cid = reasons_[static_cast<std::size_t>(var(p))];
        }
    } while (path_count > 0);

    learnt[0] = -p;
    // path_count equals the number of marked current-level variables.
    // Every resolved pivot has already been cleared. At zero, the only
    // remaining marks belong to the unminimized lower-level learned literals.
    // Clear them before minimization can erase any of those literals.
    for (std::size_t i = 1; i < learnt.size(); ++i)
        analyze_seen_[static_cast<std::size_t>(var(learnt[i]))] = 0;
    minimize_clause(learnt);
    if constexpr(Extras)if (config_.reason_bump && search_active_) bump_reason_variables(learnt);

    backtrack = 0;
    if (learnt.size() > 1) {
        std::size_t best = 1;
        for (std::size_t i = 1; i < learnt.size(); ++i) {
            const int level = levels_[static_cast<std::size_t>(var(learnt[i]))];
            if (level > backtrack) {
                backtrack = level;
                best = i;
            }
        }
        std::swap(learnt[1], learnt[best]);
    }

}

bool Solver::clause_locked(int cid) const noexcept {
    return clauses_[static_cast<std::size_t>(cid)].reason_refs != 0;
}

void Solver::compact_clause_arena() {
    ProfileScope profile(*this, ProfilePhase::Compaction);
    if (dead_descriptors_ == 0) return;
    std::vector<int> remap(clauses_.size(), -1);
    std::vector<Clause> compact_clauses;
    std::vector<int> compact_literals;
    compact_clauses.reserve(clauses_.size() - dead_descriptors_);
    compact_literals.reserve(literal_arena_.size() - dead_literals_);
    stats_.descriptor_scans += clauses_.size();
    for (std::size_t cid = 0; cid < clauses_.size(); ++cid) {
        const Clause& c = clauses_[cid];
        if (c.deleted) continue;
        remap[cid] = static_cast<int>(compact_clauses.size());
        Clause copy = c; copy.offset = compact_literals.size();
        compact_literals.insert(compact_literals.end(), literal_arena_.begin() + static_cast<std::ptrdiff_t>(c.offset),
                                literal_arena_.begin() + static_cast<std::ptrdiff_t>(c.offset + c.size));
        compact_clauses.push_back(copy);
    }
    // Remove stale watches before IDs can be reused. Preserve live watch order.
    for (auto& list : watches_) {
        std::size_t out = 0;
        for (auto w : list) if (remap[static_cast<std::size_t>(w.clause)] >= 0) {
            w.clause = remap[static_cast<std::size_t>(w.clause)]; list[out++] = w;
        }
        list.resize(out);
    }
    for (auto& list : binary_watches_) for (auto& w : list) {
        w.clause = remap[static_cast<std::size_t>(w.clause)];
        if (w.clause < 0) throw std::logic_error("deleted binary clause during compaction");
    }
    for (int& reason : reasons_) if (reason >= 0) {
        reason = remap[static_cast<std::size_t>(reason)];
        if (reason < 0) throw std::logic_error("deleted locked reason during compaction");
    }
    for (int& cid : learnt_ids_) cid = remap[static_cast<std::size_t>(cid)];
    clauses_.swap(compact_clauses); literal_arena_.swap(compact_literals);
    dead_literals_ = 0; dead_descriptors_ = 0; ++stats_.descriptor_compactions;
}

void Solver::reduce_database() {
    ProfileScope profile(*this, ProfilePhase::Reduction);
    ++stats_.reductions;
    const bool modern=config_.modern_reduction!=ReductionSchedule::Fixed;
    const std::uint64_t db_bytes=static_cast<std::uint64_t>(clauses_.capacity())*sizeof(Clause)+
        static_cast<std::uint64_t>(literal_arena_.capacity())*sizeof(int);
    const bool pressure=modern&&config_.modern_pressure&&db_bytes>=config_.pressure_threshold;
    if(pressure)++stats_.pressure_reductions;
    std::vector<int> candidates;
    candidates.reserve(learnt_ids_.size());
    stats_.descriptor_scans += learnt_ids_.size();
    std::uint64_t protected_count = 0, protected_literals = 0, birth_count = 0;
    for (int cid : learnt_ids_) {
        Clause& c = clauses_[static_cast<std::size_t>(cid)];
        const bool critical = protected_clause(c);
        if (critical) { ++protected_count; protected_literals += c.size; }
        if (c.size <= 2 || c.birth_lbd <= 2) ++birth_count;
        bool used = config_.recent_use && search_active_ && c.used;
        if(modern&&c.tier==1){used=c.used;if(!used&&!critical){c.tier=2;++stats_.tier_demotions;}}
        c.used = false;
        if (critical || clause_locked(cid)) continue;
        if (used) { ++stats_.recent_use_kept; continue; }
        candidates.push_back(cid);
    }
    stats_.peak_protected_clauses = std::max(stats_.peak_protected_clauses, protected_count);
    stats_.peak_protected_literals = std::max(stats_.peak_protected_literals, protected_literals);
    stats_.peak_birth_protected_clauses = std::max(stats_.peak_birth_protected_clauses, birth_count);
    if(config_.x_retention) ++stats_.x_utility_reductions;
    const auto worse = [this,modern](int a, int b) {
        const Clause& ca = clauses_[static_cast<std::size_t>(a)];
        const Clause& cb = clauses_[static_cast<std::size_t>(b)];
        if(modern&&ca.activity!=cb.activity)return ca.activity<cb.activity;
        if(config_.x_retention){
            // Resolution participation per literal/LBD cost; still delete only
            // eligible unlocked clauses and retain the original proof path.
            const double ua=ca.activity/(static_cast<double>(ca.size)*(1.0+ca.lbd));
            const double ub=cb.activity/(static_cast<double>(cb.size)*(1.0+cb.lbd));
            if(ua!=ub)return ua<ub;
        }
        if (ca.lbd != cb.lbd) return ca.lbd > cb.lbd;
        if (ca.activity != cb.activity) return ca.activity < cb.activity;
        if (ca.size != cb.size) return ca.size > cb.size;
        return a < b;
    };
    const auto n=candidates.size();
    const auto count = pressure?(n/4)*3+(n%4)*3/4:n/2;
    if (config_.fast_core && count > 0) {
        const auto middle = candidates.begin() + static_cast<std::ptrdiff_t>(count);
        std::nth_element(candidates.begin(), middle, candidates.end(), worse);
        // Preserve the exact deletion set AND DRAT deletion order.
        std::sort(candidates.begin(), middle, worse);
    } else if (!config_.fast_core) {
        std::sort(candidates.begin(), candidates.end(), worse);
    }
    std::vector<int> deleted;
    for (std::size_t i = 0; i < count; ++i) {
        Clause& c = clauses_[static_cast<std::size_t>(candidates[i])];
        if (c.reason_refs != 0) throw std::logic_error("attempted deletion of locked reason");
        if (proof_enabled_) {
            deleted.clear();
            for (std::size_t k = 0; k < c.size; ++k) deleted.push_back(clause_lit(c, k));
            log_record(deleted, true);
        }
        c.deleted = true; ++dead_descriptors_; dead_literals_ += c.size;
        ++stats_.deleted_learnt_clauses;
    }
    learnt_ids_.erase(std::remove_if(learnt_ids_.begin(), learnt_ids_.end(), [this](int cid) {
        return clauses_[static_cast<std::size_t>(cid)].deleted;
    }), learnt_ids_.end());
    if (dead_descriptors_ >= 4096 && (dead_descriptors_ >= clauses_.size()/4 || dead_literals_ >= literal_arena_.size()/4)) compact_clause_arena();
    if(config_.locality&&stats_.reductions%8==0)repack_literals();
}

void Solver::flush_proof() {
    if (proof_buffer_.empty()) return;
    ProfileScope profile(*this, ProfilePhase::Proof);
    proof_.write(proof_buffer_.data(), static_cast<std::streamsize>(proof_buffer_.size()));
    if (!proof_) throw std::runtime_error("proof output write failed");
    proof_buffer_.clear();
}

void Solver::append_proof_byte(char byte) {
    if (proof_buffer_.size() >= 65536) flush_proof();
    proof_buffer_.push_back(byte); ++stats_.proof_bytes;
}

void Solver::write_binary_literal(int lit) {
    const std::uint64_t magnitude = static_cast<std::uint64_t>(lit < 0 ? -static_cast<std::int64_t>(lit) : lit);
    std::uint64_t code = 2ULL*magnitude + (lit < 0 ? 1ULL : 0ULL);
    do {
        auto byte = static_cast<unsigned char>(code & 0x7fU); code >>= 7U;
        if (code != 0) byte = static_cast<unsigned char>(byte | 0x80U);
        append_proof_byte(static_cast<char>(byte));
    } while (code != 0);
}

void Solver::log_record(const std::vector<int>& clause, bool deletion) {
    if (!proof_enabled_) return;
    ProfileScope profile(*this, ProfilePhase::Proof);
    if(config_.x_proof_byte_cap){
        if(stats_.proof_bytes>config_.x_proof_byte_cap)throw ProofBudgetExceeded{};
        const auto left=config_.x_proof_byte_cap-stats_.proof_bytes;
        if(left<2||clause.size()>(left-2)/5){
            std::uint64_t bytes=2;
            for(int lit:clause){
                std::uint64_t x=2ULL*static_cast<std::uint64_t>(lit<0?-static_cast<std::int64_t>(lit):lit)+(lit<0?1ULL:0ULL);
                do{++bytes;x>>=7U;}while(x);
            }
            if(bytes>left)throw ProofBudgetExceeded{};
        }
    }
    append_proof_byte(deletion ? 'd' : 'a');
    for (int lit : clause) write_binary_literal(lit);
    append_proof_byte('\0');
    if (proof_buffer_.size() >= 65536) flush_proof();
}
void Solver::log_clause(const std::vector<int>& clause) { log_record(clause, false); }
void Solver::log_empty() { log_record({}, false); }

std::uint64_t Solver::luby(std::uint64_t index) {
    std::uint64_t size = 1;
    std::uint64_t seq = 0;
    while (size < index + 1) {
        size = 2 * size + 1;
        ++seq;
    }
    while (size - 1 != index) {
        size = (size - 1) >> 1U;
        --seq;
        index %= size;
    }
    return 1ULL << seq;
}

SolveOutput Solver::solve(const Formula& formula, const std::optional<std::filesystem::path>& proof_path) try {
    start_time_ = std::chrono::steady_clock::now();
    if (formula.variables < 0 || formula.variables > std::numeric_limits<int>::max()/2)
        throw std::invalid_argument("invalid formula variable count");
    for (const auto& clause : formula.clauses) for (int lit : clause) {
        const auto magnitude = lit < 0 ? -static_cast<std::int64_t>(lit) : static_cast<std::int64_t>(lit);
        if (magnitude == 0 || magnitude > formula.variables)
            throw std::invalid_argument("formula literal outside variable range");
    }
    ParityResult parity;
    if(config_.parity_refutation) parity=refute_parity(formula,config_.parity_budget,[this](){return timed_out();},config_.parity_compact,config_.parity_lrat_output,config_.parity_locality,config_.parity_sliced);
    if(!parity.refuted&&config_.parity_or_collapse&&config_.parity_lrat_output&&parity.work<config_.parity_budget&&!timed_out()){
        auto reduced=refute_or_collapse(formula,config_.parity_budget-parity.work,[this](){return timed_out();});
        if(reduced.refuted){reduced.work+=parity.work;parity=std::move(reduced);}
        else{parity.work+=reduced.work;parity.collapsed_pairs=reduced.collapsed_pairs;parity.collapsed_clauses=reduced.collapsed_clauses;}
    }
    if(!parity.refuted&&config_.parity_cardinality&&config_.parity_lrat_output&&parity.work<config_.parity_budget&&!timed_out()){
        auto count=refute_cardinality(formula,config_.parity_budget-parity.work,[this](){return timed_out();},config_.parity_sparse_hall);
        if(count.refuted){count.work+=parity.work;count.collapsed_pairs=parity.collapsed_pairs;count.collapsed_clauses=parity.collapsed_clauses;parity=std::move(count);}
        else{parity.work+=count.work;parity.cardinality_rows=count.cardinality_rows;parity.cardinality_columns=count.cardinality_columns;parity.cardinality_kind=count.cardinality_kind;}
    }
    if(parity.refuted){
        if(proof_.is_open())proof_.close();
        proof_.clear();proof_enabled_=false;
        const auto pre_end=config_.profile_core?std::chrono::steady_clock::now():start_time_;
        reset(formula.variables);
        if(config_.profile_core){
            profile_last_=pre_end;
            stats_.profile_ns[static_cast<std::size_t>(ProfilePhase::Preprocessing)]=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(pre_end-start_time_).count());
        }
        stats_.parity_work=parity.work;stats_.parity_equations=parity.equations;
        stats_.parity_dependency_rows=parity.dependency_rows;stats_.parity_collapsed_pairs=parity.collapsed_pairs;stats_.parity_collapsed_clauses=parity.collapsed_clauses;stats_.parity_extensions=parity.extensions;
        stats_.parity_refuted=1;stats_.parity_proof_clauses=parity.proof.size();stats_.parity_deletions=parity.deletions.size();stats_.parity_pruned_records=parity.pruned_records;
        stats_.cardinality_rows=parity.cardinality_rows;stats_.cardinality_columns=parity.cardinality_columns;stats_.cardinality_kind=parity.cardinality_kind;
        stats_.parity_attempted_records=parity.attempted_records;stats_.parity_attempted_literals=parity.attempted_literals;
        if(proof_path&&config_.parity_lrat_output){
            // Decimal LRAT writer: conservative bound includes IDs, signs,
            // separators, hints and deletions. Never start an oversized proof.
            if(config_.x_proof_byte_cap){
                std::uint64_t left=config_.x_proof_byte_cap;
                const auto charge=[&](std::uint64_t n){if(n>left/32)throw ProofBudgetExceeded{};left-=32*n;};
                for(std::size_t i=0;i<parity.proof.size();++i){
                    charge(4);charge(parity.proof[i].size());charge(parity.hints[i].size());
                }
                for(const auto& d:parity.deletions){(void)d;charge(5);}
            }
            ProfileScope proof_phase(*this,ProfilePhase::Proof);
            stats_.proof_bytes=write_parity_lrat(parity,formula.clauses.size(),*proof_path);
            stats_.proof_is_lrat=true;
        }else if(proof_path){
            proof_.open(*proof_path,std::ios::out|std::ios::trunc|std::ios::binary);
            if(!proof_)throw std::runtime_error("cannot open parity proof output");
            proof_enabled_=true;
            std::size_t next_delete=0;
            for(std::size_t i=0;i<parity.proof.size();++i){
                log_clause(parity.proof[i]);
                while(next_delete<parity.deletions.size()&&parity.deletions[next_delete].first==i){
                    log_record(parity.proof[parity.deletions[next_delete].second],true);++next_delete;
                }
            }
            if(next_delete!=parity.deletions.size())throw std::logic_error("parity deletion schedule mismatch");
            flush_proof();proof_.flush();
            if(!proof_)throw std::runtime_error("parity proof flush failed");
            proof_.close();if(proof_.fail())throw std::runtime_error("parity proof close failed");
            proof_enabled_=false;
        }
        profile_switch(ProfilePhase::Other);
        stats_.solve_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start_time_).count();
        return SolveOutput{SolveResult::Unsat,{},stats_};
    }
    // Factor before the main CDCL engine is reset, so all extension variables
    // are represented in watches, heaps, and assignment vectors from startup.
    // Buffer RAT additions until the proof stream has been initialized.
    BvaResult factored;
    std::vector<std::vector<int>> bva_additions;
    if (config_.experimental_bva) {
        factored = factor_bounded_bva(formula, config_.bva_budget, config_.bva_max_variables,
            [&bva_additions](const std::vector<int>& clause) { bva_additions.push_back(clause); },
            [this]() { return timed_out(); }, config_.bva_multicenter);
    }
    const Formula& bva_input = factored.applied ? factored.formula : formula;
    if (proof_.is_open()) proof_.close();
    proof_.clear(); proof_enabled_ = false;
    const auto pre_end=config_.profile_core?std::chrono::steady_clock::now():start_time_;
    reset(bva_input.variables);
    if(config_.profile_core){
        profile_last_=pre_end;
        stats_.profile_ns[static_cast<std::size_t>(ProfilePhase::Preprocessing)]=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(pre_end-start_time_).count());
    }
    stats_.parity_work=parity.work;stats_.parity_equations=parity.equations;
    stats_.parity_dependency_rows=parity.dependency_rows;stats_.parity_collapsed_pairs=parity.collapsed_pairs;stats_.parity_collapsed_clauses=parity.collapsed_clauses;
    stats_.cardinality_rows=parity.cardinality_rows;stats_.cardinality_columns=parity.cardinality_columns;stats_.cardinality_kind=parity.cardinality_kind;
        stats_.parity_attempted_records=parity.attempted_records;stats_.parity_attempted_literals=parity.attempted_literals;
    stats_.parity_abort_reason=parity.abort_reason;
    stats_.bva_work = factored.work;
    stats_.bva_variables_added = factored.variables_added;
    stats_.bva_clauses_removed = factored.clauses_removed;
    stats_.bva_literals_saved = factored.literals_saved;

    if (proof_path) {
        proof_.open(*proof_path, std::ios::out | std::ios::trunc | std::ios::binary);
        if (!proof_) throw std::runtime_error("cannot open proof output: " + proof_path->string());
        proof_enabled_ = true;
    } else {
        proof_enabled_ = false;
    }
    for (const auto& addition : bva_additions) log_clause(addition);
    CongruenceResult congruent;
    SimplifyResult simplified;
    SimplifyResult eliminated;
    std::vector<Elimination> inprocess_extension;
    StrengthenResult strengthened;
    std::vector<double> initial_activity;
    const Formula* input = &bva_input;
    {
    ProfileScope preprocessing_phase(*this,ProfilePhase::Preprocessing);
    if (config_.congruence) {
        congruent = simplify_congruence(*input, config_.congruence_budget,
            [this](const std::vector<int>& clause) { log_clause(clause); },
            [this]() { return timed_out(); });
        stats_.congruence_equivalences = congruent.equivalences;
        stats_.congruence_and_gates = congruent.and_gates;
        stats_.congruence_work = congruent.work;
        stats_.congruence_rounds = congruent.rounds;
        if (congruent.applied) {
            input = &congruent.formula;
            for (int v = 1; v <= nvars_; ++v)
                if (var(congruent.representatives[static_cast<std::size_t>(v)]) != v) decision_enabled_[static_cast<std::size_t>(v)] = 0;
        }
    }
    configure_quotient_reach();
    if (config_.short_ssr || config_.implication_strengthen) {
        strengthened = strengthen_short(*input, config_.short_ssr, config_.implication_strengthen,
            config_.strengthen_budget, [this](const std::vector<int>& clause) { log_clause(clause); },
            [this]() { return timed_out(); });
        stats_.strengthen_work = strengthened.work;
        stats_.ssr_removed = strengthened.ssr_removed;
        stats_.implication_removed = strengthened.implication_removed;
        stats_.binary_failed_units = strengthened.failed_units;
        if (strengthened.applied) {
            if (config_.strengthen_keep_activity) {
                // Isolate stronger implications from changed occurrence-based
                // starting priorities. Match add_clause's dedup/tautology rules.
                initial_activity.assign(static_cast<std::size_t>(nvars_ + 1), 0.0);
                for (auto c : input->clauses) {
                    std::sort(c.begin(), c.end());
                    c.erase(std::unique(c.begin(), c.end()), c.end());
                    bool tautology = false;
                    for (int lit : c) if (std::binary_search(c.begin(), c.end(), -lit)) { tautology = true; break; }
                    if (!tautology) for (int lit : c) initial_activity[static_cast<std::size_t>(var(lit))] += 1.0;
                }
            }
            input = &strengthened.formula;
        }
    }
    if (config_.bounded_eliminate) {
        const auto begin=std::chrono::steady_clock::now();
        const double seconds=config_.time_limit_seconds>0?std::min(2.0,config_.time_limit_seconds*0.05):0.0;
        eliminated = eliminate_bounded(*input, config_.eliminate_budget,
            [this](const std::vector<int>& c){log_clause(c);},
            [this,begin,seconds](){return timed_out()||(config_.modern_preprocess&&seconds>0&&
                std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()>=seconds);},
            config_.modern_preprocess,config_.preprocessing_workspace);
        stats_.preprocess_workspace=eliminated.workspace_estimate;
        stats_.preprocess_ssr=eliminated.ssr_removed;
        stats_.subsumed_clauses+=eliminated.subsumed;
        if (eliminated.applied) {
            input = &eliminated.formula;
            stats_.eliminated_variables = eliminated.eliminations.size();
            stats_.elimination_work = eliminated.elimination_work;
            stats_.elimination_attempts = eliminated.elimination_attempts;
            stats_.tautological_resolvents = eliminated.tautological_resolvents;
            for (const auto& e : eliminated.eliminations) decision_enabled_[static_cast<std::size_t>(e.variable)] = 0;
        }
    }
    if (config_.simplify) {
        simplified = simplify_formula(*input, config_.simplify_budget,
            [this](const std::vector<int>& clause) { log_clause(clause); },
            [this]() { return timed_out(); });
        if (simplified.applied) {
            input = &simplified.formula;
            stats_.simplified_literals = simplified.removed_literals;
            stats_.eliminated_variables += simplified.eliminations.size();
            stats_.subsumed_clauses += simplified.subsumed;
            stats_.probed_units = simplified.probed_units;
            stats_.vivified_clauses = simplified.vivified;
            for (const auto& e : simplified.eliminations) decision_enabled_[static_cast<std::size_t>(e.variable)] = 0;
        }
    }
    }
    std::size_t initial_literals = 0;
    for (const auto& clause : input->clauses) {
        if (clause.size() > std::numeric_limits<std::size_t>::max() - initial_literals) {
            throw std::length_error("formula literal count overflow");
        }
        initial_literals += clause.size();
    }
    {
        ProfileScope allocation_phase(*this,ProfilePhase::Allocation);
        literal_arena_.reserve(initial_literals + initial_literals / 4 + 1024);
        clauses_.reserve(input->clauses.size() + 1024);
    }

    for (const auto& clause : input->clauses) {
        const int cid = add_clause(clause, false);
        if (cid >= 0 && initial_activity.empty()) {
            const Clause& stored = clauses_[static_cast<std::size_t>(cid)];
            for (std::size_t i = 0; i < static_cast<std::size_t>(stored.size); ++i) {
                const int v = var(clause_lit(stored, i));
                activity_[static_cast<std::size_t>(v)] += 1.0;
            }
        }
        if (root_unsat_) break;
    }

    if (!initial_activity.empty()) activity_.swap(initial_activity);
    order_heap_.reset(activity_, heap_rank_);
    for (int v = 1; v <= nvars_; ++v) {
        if (decision_enabled_[static_cast<std::size_t>(v)] != 0) order_heap_.ensure(v);
    }

    profile_switch(ProfilePhase::Other);
    SolveOutput output;
    bool original_walk_model=false;
    if (root_unsat_) {
        log_empty();
        output.result = SolveResult::Unsat;
    } else {
        int conflict = propagate();
        if (conflict == -1 && config_.root_probe && config_.probe_start == 0)
            conflict = probe_database(config_.probe_budget);
        if(conflict==-1&&config_.split_probe&&config_.split_probe_start==0&&config_.split_probe_budget)
            conflict=split_probe_database(config_.split_probe_budget);
        if (conflict == -1 && config_.watched_vivify) conflict = vivify_database(config_.vivify_budget);
        if (conflict == -2) {
            output.result = SolveResult::Unknown;
        } else if (conflict >= 0) {
            log_empty();
            output.result = SolveResult::Unsat;
        } else {
            std::vector<int> learnt;
            learnt.reserve(64);
            std::uint64_t walk_poll=0;
            std::optional<PersistentWalk> x_walk;
            std::uint64_t x_next_walk=std::min<std::uint64_t>(8192,config_.walk_start_conflicts), x_revision=0;
            std::uint64_t x_next_walk_decisions=std::numeric_limits<std::uint64_t>::max();
            double x_walk_seconds=0.0;
            const double x_time_cap=config_.time_limit_seconds>0?std::min(12.0,0.20*config_.time_limit_seconds):12.0;
            if(config_.x_cooperate && config_.local_walk && config_.walk_budget){
                ProfileScope lane(*this,ProfilePhase::LocalSearch);
                x_walk.emplace(formula,config_.seed);
            }
            std::uint64_t next_split=config_.split_probe_start?config_.split_probe_start:200000;

            while (true) {
                if (timed_out()) {
                    output.result = SolveResult::Unknown;
                    break;
                }

                if(x_walk && !x_walk->finished() && stats_.walk_attempts<8 &&
                   (stats_.conflicts>=x_next_walk || (config_.x_walk_decision_gap && stats_.walk_attempts && stats_.decisions>=x_next_walk_decisions)) &&
                   x_walk_seconds<x_time_cap && x_walk->work()<config_.walk_budget){
                    if(stats_.conflicts<x_next_walk)++stats_.x_decision_triggers;
                    ProfileScope lane(*this,ProfilePhase::LocalSearch);
                    const auto now=std::chrono::steady_clock::now();
                    const auto remaining=config_.walk_budget-x_walk->work();
                    const auto burst=std::min(remaining,std::max<std::uint64_t>(1,config_.walk_budget/8));
                    const auto cap=x_walk->work()+burst;
                    const auto deadline=now+std::chrono::duration<double>(std::min(x_time_cap-x_walk_seconds,x_time_cap/8));
                    const auto stop=[this,deadline](){return timed_out()||std::chrono::steady_clock::now()>=deadline;};
                    ++stats_.walk_attempts;stats_.walk_trigger_kind=4;stats_.walk_trigger_conflicts=stats_.conflicts;
                    // Reserve a small part of this burst for a possible phase handoff.
                    const auto reserve=std::min<std::uint64_t>(burst/8,static_cast<std::uint64_t>(formula.variables)+1);
                    auto walk=x_walk->advance(saved_phase_,cap-reserve,stop);
                    if(!walk.found && !stop() && x_walk->revision()>x_revision && walk.best_unsat<=walk.initial_unsat/2 && x_walk->charge_feedback(cap)){
                        // Both arms consume the same charged handoff and revision.
                        // Only the writes to CDCL saved phases differ.
                        if(!config_.x_no_feedback){
                            const auto& hint=x_walk->hint();
                            const auto end=std::min(hint.size(),saved_phase_.size());
                            for(std::size_t v=1;v<end;++v)if(decision_enabled_[v] && saved_phase_[v]!=hint[v]){saved_phase_[v]=hint[v];++stats_.x_feedback_variables;}
                            ++stats_.x_feedback;
                        }
                        if(config_.rephase)walker_phase_=x_walk->hint();
                        x_revision=x_walk->revision();
                    }
                    stats_.walk_work=x_walk->work();stats_.walk_flips=walk.flips;
                    stats_.walk_initial_unsat=walk.initial_unsat;stats_.walk_best_unsat=walk.best_unsat;
                    x_walk_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-now).count();
                    const auto spacing=32768ULL;const auto limit=std::numeric_limits<std::uint64_t>::max();
                    x_next_walk=stats_.conflicts>limit-spacing?limit:stats_.conflicts+spacing;
                    if(config_.x_walk_decision_gap){
                        const auto gap=config_.x_walk_decision_gap;
                        x_next_walk_decisions=gap>limit-stats_.decisions?limit:stats_.decisions+gap;
                    }
                    if(walk.found){stats_.walk_found=1;original_walk_model=true;output.result=SolveResult::Sat;output.model=std::move(walk.model);break;}
                }
                if(!config_.x_cooperate&&config_.local_walk&&config_.walk_budget&&!stats_.walk_attempts&&
                   (config_.walk_tick_trigger?stats_.walk_search_ticks>=config_.walk_start_ticks:
                    (stats_.conflicts>=config_.walk_start_conflicts||(walk_poll++&1023U)==0))){
                    const auto now=std::chrono::steady_clock::now();
                    const double elapsed=std::chrono::duration<double>(now-start_time_).count();
                    if(config_.walk_tick_trigger||stats_.conflicts>=config_.walk_start_conflicts||
                       (config_.time_limit_seconds>0&&elapsed>=0.75*config_.time_limit_seconds)){
                        ProfileScope lane(*this,ProfilePhase::LocalSearch);
                        ++stats_.walk_attempts;
                        stats_.walk_trigger_conflicts=stats_.conflicts;
                        stats_.walk_trigger_kind=config_.walk_tick_trigger?3U:(stats_.conflicts>=config_.walk_start_conflicts?1U:2U);
                        const double slice=config_.time_limit_seconds>0?
                            std::min(12.0,0.20*config_.time_limit_seconds):12.0;
                        const auto deadline=now+std::chrono::duration<double>(slice);
                        const auto stop=[this,deadline](){return timed_out()||std::chrono::steady_clock::now()>=deadline;};
                        LocalWalkResult walk;
                        if(!config_.walk_reduced||!inprocess_extension.empty()){
                            // Original v22 local search unchanged.
                            walk=walk_model(formula,saved_phase_,config_.seed,config_.walk_budget,stop);
                        }else{
                            const auto walk_deadline=now+std::chrono::duration<double>(0.9*slice);
                            walk=reduced_walk(formula,simplified,eliminated,congruent,stop,
                                [this,walk_deadline](){return timed_out()||std::chrono::steady_clock::now()>=walk_deadline;});
                        }
                        stats_.walk_work=walk.work;stats_.walk_flips=walk.flips;
                        stats_.walk_initial_unsat=walk.initial_unsat;stats_.walk_best_unsat=walk.best_unsat;
                        stats_.walk_fixed=walk.fixed;
                        if(walk.found){
                            stats_.walk_found=1;original_walk_model=true;
                            output.result=SolveResult::Sat;output.model=std::move(walk.model);break;
                        }
                    }
                }
                if (!search_active_) maybe_activate_search();

                conflict = propagate();
                if (conflict == -2) {
                    output.result = SolveResult::Unknown;
                    break;
                }

                if (conflict >= 0) {
                    ++stats_.conflicts;
                    ++conflicts_since_restart_;
                    if(config_.chronological){const int level=conflict_level(conflict);if(level<decision_level())cancel_until(level);}
                    if(config_.rephase)remember_phase();
                    if (decision_level() == 0) {
                        log_empty();
                        output.result = SolveResult::Unsat;
                        break;
                    }

                    int backtrack = 0;
                    if (!search_active_) maybe_activate_search();
                    analyze(conflict, learnt, backtrack);
                    const int lbd = compute_lbd(learnt);
                    if(config_.x_restarts||config_.x_branch){
                        x_search_.observe(lbd,trail_.size());
                        if(x_search_.stable())++stats_.x_stable_conflicts;
                    }
                    ++stats_.birth_lbd_histogram[static_cast<std::size_t>(std::min(15, lbd))];
                    log_clause(learnt);
                    if(config_.learned_callback)config_.learned_callback(learnt);
                    if(config_.chronological&&decision_level()-backtrack>config_.chronological_gap){
                        backtrack=decision_level()-1;++stats_.chrono_backtracks;
                    }
                    cancel_until(backtrack);
                    const int learnt_id = add_clause(learnt, true, lbd, true);
                    if (learnt_id < 0 || learnt_id >= static_cast<int>(clauses_.size())) {
                        throw std::logic_error("invalid learnt clause insertion");
                    }
                    ++stats_.learnt_clauses;
                    Clause& stored = clauses_[static_cast<std::size_t>(learnt_id)];
                    if (!enqueue(clause_lit(stored, 0), learnt_id)) {
                        throw std::logic_error("asserting learnt clause did not assert");
                    }
                    decay_activities();
                    if (config_.target_phases && search_active_ && stats_.conflicts >= next_target_reset_) {
                        target_depth_ = 0; ++stats_.target_resets;
                        const auto limit = std::numeric_limits<std::uint64_t>::max();
                        const auto increment = std::max<std::uint64_t>(1, target_window_ / 2);
                        target_window_ = increment > limit - target_window_ ? limit : target_window_ + increment;
                        next_target_reset_ = target_window_ > limit - stats_.conflicts ? limit : stats_.conflicts + target_window_;
                    }

                    if(config_.modern_reduction!=ReductionSchedule::Fixed){if(stats_.conflicts>=next_reduce_)advance_reduction();}
                    else if (stats_.conflicts % static_cast<std::uint64_t>(config_.reduce_interval) == 0U) reduce_database();
                    if (config_.x_restarts ? x_search_.restart_due(conflicts_since_restart_,next_restart_) : conflicts_since_restart_ >= next_restart_) {
                        const bool root_needed=(config_.split_probe&&config_.split_probe_budget&&stats_.conflicts>=next_split&&stats_.split_probe_rounds<4)||
                            (config_.root_probe&&stats_.conflicts>=next_probe_)||
                            (config_.watched_vivify&&stats_.conflicts>=next_vivify_)||
                            (config_.rephase&&stats_.conflicts>=next_rephase_)||
                            (config_.modern_inprocess&&stats_.conflicts>=next_inprocess_);
                        const int retained=config_.trail_reuse&&!root_needed?restart_level():0;
                        if(retained>0){++stats_.trail_reused_restarts;stats_.trail_reused_levels+=static_cast<std::uint64_t>(retained);}
                        cancel_until(retained);
                        if(config_.vmtf)vmtf_cursor_=vmtf_head_;
                        ++stats_.restarts;
                        if((config_.x_restarts||config_.x_branch)&&x_search_.restarted())++stats_.x_mode_switches;
                        ++restart_index_;
                        conflicts_since_restart_ = 0;
                        next_restart_ = static_cast<std::uint64_t>(config_.restart_base) * luby(restart_index_);
                        if(config_.rephase&&stats_.conflicts>=next_rephase_)apply_rephase();
                        if(config_.modern_inprocess&&stats_.conflicts>=next_inprocess_){
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto gap=std::min<std::uint64_t>(1000000,config_.inprocess_interval)*std::min<std::uint64_t>(8,2+stats_.inprocess_rounds);
                            next_inprocess_=gap>max-stats_.conflicts?max:stats_.conflicts+gap;
                            conflict=root_inprocess(inprocess_extension);
                            if(conflict==-2){output.result=SolveResult::Unknown;break;}
                            if(conflict>=0){log_empty();output.result=SolveResult::Unsat;break;}
                        }
                        if(config_.split_probe&&config_.split_probe_budget&&stats_.conflicts>=next_split&&stats_.split_probe_rounds<4){
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto step=std::max<std::uint64_t>(1,next_split);
                            next_split=step>max-stats_.conflicts?max:stats_.conflicts+step;
                            const auto before=stats_.split_probe_units+stats_.split_probe_binaries;
                            conflict=split_probe_database(config_.split_probe_budget);
                            if(config_.x_inprocess && stats_.split_probe_units+stats_.split_probe_binaries==before){
                                const auto gap=next_split-stats_.conflicts;
                                next_split=gap>max-next_split?max:next_split+gap;
                                ++stats_.x_probe_backoffs;
                            }
                            if(conflict==-2){output.result=SolveResult::Unknown;break;}
                            if(conflict>=0){log_empty();output.result=SolveResult::Unsat;break;}
                        }
                        if (config_.root_probe && stats_.conflicts >= next_probe_) {
                            const auto limit = std::numeric_limits<std::uint64_t>::max();
                            const auto increment = std::max<std::uint64_t>(1, next_probe_);
                            next_probe_ = increment > limit - stats_.conflicts ? limit : stats_.conflicts + increment;
                            conflict = probe_database(config_.probe_budget);
                            if (conflict == -2) { output.result = SolveResult::Unknown; break; }
                            if (conflict >= 0) { log_empty(); output.result = SolveResult::Unsat; break; }
                        }
                        if (config_.watched_vivify && stats_.conflicts >= next_vivify_) {
                            next_vivify_ *= 2;
                            conflict = propagate();
                            if (conflict == -1) conflict = vivify_database(config_.vivify_budget / 16);
                            if (conflict == -2) { output.result = SolveResult::Unknown; break; }
                            if (conflict >= 0) { log_empty(); output.result = SolveResult::Unsat; break; }
                        }
                    }
                    continue;
                }

                if (config_.target_phases && search_active_) capture_target();
                const int decision = pick_branch_lit();
                if (decision == 0) {
                    output.result = SolveResult::Sat;
                    output.model.reserve(static_cast<std::size_t>(nvars_));
                    for (int v = 1; v <= nvars_; ++v) {
                        const auto a = assigns_[static_cast<std::size_t>(v)];
                        output.model.push_back(a == 1 ? v : -v);
                    }
                    break;
                }

                ++stats_.decisions;
                trail_lim_.push_back(trail_.size());
                if (!enqueue(decision, -1)) throw std::logic_error("decision assignment conflict");
            }
        }
    }

    profile_switch(ProfilePhase::Finalization);
    if(output.result==SolveResult::Sat&&!original_walk_model&&!inprocess_extension.empty())extend_model(output.model,inprocess_extension);
    if (output.result == SolveResult::Sat && !original_walk_model && simplified.applied) extend_model(output.model, simplified.eliminations);
    if (output.result == SolveResult::Sat && !original_walk_model && eliminated.applied) extend_model(output.model, eliminated.eliminations);
    if (output.result == SolveResult::Sat && !original_walk_model && congruent.applied) restore_equivalent_model(output.model, congruent.representatives);
    if (output.result == SolveResult::Sat && !original_walk_model && factored.applied) {
        // Extension variables are existential witnesses, not DIMACS inputs.
        // The full internal assignment satisfies the factored formula; its
        // original-variable projection must satisfy the caller's formula.
        output.model.resize(static_cast<std::size_t>(formula.variables));
    }
    if (proof_enabled_) {
        flush_proof(); proof_.flush();
        if (!proof_) throw std::runtime_error("proof output flush failed");
        proof_.close();
        if (proof_.fail()) throw std::runtime_error("proof output close failed");
        proof_enabled_ = false;
    }
    stats_.clause_descriptors = clauses_.size();
    stats_.live_clauses = clauses_.size() - dead_descriptors_;
    profile_switch(ProfilePhase::Other);
    stats_.solve_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time_).count();
    output.stats = stats_;
    return output;
} catch(const ProofBudgetExceeded&){
    if(proof_enabled_){
        flush_proof();proof_.flush();
        if(!proof_)throw std::runtime_error("proof budget flush failed");
        proof_.close();if(proof_.fail())throw std::runtime_error("proof budget close failed");
        proof_enabled_=false;
    }
    stats_.proof_budget_stop=1;stats_.solve_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start_time_).count();
    return SolveOutput{SolveResult::Unknown,{},stats_};
}

} // namespace satsolv

