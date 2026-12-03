#include "satsolv/solver.hpp"
#include "satsolv/bva.hpp"
#include "satsolv/parity.hpp"
#include "satsolv/local_walk.hpp"
#include "satsolv/learned_factor.hpp"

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
    analyze_touched_.clear();
    analyze_touched_.reserve(256);
    level_marks_.assign(static_cast<std::size_t>(variables + 1), 0);
    level_epoch_ = 0;
    literal_marks_.assign(static_cast<std::size_t>(2 * variables), 0);
    literal_epoch_ = 0;
    minimize_scratch_.clear();
    minimize_scratch_.reserve(64);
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
        order_heap_.update(v, config_.fast_core);
    }
}

int Solver::add_clause(const std::vector<int>& input, bool learnt, int lbd) {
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

    const int cid = static_cast<int>(clauses_.size());
    Clause clause;
    clause.offset = literal_arena_.size();
    clause.size = static_cast<std::uint32_t>(source->size());
    clause.scan_cursor = 2;
    clause.learnt = learnt;
    clause.birth_lbd = lbd;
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
        binary_watches_[static_cast<std::size_t>(lit_index(first))].push_back(BinaryWatcher{cid, second});
        binary_watches_[static_cast<std::size_t>(lit_index(second))].push_back(BinaryWatcher{cid, first});
        return cid;
    }

    watches_[static_cast<std::size_t>(lit_index(first))].push_back(Watcher{cid, second});
    watches_[static_cast<std::size_t>(lit_index(second))].push_back(Watcher{cid, first});
    return cid;
}

bool Solver::enqueue(int lit, int reason) {
    const int current = value_lit(lit);
    if (current == 1) return true;
    if (current == 0) return false;
    enqueue_unassigned(lit, reason);
    return true;
}

void Solver::enqueue_unassigned(int lit, int reason) {
    const int v = var(lit);
    assert(assigns_[static_cast<std::size_t>(v)] < 0);
    if (reason >= 0) {
        Clause& c = clauses_[static_cast<std::size_t>(reason)];
        if (c.deleted) throw std::logic_error("deleted clause used as assignment reason");
        ++c.reason_refs;
    }

    assigns_[static_cast<std::size_t>(v)] = static_cast<std::int8_t>(lit > 0 ? 1 : 0);
    if (config_.literal_cache) {
        literal_values_[static_cast<std::size_t>(lit_index(lit))] = 1;
        literal_values_[static_cast<std::size_t>(lit_index(-lit))] = 0;
    }
    levels_[static_cast<std::size_t>(v)] = decision_level();
    reasons_[static_cast<std::size_t>(v)] = reason;
    saved_phase_[static_cast<std::size_t>(v)] = assigns_[static_cast<std::size_t>(v)];
    trail_.push_back(lit);
    stats_.max_trail = std::max(stats_.max_trail, trail_.size());
}

int Solver::propagate() {
    if (config_.literal_cache) return propagate_impl<false, true, true>();
    if (config_.fast_bcp) return propagate_impl<false, true, false>();
    return propagate_impl<false>();
}

int Solver::propagate_budgeted() {
    if (config_.literal_cache) return propagate_impl<true, true, true>();
    if (config_.fast_bcp) return propagate_impl<true, true, false>();
    return propagate_impl<true>();
}

template<bool Vivifying, bool Fast, bool Cached> int Solver::propagate_impl() {
    ProfileScope profile(*this, ProfilePhase::Propagation);
    const auto read_value = [this](int lit) noexcept -> int {
        if constexpr (Cached) return literal_values_[static_cast<std::size_t>(lit_index(lit))];
        else return value_lit(lit);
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
    // Deterministic BCP-work proxy, not a hardware cache-miss counter.
    // Charge only normal propagation, before the one-shot rescue.
    const bool account_ticks=(config_.walk_tick_trigger||config_.walk_adaptive)&&config_.local_walk&&config_.walk_budget&&(!stats_.walk_attempts||(config_.walk_adaptive&&stats_.walk_attempts<4&&stats_.walk_work<config_.walk_budget));
    const auto tick=[&](){
        if constexpr (!Vivifying){
            if(account_ticks&&stats_.walk_search_ticks!=std::numeric_limits<std::uint64_t>::max())++stats_.walk_search_ticks;
        }
    };
    while (qhead_ < trail_.size()) {
        tick();
        if constexpr (Vivifying) { if (!charge()) return -3; }
        const int p = trail_[qhead_++];
        ++stats_.propagations;
        const std::size_t false_index = static_cast<std::size_t>(lit_index(-p));

        const auto& binary = binary_watches_[false_index];
        for (const BinaryWatcher& watcher : binary) {
            tick();
            if constexpr (Vivifying) { if (!charge()) return -3; }
            // Binary clauses are never reduced; the watcher is the implication.
            const int value = read_value(watcher.implied);
            if (value == 0) return watcher.clause;
            if (value < 0) {
                if constexpr (Fast) enqueue_unassigned(watcher.implied, watcher.clause);
                else if (!enqueue(watcher.implied, watcher.clause)) return watcher.clause;
            }
        }

        auto& ws = watches_[false_index];
        std::size_t i = 0;
        while (i < ws.size()) {
            tick();
            if constexpr (Vivifying) {
                if (!charge()) return -3;
                if (ws[i].clause == vivify_ignored_) { ++i; continue; }
            }
            if (config_.telemetry) ++stats_.watch_visits;
            if (read_value(ws[i].blocker) == 1) {
                if (config_.telemetry) ++stats_.blocker_hits;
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

            int false_slot = -1;
            if (clause_lit(c, 0) == -p) false_slot = 0;
            else if (clause_lit(c, 1) == -p) false_slot = 1;
            else {
                ws[i] = ws.back();
                ws.pop_back();
                continue;
            }

            const int other_slot = 1 - false_slot;
            const int other_lit = clause_lit(c, static_cast<std::size_t>(other_slot));
            ws[i].blocker = other_lit;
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
                    tick();
                    if constexpr (Vivifying) { if (!charge()) { exhausted = true; return; } }
                    const int candidate = clause_lit(c, k);
                    if (read_value(candidate) == 0) continue;

                    std::swap(clause_lit(c, static_cast<std::size_t>(false_slot)), clause_lit(c, k));
                    c.scan_cursor = static_cast<std::uint32_t>(k + 1 < static_cast<std::size_t>(c.size) ? k + 1 : 2);
                    const int new_watch = clause_lit(c, static_cast<std::size_t>(false_slot));
                    const Watcher moved_watcher{cid, other_lit};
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
                enqueue_unassigned(other_lit, cid);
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
    for (int v : candidates) order_heap_.update(v, config_.fast_core);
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
                        if (edge.implied == implied) { present = true; break; }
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
    for(int v:candidates)order_heap_.update(v,config_.fast_core);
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
        const double activity = old.activity;
        if (old.reason_refs != 0) throw std::logic_error("vivification removed a locked reason");
        log_record(original, true);
        old.deleted = true; ++dead_descriptors_; dead_literals_ += old.size;
        ++stats_.vivified_clauses;
        stats_.vivify_removed += original.size() - shortened.size();
        const int replacement = add_clause(shortened, learnt, birth_lbd);
        clauses_[static_cast<std::size_t>(replacement)].lbd = lbd;
        clauses_[static_cast<std::size_t>(replacement)].used = used;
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

// Root-only, no live reason deletion. Introduce a fresh definitional
// variable, log its RAT definition, then RUP shorten the selected parents.
int Solver::factor_learned_database(std::uint64_t budget){
    ProfileScope profile(*this,ProfilePhase::Inprocessing);
    if(decision_level()!=0)throw std::logic_error("learned factor requires root");
    if(!budget||nvars_>=200000||clauses_.size()>1000000||timed_out())return timed_out()?-2:-1;
    int conflict=propagate();if(conflict!=-1)return conflict;
    ++stats_.learned_factor_rounds;
    std::uint64_t left=budget;
    auto take=[&](std::uint64_t n){
        if(n>left)return false;
        left-=n;stats_.learned_factor_work+=n;return !timed_out();
    };
    std::vector<int> ids;
    std::vector<std::vector<int>> rows;
    std::size_t visited=0;
    for(auto it=learnt_ids_.rbegin();it!=learnt_ids_.rend()&&rows.size()<4096&&visited<8192;++it,++visited){
        if(!take(1))return timed_out()?-2:-1;
        const int id=*it;const auto& c=clauses_[static_cast<std::size_t>(id)];
        if(c.deleted||c.reason_refs||c.size<4||c.size>16)continue;
        if(!take(c.size))return timed_out()?-2:-1;
        std::vector<int> row;bool eligible=true;
        for(std::size_t i=0;i<c.size;++i){
            const int l=clause_lit(c,i);
            if(value_lit(l)>=0||!decision_enabled_[static_cast<std::size_t>(var(l))]){eligible=false;break;}
            row.push_back(l);
        }
        if(eligible){ids.push_back(id);rows.push_back(std::move(row));}
    }
    auto plan=plan_learned_factor(nvars_,rows,left,[this](){return timed_out();});
    left-=plan.work;stats_.learned_factor_work+=plan.work;
    if(!plan.fresh)return timed_out()?-2:-1;
    // Charge array/heap rebuilding and a conservative per-row commit cost.
    if(!take(static_cast<std::uint64_t>(nvars_)*4+1024))return timed_out()?-2:-1;
    if(plan.fresh!=nvars_+1)throw std::logic_error("nonfresh learned factor");
    // All vectors indexed by variable/literal or decision level must grow.
    // Heap points at vector objects, but its positions array needs rebuilding.
    nvars_=plan.fresh;
    const auto n=static_cast<std::size_t>(nvars_)+1;
    const auto nl=static_cast<std::size_t>(2*nvars_);
    watches_.resize(nl);binary_watches_.resize(nl);
    assigns_.resize(n,-1);levels_.resize(n,0);reasons_.resize(n,-1);
    if(config_.literal_cache)literal_values_.resize(nl,-1);
    activity_.resize(n,0.0);heap_rank_.push_back(config_.seed==1?static_cast<std::uint64_t>(nvars_):seed_hash(config_.seed^static_cast<std::uint64_t>(nvars_)));
    decision_enabled_.resize(n,1);saved_phase_.resize(n,1);
    if(config_.target_phases)target_phase_.resize(n,-1);
    if(config_.reason_bump)reason_bump_marks_.resize(n,0);
    analyze_seen_.resize(n,0);level_marks_.resize(n,0);literal_marks_.resize(nl,0);
    if(!reach_marks_.empty())reach_marks_.resize(nl,0);
    if(!deep_marks_.empty())deep_marks_.resize(n,0);
    order_heap_.reset(activity_,heap_rank_);
    for(int v=1;v<=nvars_;++v)if(assigns_[static_cast<std::size_t>(v)]<0&&decision_enabled_[static_cast<std::size_t>(v)])order_heap_.update(v,config_.fast_core);
    // No original/previous extension occurrence of the fresh pivot exists.
    // Keep definitions and shortened clauses permanently (bounded by rounds).
    for(const auto& c:plan.definition){log_clause(c);add_clause(c,false);}
    for(const auto& c:plan.shortened){log_clause(c);add_clause(c,false);}
    for(auto i:plan.removed){
        auto& c=clauses_[static_cast<std::size_t>(ids[i])];
        if(c.deleted||c.reason_refs||c.size<4)throw std::logic_error("learned factor parent invalidated");
        // Retain original learned parents in the proof database. Removing
        // them from the working database preserves existential projection.
        c.deleted=true;++dead_descriptors_;dead_literals_+=c.size;
        ++stats_.deleted_learnt_clauses;++stats_.learned_factor_removed;
    }
    learnt_ids_.erase(std::remove_if(learnt_ids_.begin(),learnt_ids_.end(),[this](int id){return clauses_[static_cast<std::size_t>(id)].deleted;}),learnt_ids_.end());
    ++stats_.learned_factor_extensions;
    return timed_out()?-2:-1;
}

// A deterministic bounded root-round pipeline. Each component keeps its
// own RUP logging and cancellation contract. No incomplete subpass yields
// an UNSAT claim; a real propagated conflict is returned to the caller.
int Solver::coordinated_probe_database(std::uint64_t budget){
    if(decision_level()!=0)throw std::logic_error("coordinated probe requires root");
    if(!budget||timed_out())return timed_out()?-2:-1;
    // Even when a tiny budget makes the split/probe shares zero, vivification
    // must not run with a pending root trail.
    int conflict=propagate();if(conflict!=-1)return conflict;
    ++stats_.coordinated_probe_rounds;
    // split_probe_work is a subset of probe_work, not an additional counter.
    const auto before_probe=stats_.probe_work,before_vivify=stats_.vivify_work;
    auto finish=[&](int result){
        stats_.coordinated_probe_work+=(stats_.probe_work-before_probe)+(stats_.vivify_work-before_vivify);
        return result;
    };
    const auto first=budget/2,second=budget/4,third=budget-first-second;
    conflict=split_probe_database(first);if(conflict!=-1)return finish(conflict);
    conflict=probe_database(second);if(conflict!=-1)return finish(conflict);
    return finish(vivify_database(third));
}

void Solver::cancel_until(int level) {
    ProfileScope profile(*this, ProfilePhase::Backtrack);
    if (decision_level() <= level) return;
    const std::size_t target = trail_lim_[static_cast<std::size_t>(level)];
    for (std::size_t i = trail_.size(); i > target; --i) {
        const int lit = trail_[i - 1];
        const int v = var(lit);
        const int reason = reasons_[static_cast<std::size_t>(v)];
        if (reason >= 0) {
            Clause& c = clauses_[static_cast<std::size_t>(reason)];
            if (c.reason_refs == 0) throw std::logic_error("reason reference underflow");
            --c.reason_refs;
        }
        assigns_[static_cast<std::size_t>(v)] = -1;
        if (config_.literal_cache) {
            literal_values_[static_cast<std::size_t>(lit_index(lit))] = -1;
            literal_values_[static_cast<std::size_t>(lit_index(-lit))] = -1;
        }
        levels_[static_cast<std::size_t>(v)] = 0;
        reasons_[static_cast<std::size_t>(v)] = -1;
        if (decision_enabled_[static_cast<std::size_t>(v)] != 0) order_heap_.update(v, config_.fast_core);
    }
    trail_.resize(target);
    if (config_.target_phases) target_shared_prefix_ = std::min(target_shared_prefix_, target);
    trail_lim_.resize(static_cast<std::size_t>(level));
    qhead_ = std::min(qhead_, trail_.size());
}

int Solver::pick_branch_lit() {
    ProfileScope profile(*this, ProfilePhase::Branch);
    while (!order_heap_.empty()) {
        const int v = order_heap_.pop();
        if (assigns_[static_cast<std::size_t>(v)] != -1 || decision_enabled_[static_cast<std::size_t>(v)] == 0) continue;
        if (config_.target_phases && search_active_ && target_phase_[static_cast<std::size_t>(v)] >= 0) {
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
    activity_[static_cast<std::size_t>(variable)] += var_inc_;
    if (activity_[static_cast<std::size_t>(variable)] > 1e100) rescale_activities();
    if (decision_enabled_[static_cast<std::size_t>(variable)] != 0) order_heap_.update(variable, config_.fast_core);
    if (config_.telemetry) {
        ++stats_.heap_updates;
        stats_.peak_heap_entries = std::max(stats_.peak_heap_entries, static_cast<std::uint64_t>(order_heap_.size()));
    }
}

void Solver::decay_activities() {
    var_inc_ /= config_.var_decay;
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
            const int to=edge.implied;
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

    minimize_scratch_.clear();
    if (minimize_scratch_.capacity() < clause.size()) minimize_scratch_.reserve(clause.size());
    minimize_scratch_.push_back(clause[0]);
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
            minimize_scratch_.push_back(q);
        }
    }

    if (config_.binary_minimize) {
        std::uint64_t budget = config_.binary_minimize_budget;
        std::size_t out = 1;
        for (std::size_t i = 1; i < minimize_scratch_.size(); ++i) {
            const int q = minimize_scratch_[i];
            bool removable = false;
            for (const auto& edge : binary_watches_[static_cast<std::size_t>(lit_index(-q))]) {
                if (budget == 0) break;
                --budget; ++stats_.binary_edges_scanned;
                if (edge.implied != q && literal_marks_[static_cast<std::size_t>(lit_index(edge.implied))] == literal_epoch_) {
                    removable = true; break;
                }
            }
            if (removable) {
                literal_marks_[static_cast<std::size_t>(lit_index(q))] = 0;
                ++stats_.binary_literals_removed;
            } else minimize_scratch_[out++] = q;
        }
        minimize_scratch_.resize(out);
    }
    if(reach_policy_enabled()&&config_.reach_minimize_budget&&
       stats_.conflicts>=config_.reach_minimize_start&&minimize_scratch_.size()>2){
        std::uint64_t budget=config_.reach_minimize_budget;
        std::size_t out=1;
        for(std::size_t i=1;i<minimize_scratch_.size();++i){
            const int q=minimize_scratch_[i];
            if(budget&&reach_redundant(q,budget)){
                literal_marks_[static_cast<std::size_t>(lit_index(q))]=0;
                ++stats_.reach_minimize_removed;
            }else minimize_scratch_[out++]=q;
        }
        minimize_scratch_.resize(out);
    }
    clause.assign(minimize_scratch_.begin(), minimize_scratch_.end());
}

void Solver::analyze(int conflict_clause, std::vector<int>& learnt, int& backtrack) {
    ProfileScope profile(*this, ProfilePhase::Analysis);
    learnt.clear();
    learnt.push_back(0);
    analyze_touched_.clear();

    int path_count = 0;
    int p = 0;
    int cid = conflict_clause;
    std::size_t trail_index = trail_.size();

    do {
        if (cid < 0) throw std::logic_error("conflict analysis reached decision without resolving UIP");
        Clause& c = clauses_[static_cast<std::size_t>(cid)];
        if (c.deleted) throw std::logic_error("conflict analysis reached deleted clause");
        if (c.learnt) c.activity += clause_inc_;
        if (config_.recent_use && search_active_ && c.learnt) c.used = true;
        if (config_.dynamic_lbd && search_active_ && c.learnt && c.lbd > 2) {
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
            }
        } else if (config_.rank_lbd && search_active_ && c.learnt && p != 0 && c.lbd > 1) {
            // A conflicting clause has no singled-out implied variable. Update
            // only actual reasons, with the same antecedent convention as birth.
            const int score = compute_antecedent_lbd(c, var(p));
            ++stats_.reuse_score_histogram[static_cast<std::size_t>(std::min(15, score))];
            if (score < c.lbd) { c.lbd = score; ++stats_.lbd_improvements; }
        }

        for (std::size_t i = 0; i < static_cast<std::size_t>(c.size); ++i) {
            const int q = clause_lit(c, i);
            const int v = var(q);
            if (p != 0 && v == var(p)) continue;
            if (analyze_seen_[static_cast<std::size_t>(v)] != 0 || levels_[static_cast<std::size_t>(v)] == 0) continue;
            analyze_seen_[static_cast<std::size_t>(v)] = 1;
            analyze_touched_.push_back(v);
            bump_variable(v);
            if (levels_[static_cast<std::size_t>(v)] == decision_level()) ++path_count;
            else learnt.push_back(q);
        }

        while (true) {
            if (trail_index == 0) throw std::logic_error("conflict analysis trail underflow");
            p = trail_[--trail_index];
            if (analyze_seen_[static_cast<std::size_t>(var(p))] != 0) break;
        }
        analyze_seen_[static_cast<std::size_t>(var(p))] = 0;
        --path_count;
        cid = reasons_[static_cast<std::size_t>(var(p))];
    } while (path_count > 0);

    learnt[0] = -p;
    minimize_clause(learnt);
    if (config_.reason_bump && search_active_) bump_reason_variables(learnt);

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

    for (int v : analyze_touched_) analyze_seen_[static_cast<std::size_t>(v)] = 0;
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
    std::vector<int> candidates;
    candidates.reserve(learnt_ids_.size());
    stats_.descriptor_scans += learnt_ids_.size();
    std::uint64_t protected_count = 0, protected_literals = 0, birth_count = 0;
    for (int cid : learnt_ids_) {
        Clause& c = clauses_[static_cast<std::size_t>(cid)];
        const bool critical = protected_clause(c);
        if (critical) { ++protected_count; protected_literals += c.size; }
        if (c.size <= 2 || c.birth_lbd <= 2) ++birth_count;
        const bool used = config_.recent_use && search_active_ && c.used;
        c.used = false;
        if (critical || clause_locked(cid)) continue;
        if (used) { ++stats_.recent_use_kept; continue; }
        candidates.push_back(cid);
    }
    stats_.peak_protected_clauses = std::max(stats_.peak_protected_clauses, protected_count);
    stats_.peak_protected_literals = std::max(stats_.peak_protected_literals, protected_literals);
    stats_.peak_birth_protected_clauses = std::max(stats_.peak_birth_protected_clauses, birth_count);
    const auto worse = [this](int a, int b) {
        const Clause& ca = clauses_[static_cast<std::size_t>(a)];
        const Clause& cb = clauses_[static_cast<std::size_t>(b)];
        if (ca.lbd != cb.lbd) return ca.lbd > cb.lbd;
        if (ca.activity != cb.activity) return ca.activity < cb.activity;
        if (ca.size != cb.size) return ca.size > cb.size;
        return a < b;
    };
    const auto count = candidates.size() / 2;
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

SolveOutput Solver::solve(const Formula& formula, const std::optional<std::filesystem::path>& proof_path) {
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
        proof_.clear();proof_enabled_=false;reset(formula.variables);
        if(config_.profile_core)profile_last_=start_time_;
        stats_.parity_work=parity.work;stats_.parity_equations=parity.equations;
        stats_.parity_dependency_rows=parity.dependency_rows;stats_.parity_collapsed_pairs=parity.collapsed_pairs;stats_.parity_collapsed_clauses=parity.collapsed_clauses;stats_.parity_extensions=parity.extensions;
        stats_.parity_refuted=1;stats_.parity_proof_clauses=parity.proof.size();stats_.parity_deletions=parity.deletions.size();stats_.parity_pruned_records=parity.pruned_records;
        stats_.cardinality_rows=parity.cardinality_rows;stats_.cardinality_columns=parity.cardinality_columns;stats_.cardinality_kind=parity.cardinality_kind;
        stats_.parity_attempted_records=parity.attempted_records;stats_.parity_attempted_literals=parity.attempted_literals;
        if(proof_path&&config_.parity_lrat_output){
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
    reset(bva_input.variables);
    if (config_.profile_core) profile_last_ = start_time_;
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
    StrengthenResult strengthened;
    std::vector<double> initial_activity;
    const Formula* input = &bva_input;
    if (config_.congruence) {
        congruent = simplify_congruence(*input, config_.congruence_budget,
            [this](const std::vector<int>& clause) { log_clause(clause); },
            [this]() { return timed_out(); },config_.clausal_sweep?config_.sweep_budget:0);
        stats_.sweep_work=congruent.sweep_work;stats_.sweep_samples=congruent.sweep_samples;
        stats_.sweep_attempts=congruent.sweep_attempts;stats_.sweep_equivalences=congruent.sweep_equivalences;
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
        eliminated = eliminate_bounded(*input, config_.eliminate_budget,
            [this](const std::vector<int>& clause) { log_clause(clause); },
            [this]() { return timed_out(); });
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
            stats_.subsumed_clauses = simplified.subsumed;
            stats_.probed_units = simplified.probed_units;
            stats_.vivified_clauses = simplified.vivified;
            for (const auto& e : simplified.eliminations) decision_enabled_[static_cast<std::size_t>(e.variable)] = 0;
        }
    }
    std::size_t initial_literals = 0;
    for (const auto& clause : input->clauses) {
        if (clause.size() > std::numeric_limits<std::size_t>::max() - initial_literals) {
            throw std::length_error("formula literal count overflow");
        }
        initial_literals += clause.size();
    }
    literal_arena_.reserve(initial_literals + initial_literals / 4 + 1024);
    clauses_.reserve(input->clauses.size() + 1024);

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
        if (decision_enabled_[static_cast<std::size_t>(v)] != 0) order_heap_.update(v, config_.fast_core);
    }

    profile_switch(ProfilePhase::Other);
    SolveOutput output;
    bool original_walk_model=false;
    // A reduced snapshot is a private SAT-only search problem. Root units
    // are entailed; non-root CDCL assumptions are deliberately excluded.
    auto reconstruct_walk=[&](std::vector<int>& model,std::uint64_t& left,const std::function<bool()>& stop){
        auto charge=[&](std::uint64_t n){if(n>left)return false;left-=n;return !stop();};
        if(model.size()!=static_cast<std::size_t>(nvars_)||!charge(model.size()))return false;
        model.resize(static_cast<std::size_t>(bva_input.variables));
        for(const auto* reduced:{&simplified,&eliminated}){
            if(!reduced->applied)continue;
            if(!charge(2*model.size()))return false;
            for(const auto& e:reduced->eliminations){if(!charge(1))return false;for(const auto& c:e.parents)if(!charge(1+c.size()))return false;}
            extend_model(model,reduced->eliminations);
        }
        if(congruent.applied){if(!charge(2*model.size()))return false;restore_equivalent_model(model,congruent.representatives);}
        model.resize(static_cast<std::size_t>(formula.variables));
        ++stats_.walk_original_checks;
        for(const auto& row:formula.clauses){
            if(!charge(1+row.size()))return false;
            bool sat=false;for(int l:row)if(model[static_cast<std::size_t>(var(l)-1)]==l){sat=true;break;}
            if(!sat)return false;
        }
        return !stop();
    };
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
            std::uint64_t walk_poll=0, next_walk_ticks=config_.walk_start_ticks;
            double walk_spent=0.0;
            std::uint64_t next_split=config_.split_probe_start?config_.split_probe_start:200000;
            std::uint64_t next_factor=config_.learned_factor_start;

            while (true) {
                if (timed_out()) {
                    output.result = SolveResult::Unknown;
                    break;
                }

                const bool repeated=config_.walk_adaptive;
                const bool tick_trigger=config_.walk_tick_trigger||repeated;
                if(config_.local_walk&&stats_.walk_work<config_.walk_budget&&stats_.walk_attempts<(repeated?4U:1U)&&
                   (tick_trigger?stats_.walk_search_ticks>=next_walk_ticks:
                    (stats_.conflicts>=config_.walk_start_conflicts||(walk_poll++&1023U)==0))){
                    const auto now=std::chrono::steady_clock::now();
                    const double elapsed=std::chrono::duration<double>(now-start_time_).count();
                    if(tick_trigger||stats_.conflicts>=config_.walk_start_conflicts||
                       (config_.time_limit_seconds>0&&elapsed>=0.75*config_.time_limit_seconds)){
                        ProfileScope lane(*this,ProfilePhase::Heuristics);
                        const auto total_slice=config_.time_limit_seconds>0?std::min(12.0,0.20*config_.time_limit_seconds):12.0;
                        if(repeated&&walk_spent>=total_slice){
                            // Close the schedule without pretending the work cap was spent.
                            next_walk_ticks=std::numeric_limits<std::uint64_t>::max();
                        }else{
                        ++stats_.walk_attempts;
                        stats_.walk_trigger_ticks=stats_.walk_search_ticks;
                        stats_.walk_trigger_conflicts=stats_.conflicts;
                        stats_.walk_trigger_kind=tick_trigger?3U:(stats_.conflicts>=config_.walk_start_conflicts?1U:2U);
                        const auto slots=repeated?5U-stats_.walk_attempts:1U;
                        const auto remaining=config_.walk_budget-stats_.walk_work;
                        const auto round_budget=std::max<std::uint64_t>(1,remaining/slots);
                        const auto slice=repeated?(total_slice-walk_spent)/static_cast<double>(slots):total_slice;
                        const auto deadline=now+std::chrono::duration<double>(slice);
                        const auto stop=[this,deadline](){return timed_out()||std::chrono::steady_clock::now()>=deadline;};
                        Formula reduced;
                        const Formula* walk_input=&formula;
                        std::uint64_t snapshot_work=0,check_work=0;
                        if(config_.walk_reduced&&nvars_<=1000000&&clauses_.size()<=2000000){
                            // Charge discovery and copying before entering the private walker.
                            const auto cap=round_budget/4;
                            auto charge=[&](std::uint64_t n){if(n>cap-snapshot_work)return false;snapshot_work+=n;return !stop();};
                            reduced.variables=nvars_;bool complete=true;
                            std::uint64_t lits=0;
                            for(const auto& c:clauses_){
                                if(!charge(1)){complete=false;break;}
                                if(c.deleted||c.learnt)continue;
                                if(c.size>8000000-lits||!charge(c.size)){complete=false;break;}lits+=c.size;
                                std::vector<int> row;row.reserve(c.size);bool satisfied=false;
                                for(std::size_t k=0;k<c.size;++k){
                                    const int l=clause_lit(c,k);const auto v=static_cast<std::size_t>(var(l));
                                    if(assigns_[v]>=0&&levels_[v]==0){if(value_lit(l)==1){satisfied=true;break;}}
                                    else row.push_back(l);
                                }
                                if(!satisfied)reduced.clauses.push_back(std::move(row));
                            }
                            if(complete)for(int v=1;v<=nvars_;++v){
                                if(!charge(1)){complete=false;break;}
                                const auto idx=static_cast<std::size_t>(v);
                                if(assigns_[idx]>=0&&levels_[idx]==0)reduced.clauses.push_back({assigns_[idx]?v:-v});
                            }
                            if(complete){walk_input=&reduced;++stats_.walk_reduced_rounds;}
                        }
                        stats_.walk_snapshot_work+=snapshot_work;
                        auto lane_budget=round_budget-snapshot_work;
                        // Reserve enough for independent original model checking
                        // and reconstruction; failure stays a heuristic failure.
                        if(walk_input==&reduced)lane_budget-=lane_budget/4;
                        const double usable_slice=walk_input==&reduced?0.9*slice:slice;
                        const auto search_deadline=now+std::chrono::duration<double>(config_.walk_repair?0.75*usable_slice:usable_slice);
                        const auto repair_deadline=now+std::chrono::duration<double>(usable_slice);
                        const auto search_stop=[this,search_deadline](){return timed_out()||std::chrono::steady_clock::now()>=search_deadline;};
                        const auto repair_stop=[this,repair_deadline](){return timed_out()||std::chrono::steady_clock::now()>=repair_deadline;};
                        auto walk=walk_model(*walk_input,saved_phase_,repeated?seed_hash(config_.seed+stats_.walk_attempts-1):config_.seed,lane_budget,search_stop,
                            LocalWalkOptions{config_.walk_cached_scores,config_.walk_feedback||repeated,config_.walk_pair_moves,false,256,config_.walk_progressive,config_.walk_repair,config_.walk_probabilistic},repair_stop);
                        if(walk.found&&walk_input==&reduced){
                            auto left=round_budget-snapshot_work-walk.work;const auto before=left;
                            if(!reconstruct_walk(walk.model,left,stop)){walk.found=false;walk.model.clear();++stats_.walk_rejected_models;}
                            check_work=before-left;
                        }
                        stats_.walk_activation_rounds+=walk.activation_rounds;stats_.walk_activated_clauses+=walk.activated_clauses;
                        stats_.walk_pair_attempts+=walk.pair_attempts;stats_.walk_pair_moves+=walk.pair_moves;
                        stats_.walk_repair_attempts+=walk.repair_attempts;stats_.walk_repair_work+=walk.repair_work;
                        stats_.walk_repair_found+=walk.repair_found;stats_.walk_repair_variables=walk.repair_variables;
                        stats_.walk_hint_unsat=walk.hint_unsat;
                        stats_.walk_work+=snapshot_work+walk.work+check_work;stats_.walk_flips+=walk.flips;
                        stats_.walk_initial_unsat=walk.initial_unsat;stats_.walk_best_unsat=walk.best_unsat;
                        stats_.walk_fixed=walk.fixed;
                        if(walk.found){
                            stats_.walk_found=1;original_walk_model=true;
                            output.result=SolveResult::Sat;output.model=std::move(walk.model);
                            walk_spent+=std::chrono::duration<double>(std::chrono::steady_clock::now()-now).count();
                            stats_.walk_total_ms=static_cast<std::uint64_t>(walk_spent*1000.0);break;
                        }
                        if((config_.walk_feedback||repeated)&&!timed_out()&&walk.hint_unsat<walk.initial_unsat&&
                           walk.best_phase.size()==static_cast<std::size_t>(walk_input->variables)+1){
                            for(int v=1;v<=walk_input->variables&&v<=nvars_;++v){
                                const auto idx=static_cast<std::size_t>(v);
                                if(assigns_[idx]>=0||!decision_enabled_[idx])continue;
                                const auto hint=walk.best_phase[idx];
                                if(hint!=0&&hint!=1)continue;
                                saved_phase_[idx]=hint;
                                if(config_.target_phases&&search_active_)target_phase_[idx]=hint;
                                ++stats_.walk_feedback_writes;
                            }
                        }
                        walk_spent+=std::chrono::duration<double>(std::chrono::steady_clock::now()-now).count();
                        stats_.walk_total_ms=static_cast<std::uint64_t>(walk_spent*1000.0);
                        if(repeated){
                            // Geometric separation between lanes. No instance
                            // names, expected result or benchmark labels used.
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto delta=std::max<std::uint64_t>(1,next_walk_ticks);
                            next_walk_ticks=delta>max-stats_.walk_search_ticks?max:stats_.walk_search_ticks+delta;
                        }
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
                    if (decision_level() == 0) {
                        log_empty();
                        output.result = SolveResult::Unsat;
                        break;
                    }

                    int backtrack = 0;
                    if (!search_active_) maybe_activate_search();
                    analyze(conflict, learnt, backtrack);
                    const int lbd = compute_lbd(learnt);
                    ++stats_.birth_lbd_histogram[static_cast<std::size_t>(std::min(15, lbd))];
                    log_clause(learnt);
                    cancel_until(backtrack);
                    const int learnt_id = add_clause(learnt, true, lbd);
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

                    if (stats_.conflicts % static_cast<std::uint64_t>(config_.reduce_interval) == 0U) reduce_database();
                    if (conflicts_since_restart_ >= next_restart_) {
                        cancel_until(0);
                        ++stats_.restarts;
                        ++restart_index_;
                        conflicts_since_restart_ = 0;
                        next_restart_ = static_cast<std::uint64_t>(config_.restart_base) * luby(restart_index_);
                        if(config_.learned_factor&&config_.learned_factor_budget&&stats_.conflicts>=next_factor&&stats_.learned_factor_rounds<4){
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto step=std::max<std::uint64_t>(1,next_factor);
                            next_factor=step>max-stats_.conflicts?max:stats_.conflicts+step;
                            conflict=factor_learned_database(config_.learned_factor_budget);
                            if(conflict==-2){output.result=SolveResult::Unknown;break;}
                            if(conflict>=0){log_empty();output.result=SolveResult::Unsat;break;}
                        }
                        if(config_.coordinated_probe&&config_.coordinated_probe_budget&&stats_.conflicts>=next_split&&stats_.coordinated_probe_rounds<4){
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto step=std::max<std::uint64_t>(1,next_split);
                            next_split=step>max-stats_.conflicts?max:stats_.conflicts+step;
                            conflict=coordinated_probe_database(config_.coordinated_probe_budget);
                            if(conflict==-2){output.result=SolveResult::Unknown;break;}
                            if(conflict>=0){log_empty();output.result=SolveResult::Unsat;break;}
                        }
                        if((!config_.coordinated_probe||!config_.coordinated_probe_budget)&&config_.split_probe&&config_.split_probe_budget&&stats_.conflicts>=next_split&&stats_.split_probe_rounds<4){
                            const auto max=std::numeric_limits<std::uint64_t>::max();
                            const auto step=std::max<std::uint64_t>(1,next_split);
                            next_split=step>max-stats_.conflicts?max:stats_.conflicts+step;
                            conflict=split_probe_database(config_.split_probe_budget);
                            if(conflict==-2){output.result=SolveResult::Unknown;break;}
                            if(conflict>=0){log_empty();output.result=SolveResult::Unsat;break;}
                        }
                        if ((!config_.coordinated_probe||!config_.coordinated_probe_budget)&&config_.root_probe && stats_.conflicts >= next_probe_) {
                            const auto limit = std::numeric_limits<std::uint64_t>::max();
                            const auto increment = std::max<std::uint64_t>(1, next_probe_);
                            next_probe_ = increment > limit - stats_.conflicts ? limit : stats_.conflicts + increment;
                            conflict = probe_database(config_.probe_budget);
                            if (conflict == -2) { output.result = SolveResult::Unknown; break; }
                            if (conflict >= 0) { log_empty(); output.result = SolveResult::Unsat; break; }
                        }
                        if ((!config_.coordinated_probe||!config_.coordinated_probe_budget)&&config_.watched_vivify && stats_.conflicts >= next_vivify_) {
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
    if(output.result==SolveResult::Sat&&!original_walk_model&&stats_.learned_factor_extensions)output.model.resize(static_cast<std::size_t>(bva_input.variables));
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
}

} // namespace satsolv

