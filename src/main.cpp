#include "satsolv/parser.hpp"
#include "satsolv/solver.hpp"
#include "satsolv/compact_solver.hpp"
#include "satsolv/input.hpp"

#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

template<class T> T integer_option(const std::string& value, const std::string& option) {
    T number{};
    const auto [end, error] = std::from_chars(value.data(), value.data()+value.size(), number);
    if (error != std::errc{} || end != value.data()+value.size()) throw std::invalid_argument("invalid integer for " + option);
    return number;
}
double time_option(const std::string& value) {
    try {
        std::size_t consumed = 0; const double number = std::stod(value, &consumed);
        if (consumed != value.size() || !std::isfinite(number) || number < 0) throw std::invalid_argument("invalid time limit");
        return number;
    } catch (const std::out_of_range&) { throw std::invalid_argument("time limit out of range"); }
}

// Reject aliases before any output is opened. Existing hardlinks and
// symlinks are covered by equivalent; normalized absolute paths cover
// not-yet-created outputs. This is not a defense against concurrent renames.
bool same_file(const std::filesystem::path& a,const std::filesystem::path& b) {
    std::error_code ec;
    if(std::filesystem::equivalent(a,b,ec))return true;
    return std::filesystem::weakly_canonical(std::filesystem::absolute(a))==
           std::filesystem::weakly_canonical(std::filesystem::absolute(b));
}

void require_distinct_paths(const std::filesystem::path& input,
                            const std::optional<std::filesystem::path>& proof,
                            const std::optional<std::filesystem::path>& stats) {
    if((proof&&same_file(input,*proof))||(stats&&same_file(input,*stats))||
       (proof&&stats&&same_file(*proof,*stats)))
        throw std::invalid_argument("CNF input, proof and statistics must use distinct files");
}

void usage(std::ostream& os) {
    os << "SatSolv 0.3.0\n"
          "Usage: satsolv <instance.cnf[.gz|.xz]> [options]\n"
          "Options:\n"
          "  --baseline          qualified Hybrid (default for ordinary CLI)\n"
          "  --legacy            plain configurable CDCL route\n"
          "  --modern            integrated CDCL modernization profile\n"
          "  --modern-feature <name> enable one modernization module\n"
          "  --no-modern-feature <name> disable one module after profile selection\n"
          "  --modern-reduction <fixed|linear|sqrt|linear3000>\n"
          "  --modern-inprocess-interval <n>  root BVE cadence\n"
          "  --modern-rephase-interval <n>   rephase cadence\n"
          "  --modern-chrono-gap <n>         chronological backjump threshold\n"
          "  --modern-pressure-bytes <n>     tracked database pressure threshold\n"
          "  --threads <1..8>     native portfolio; memory-admitted\n"
          "  --proof <path>       emit DRAT proof (required to certify UNSAT)\n"
          "  --seed <u64>         deterministic tie/phase seed (default: 1)\n"
          "  --reduce-interval <n> learned-clause reduction interval (default: 2000)\n"
          "  --time-limit <sec>   wall-clock limit; 0 means unlimited\n"
          "  --experimental-x-compact use packed native CDCL (seed/time/proof/stats and compact options)\n"
          "  --experimental-x-hybrid select by header/file-size memory estimate (same options)\n"
          "  --x-compact-gc-clauses <n> initial learned clause collection threshold\n"
          "  --x-proof-byte-cap <n> proof byte ceiling; 0 unlimited\n"
          "  --no-congruence      ablate SCC/AND-gate congruence\n"
          "  --experimental-watched-vivify enable bounded watched vivification\n"
          "  --experimental-eliminate enable clause-non-growing bounded resolution\n"
          "  --experimental-dynamic-lbd update learnt quality on reuse\n"
          "  --experimental-fixed-lbd-tier preserve birth tiers with legacy LBD\n"
          "  --experimental-rank-lbd rank by antecedent levels; fixed birth tiers\n"
          "  --experimental-target-phases guide decisions by promising trails\n"
          "  --experimental-x-restarts adaptive LBD and stable restarts\n"
          "  --experimental-x-branch mode-dependent EVSIDS and phase policy\n"
          "  --experimental-x-cooperate persistent bounded CDCL/local search\n"
          "  --experimental-x-no-feedback ablate cooperation phase writes only\n"
          "  --x-walk-decision-gap <n> experimental additional slice trigger; 0 disables\n"
          "  --experimental-x-retention utility-per-cost learned clause ranking\n"
          "  --experimental-x-inprocess yield-adaptive split probe backoff\n"
          "  --experimental-specialized-hotpath compile-time telemetry/analysis specialization\n"
          "  --experimental-walk-tick-trigger deterministic propagation-work checkpoint\n"
          "  --walk-start-ticks <n> work threshold (default: 200000000)\n"
          "  --experimental-walk-reduced live root-constrained reduced snapshot\n"
          "  --experimental-local-walk bounded SAT-only warm-start rescue lane\n"
          "  --walk-budget <n> maximum local-walk work (default: 250000000)\n"
          "  --walk-start-conflicts <n> first conflict trigger (default: 1000000)\n"
          "  --experimental-reason-bump bounded reason-side variable activity\n"
          "  --experimental-recent-use one-round conflict-use clause protection\n"
          "  --experimental-short-ssr bounded structure-preserving resolution\n"
          "  --experimental-implication-strengthen bounded binary graph strengthening\n"
          "  --strengthen-budget <n> maximum structural strengthening work\n"
          "  --strengthen-keep-activity preserve pre-strengthening occurrence priorities\n"
          "  --experimental-root-probe learn bounded watched-propagation implications\n"
          "  --experimental-split-probe proof-producing two-sided common consequences\n"
          "  --split-probe-budget <n> work per root round (default: 2000000)\n"
          "  --split-probe-start <n> first conflict trigger (default: 200000)\n"
          "  --experimental-bva  bounded clause variable addition (RAT proof)\n"
          "  --experimental-bva-multicenter expand complete BVA rectangles\n"
          "  --experimental-fast-core exact heap and reduction optimizations\n"
          "  --experimental-fast-bcp reuse known unassigned/value state\n"
          "  --experimental-literal-cache fast BCP with dual-polarity values\n"
          "  --experimental-parity proof-producing GF(2) contradiction engine\n"
          "  --experimental-parity-compact parity with proof-liveness deletion scheduling\n"
          "  --experimental-parity-locality graph-aware coarsening and direct local parity proofs\n"
          "  --experimental-parity-sliced exact antecedent closure and proof-liveness schedule\n"
          "  --experimental-parity-lrat algebraic LRAT proof, ordinary CDCL falls back to DRAT\n"
          "  --experimental-parity-or-collapse exact paired-variable collapse with explicit LRAT prefix\n"
          "  --experimental-parity-cardinality certified Hall and clique-coloring refutations\n"
          "  --experimental-parity-sparse-hall opt-in ALO/AMO clique-cover Hall refutations\n"
          "  --experimental-deep-minimize bounded recursive reason-DAG minimization\n"
          "  --experimental-reach-minimize bounded transitive binary implication minimization\n"
          "  --experimental-quotient-reach enable reach minimization only on majority-compressed congruence quotients\n"
          "  --reach-minimize-start <n> first conflict threshold (default: 500000)\n"
          "  --reach-minimize-budget <n> binary edge visits per conflict (default: 96)\n"
          "  --deep-minimize-budget <n> reason-literal visits per conflict\n"
          "  --parity-budget <n> bounded extraction, algebra and certificate work\n"
          "  --bva-budget <n>    candidate/index work limit (default: 2000000)\n"
          "  --bva-max-variables <n> max fresh variables per solve (default: 16)\n"
          "  --probe-start <n> first probing conflict budget (default: 1000000)\n"
          "  --probe-budget <n> maximum charged probe work per round\n"
          "  --target-window <n>  initial target reset interval (default: 10000)\n"
          "  --reason-bump-budget <n> maximum inspected reason literals per conflict\n"
          "  --search-warmup <n> defer experimental search policies by conflicts\n"
          "  --search-warmup-seconds <sec> alternative elapsed activation budget\n"
          "  --eliminate-budget <n> resolution work limit\n"
          "  --vivify-budget <n>  initial watched-vivification work limit\n"
          "  --experimental-simplify enable previous bounded simplifier\n"
          "  --experimental-binary-minimize enable previous minimizer\n"
          "  --experimental-clause-decay enable previous recency policy\n"
          "  --no-simplify        ablate bounded preprocessing\n"
          "  --no-binary-minimize ablate binary implication minimization\n"
          "  --no-clause-decay    ablate recency-weighted clause activity\n"
          "  --telemetry          count propagation and heap events\n"
          "  --profile-core       exclusive native phase timings (diagnostic)\n"
          "  --omega-compact-watch-cache  experimental cached Compact watches\n"
          "  --omega-indexed-watches       experimental general-lane indexed watches\n"
          "  --omega-analysis             experimental exact UIP scan kernel\n"
          "  --omega-reason-closure       bounded memoized reason minimization\n"
          "  --omega-chrono-replay        incremental replay (requires chronological general lane)\n"
          "  --stats              print human-readable statistics\n"
          "  --stats-json <path>  write stable JSON statistics\n"
          "  --version            print version\n"
          "  --help               print help\n"
          "Exit codes: 10 SAT, 20 UNSAT, 0 UNKNOWN, 2 input/usage error, 3 internal error.\n";
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

void write_stats_json(const std::filesystem::path& path,
                      const satsolv::SolveOutput& result,
                      double parse_seconds,
                      std::uint64_t seed) {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot open stats JSON: " + path.string());
    const auto& s = result.stats;
    out << std::setprecision(17)
        << "{\n"
        << "  \"result\": \"" << json_escape(satsolv::result_name(result.result)) << "\",\n"
        << "  \"seed\": " << seed << ",\n"
        << "  \"parse_seconds\": " << parse_seconds << ",\n"
        << "  \"solve_seconds\": " << s.solve_seconds << ",\n"
        << "  \"conflicts\": " << s.conflicts << ",\n"
        << "  \"decisions\": " << s.decisions << ",\n"
        << "  \"propagations\": " << s.propagations << ",\n"
        << "  \"restarts\": " << s.restarts << ",\n"
        << "  \"learnt_clauses\": " << s.learnt_clauses << ",\n"
        << "  \"deleted_learnt_clauses\": " << s.deleted_learnt_clauses << ",\n"
        << "  \"max_trail\": " << s.max_trail << ",\n"
        << "  \"proof_bytes\": " << s.proof_bytes << ",\n"
        << "  \"proof_format\": \"" << (s.proof_is_lrat ? "lrat" : "drat") << "\",\n"
        << "  \"deep_minimize_work\": " << s.deep_minimize_work << ",\n"
        << "  \"deep_minimize_attempts\": " << s.deep_minimize_attempts << ",\n"
        << "  \"deep_minimize_removed\": " << s.deep_minimize_removed << ",\n"
        << "  \"bva_work\": " << s.bva_work << ",\n"
        << "  \"bva_variables_added\": " << s.bva_variables_added << ",\n"
        << "  \"bva_clauses_removed\": " << s.bva_clauses_removed << ",\n"
        << "  \"bva_literals_saved\": " << s.bva_literals_saved << ",\n"
        << "  \"parity_work\": " << s.parity_work << ",\n"
        << "  \"parity_collapsed_pairs\": " << s.parity_collapsed_pairs << ",\n"
        << "  \"parity_collapsed_clauses\": " << s.parity_collapsed_clauses << ",\n"
        << "  \"cardinality_rows\": " << s.cardinality_rows << ",\n"
        << "  \"cardinality_columns\": " << s.cardinality_columns << ",\n"
        << "  \"cardinality_kind\": " << s.cardinality_kind << ",\n"
        << "  \"parity_equations\": " << s.parity_equations << ",\n"
        << "  \"parity_dependency_rows\": " << s.parity_dependency_rows << ",\n"
        << "  \"parity_extensions\": " << s.parity_extensions << ",\n"
        << "  \"parity_refuted\": " << s.parity_refuted << ",\n"
        << "  \"parity_proof_clauses\": " << s.parity_proof_clauses << ",\n"
        << "  \"parity_attempted_records\": " << s.parity_attempted_records << ",\n"
        << "  \"parity_attempted_literals\": " << s.parity_attempted_literals << ",\n"
        << "  \"parity_abort_reason\": " << s.parity_abort_reason << ",\n"
        << "  \"parity_deletions\": " << s.parity_deletions << ",\n"
        << "  \"parity_pruned_records\": " << s.parity_pruned_records << ",\n"
        << "  \"congruence_equivalences\": " << s.congruence_equivalences << ",\n"
        << "  \"congruence_and_gates\": " << s.congruence_and_gates << ",\n"
        << "  \"congruence_work\": " << s.congruence_work << ",\n"
        << "  \"congruence_rounds\": " << s.congruence_rounds << ",\n"
        << "  \"watch_visits\": " << s.watch_visits << ",\n"
        << "  \"blocker_hits\": " << s.blocker_hits << ",\n"
        << "  \"descriptor_scans\": " << s.descriptor_scans << ",\n"
        << "  \"descriptor_compactions\": " << s.descriptor_compactions << ",\n"
        << "  \"heap_updates\": " << s.heap_updates << ",\n"
        << "  \"peak_heap_entries\": " << s.peak_heap_entries << ",\n"
        << "  \"binary_edges_scanned\": " << s.binary_edges_scanned << ",\n"
        << "  \"binary_literals_removed\": " << s.binary_literals_removed << ",\n"
        << "  \"simplified_literals\": " << s.simplified_literals << ",\n"
        << "  \"eliminated_variables\": " << s.eliminated_variables << ",\n"
        << "  \"elimination_work\": " << s.elimination_work << ",\n"
        << "  \"elimination_attempts\": " << s.elimination_attempts << ",\n"
        << "  \"tautological_resolvents\": " << s.tautological_resolvents << ",\n"
        << "  \"lbd_improvements\": " << s.lbd_improvements << ",\n"
        << "  \"lbd_tier_crossings\": " << s.lbd_tier_crossings << ",\n"
        << "  \"reductions\": " << s.reductions << ",\n"
        << "  \"peak_protected_clauses\": " << s.peak_protected_clauses << ",\n"
        << "  \"peak_protected_literals\": " << s.peak_protected_literals << ",\n"
        << "  \"peak_birth_protected_clauses\": " << s.peak_birth_protected_clauses << ",\n"
        << "  \"recent_use_kept\": " << s.recent_use_kept << ",\n"
        << "  \"tier_promotions\": " << s.tier_promotions << ",\n"
        << "  \"tier_demotions\": " << s.tier_demotions << ",\n"
        << "  \"pressure_reductions\": " << s.pressure_reductions << ",\n"
        << "  \"next_reduction\": " << s.next_reduction << ",\n"
        << "  \"chrono_backtracks\": " << s.chrono_backtracks << ",\n"
        << "  \"chrono_retained\": " << s.chrono_retained << ",\n"
        << "  \"trail_reused_restarts\": " << s.trail_reused_restarts << ",\n"
        << "  \"trail_reused_levels\": " << s.trail_reused_levels << ",\n"
        << "  \"vmtf_decisions\": " << s.vmtf_decisions << ",\n"
        << "  \"rephases\": " << s.rephases << ",\n"
        << "  \"locality_repacks\": " << s.locality_repacks << ",\n"
        << "  \"locality_literals\": " << s.locality_literals << ",\n"
        << "  \"inprocess_rounds\": " << s.inprocess_rounds << ",\n"
        << "  \"inprocess_eliminated\": " << s.inprocess_eliminated << ",\n"
        << "  \"inprocess_subsumed\": " << s.inprocess_subsumed << ",\n"
        << "  \"preprocess_workspace\": " << s.preprocess_workspace << ",\n"
        << "  \"preprocess_ssr\": " << s.preprocess_ssr << ",\n"
        << "  \"portfolio_threads\": " << s.portfolio_threads << ",\n"
        << "  \"portfolio_worker_errors\": " << s.portfolio_worker_errors << ",\n"
        << "  \"x_mode_switches\": " << s.x_mode_switches << ",\n"
        << "  \"x_stable_conflicts\": " << s.x_stable_conflicts << ",\n"
        << "  \"x_feedback\": " << s.x_feedback << ",\n"
        << "  \"x_feedback_variables\": " << s.x_feedback_variables << ",\n"
        << "  \"x_probe_backoffs\": " << s.x_probe_backoffs << ",\n"
        << "  \"omega_indexed_watches\": " << s.omega_indexed_watches << ",\n"
        << "  \"omega_analysis\": " << s.omega_analysis << ",\n"
        << "  \"omega_reason_closure\": " << s.omega_reason_closure << ",\n"
        << "  \"omega_chrono_replay\": " << s.omega_chrono_replay << ",\n"
        << "  \"omega_replay_skipped\": " << s.omega_replay_skipped << ",\n"
        << "  \"omega_replay_uses\": " << s.omega_replay_uses << ",\n"
        << "  \"omega_replay_fallbacks\": " << s.omega_replay_fallbacks << ",\n"
        << "  \"omega_replay_invalidations\": " << s.omega_replay_invalidations << ",\n"
        << "  \"omega_replay_checkpoints\": " << s.omega_replay_checkpoints << ",\n"
        << "  \"omega_replay_workspace_bytes\": " << s.omega_replay_workspace_bytes << ",\n"
        << "  \"omega_reason_work\": " << s.omega_reason_work << ",\n"
        << "  \"omega_reason_attempts\": " << s.omega_reason_attempts << ",\n"
        << "  \"omega_reason_removed\": " << s.omega_reason_removed << ",\n"
        << "  \"omega_reason_hits\": " << s.omega_reason_hits << ",\n"
        << "  \"omega_reason_budget_stops\": " << s.omega_reason_budget_stops << ",\n"
        << "  \"omega_reason_workspace_bytes\": " << s.omega_reason_workspace_bytes << ",\n"
        << "  \"compact_watch_cache\": " << s.compact_watch_cache << ",\n"
        << "  \"compact_cache_bytes\": " << s.compact_cache_bytes << ",\n"
        << "  \"compact_cached_hits\": " << s.compact_cached_hits << ",\n"
        << "  \"compact_cached_binary\": " << s.compact_cached_binary << ",\n"
        << "  \"compact_path\": " << s.compact_path << ",\n"
        << "  \"compact_input_clauses\": " << s.compact_input_clauses << ",\n"
        << "  \"compact_input_literals\": " << s.compact_input_literals << ",\n"
        << "  \"compact_storage_bytes\": " << s.compact_storage_bytes << ",\n"
        << "  \"compact_lucky_attempts\": " << s.compact_lucky_attempts << ",\n"
        << "  \"compact_lucky_success\": " << s.compact_lucky_success << ",\n"
        << "  \"compact_gc_cycles\": " << s.compact_gc_cycles << ",\n"
        << "  \"compact_gc_literals\": " << s.compact_gc_literals << ",\n"
        << "  \"compact_minimized_literals\": " << s.compact_minimized_literals << ",\n"
        << "  \"compact_storage_stop\": " << s.compact_storage_stop << ",\n"
        << "  \"proof_budget_stop\": " << s.proof_budget_stop << ",\n"
        << "  \"hybrid_route\": " << s.hybrid_route << ",\n"
        << "  \"hybrid_estimated_bytes\": " << s.hybrid_estimated_bytes << ",\n"
        << "  \"compact_parse_ns\": " << s.compact_parse_ns << ",\n"
        << "  \"compact_probe_ns\": " << s.compact_probe_ns << ",\n"
        << "  \"x_decision_triggers\": " << s.x_decision_triggers << ",\n"
        << "  \"x_utility_reductions\": " << s.x_utility_reductions << ",\n"
        << "  \"walk_search_ticks\": " << s.walk_search_ticks << ",\n"
        << "  \"walk_trigger_conflicts\": " << s.walk_trigger_conflicts << ",\n"
        << "  \"walk_trigger_kind\": " << s.walk_trigger_kind << ",\n"
        << "  \"walk_reduced_rounds\": " << s.walk_reduced_rounds << ",\n"
        << "  \"walk_snapshot_work\": " << s.walk_snapshot_work << ",\n"
        << "  \"walk_original_checks\": " << s.walk_original_checks << ",\n"
        << "  \"walk_rejected_models\": " << s.walk_rejected_models << ",\n"
        << "  \"walk_attempts\": " << s.walk_attempts << ",\n"
        << "  \"walk_work\": " << s.walk_work << ",\n"
        << "  \"walk_flips\": " << s.walk_flips << ",\n"
        << "  \"walk_initial_unsat\": " << s.walk_initial_unsat << ",\n"
        << "  \"walk_best_unsat\": " << s.walk_best_unsat << ",\n"
        << "  \"walk_fixed\": " << s.walk_fixed << ",\n"
        << "  \"walk_found\": " << s.walk_found << ",\n"
        << "  \"target_captures\": " << s.target_captures << ",\n"
        << "  \"target_phase_writes\": " << s.target_phase_writes << ",\n"
        << "  \"target_decisions\": " << s.target_decisions << ",\n"
        << "  \"target_resets\": " << s.target_resets << ",\n"
        << "  \"reason_bump_scans\": " << s.reason_bump_scans << ",\n"
        << "  \"reason_bumps\": " << s.reason_bumps << ",\n"
        << "  \"search_activations\": " << s.search_activations << ",\n"
        << "  \"strengthen_work\": " << s.strengthen_work << ",\n"
        << "  \"ssr_removed\": " << s.ssr_removed << ",\n"
        << "  \"implication_removed\": " << s.implication_removed << ",\n"
        << "  \"binary_failed_units\": " << s.binary_failed_units << ",\n"
        << "  \"probe_work\": " << s.probe_work << ",\n"
        << "  \"probe_attempts\": " << s.probe_attempts << ",\n"
        << "  \"probe_rounds\": " << s.probe_rounds << ",\n"
        << "  \"quotient_reach_removed_variables\": " << s.quotient_reach_removed_variables << ",\n"
        << "  \"quotient_reach_enabled\": " << s.quotient_reach_enabled << ",\n"
        << "  \"reach_minimize_attempts\": " << s.reach_minimize_attempts << ",\n"
        << "  \"reach_minimize_work\": " << s.reach_minimize_work << ",\n"
        << "  \"reach_minimize_removed\": " << s.reach_minimize_removed << ",\n"
        << "  \"split_probe_rounds\": " << s.split_probe_rounds << ",\n"
        << "  \"split_probe_work\": " << s.split_probe_work << ",\n"
        << "  \"split_probe_pairs\": " << s.split_probe_pairs << ",\n"
        << "  \"split_probe_units\": " << s.split_probe_units << ",\n"
        << "  \"split_probe_binaries\": " << s.split_probe_binaries << ",\n"
        << "  \"probe_units\": " << s.probe_units << ",\n"
        << "  \"probe_binaries\": " << s.probe_binaries << ",\n"
        << "  \"subsumed_clauses\": " << s.subsumed_clauses << ",\n"
        << "  \"probed_units\": " << s.probed_units << ",\n"
        << "  \"vivified_clauses\": " << s.vivified_clauses << ",\n"
        << "  \"vivify_attempts\": " << s.vivify_attempts << ",\n"
        << "  \"vivify_work\": " << s.vivify_work << ",\n"
        << "  \"vivify_removed\": " << s.vivify_removed << ",\n"
        << "  \"live_clauses\": " << s.live_clauses << ",\n"
        << "  \"clause_descriptors\": " << s.clause_descriptors << ",\n";
    const auto histogram = [&out](const char* name, const auto& bins, bool last) {
        out << "  \"" << name << "\": [";
        for (std::size_t i = 0; i < bins.size(); ++i) { if (i != 0) out << ", "; out << bins[i]; }
        out << (last ? "]\n" : "],\n");
    };
    histogram("birth_lbd_histogram", s.birth_lbd_histogram, false);
    histogram("reuse_score_histogram", s.reuse_score_histogram, false);
    out << "  \"profile_clock_switches\": " << s.profile_clock_switches << ",\n"
        << "  \"profile_ns\": {";
    for (std::size_t i = 0; i < satsolv::profile_names.size(); ++i) {
        if (i != 0) out << ", ";
        out << "\"" << satsolv::profile_names[i] << "\": " << s.profile_ns[i];
    }
    out << "}\n}\n";
    out.flush();
    if (!out) throw std::runtime_error("stats JSON output failed");
    out.close();
    if (out.fail()) throw std::runtime_error("stats JSON close failed");
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc <= 1) {
            usage(std::cerr);
            return 2;
        }
        std::filesystem::path input;
        std::optional<std::filesystem::path> proof;
        std::optional<std::filesystem::path> stats_json;
        satsolv::SolverConfig config;
        bool show_stats = false, compact = false, hybrid = false, compact_incompatible = false;
        bool modern=false,legacy=false;
        unsigned threads=1;
        std::vector<std::pair<std::string,bool>> modern_features;
        std::optional<satsolv::ReductionSchedule> reduction_override;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--help") { usage(std::cout); return 0; }
            if (arg == "--version") { std::cout << "SatSolv 0.3.0\n"; return 0; }
            if (arg == "--omega-chrono-replay") { config.omega_chrono_replay=true; continue; }
            if (arg == "--omega-analysis") { config.omega_analysis=true; continue; }
            if (arg == "--omega-reason-closure") { config.omega_reason_closure=true; continue; }
            if (arg == "--omega-indexed-watches") { config.omega_indexed_watches=true; continue; }
            if (arg == "--omega-compact-watch-cache") { config.omega_compact_watch_cache=true; continue; }
            if (arg == "--experimental-x-compact") { compact = true; continue; }
            if(arg=="--experimental-x-hybrid"||arg=="--baseline"){hybrid=true;continue;}
            if(arg=="--legacy"){legacy=true;continue;}
            if(arg=="--modern"){modern=true;hybrid=true;continue;}
            if(arg=="--modern-feature"||arg=="--no-modern-feature"||arg=="--modern-reduction"||
                arg=="--threads"||arg=="--modern-inprocess-interval"||arg=="--modern-rephase-interval"||
                arg=="--modern-chrono-gap"||arg=="--modern-pressure-bytes"){
                if(++i>=argc)throw std::invalid_argument("missing value for "+arg);
                const std::string value=argv[i];
                if(arg=="--threads")threads=integer_option<unsigned>(value,arg);
                else if(arg=="--modern-inprocess-interval")config.inprocess_interval=integer_option<std::uint64_t>(value,arg);
                else if(arg=="--modern-rephase-interval")config.rephase_interval=integer_option<std::uint64_t>(value,arg);
                else if(arg=="--modern-chrono-gap")config.chronological_gap=integer_option<int>(value,arg);
                else if(arg=="--modern-pressure-bytes")config.pressure_threshold=integer_option<std::uint64_t>(value,arg);
                else if(arg=="--modern-reduction"){
                    using R=satsolv::ReductionSchedule;
                    if(value=="fixed")reduction_override=R::Fixed;
                    else if(value=="linear")reduction_override=R::Linear;
                    else if(value=="sqrt")reduction_override=R::Sqrt;
                    else if(value=="linear3000")reduction_override=R::Linear3000;
                    else throw std::invalid_argument("unknown reduction schedule");
                }else modern_features.emplace_back(value,arg=="--modern-feature");
                continue;
            }
            if (!arg.empty() && arg[0]=='-' && arg!="--proof" && arg!="--seed" && arg!="--time-limit" && arg!="--stats-json" && arg!="--stats" && arg!="--x-compact-gc-clauses" && arg!="--x-proof-byte-cap" && arg!="--profile-core") compact_incompatible=true;
            if (arg == "--x-compact-gc-clauses" || arg == "--x-proof-byte-cap" || arg == "--x-walk-decision-gap" || arg == "--walk-start-ticks" || arg == "--reach-minimize-start" || arg == "--reach-minimize-budget" || arg == "--split-probe-budget" || arg == "--split-probe-start" || arg == "--walk-budget" || arg == "--walk-start-conflicts" || arg == "--deep-minimize-budget" || arg == "--parity-budget" || arg == "--proof" || arg == "--seed" || arg == "--time-limit" || arg == "--stats-json" || arg == "--reduce-interval" || arg == "--vivify-budget" || arg == "--eliminate-budget" || arg == "--target-window" || arg == "--reason-bump-budget" || arg == "--search-warmup" || arg == "--search-warmup-seconds" || arg == "--strengthen-budget" || arg == "--bva-budget" || arg == "--bva-max-variables" || arg == "--probe-start" || arg == "--probe-budget") {
                if (++i >= argc) throw std::invalid_argument("missing value for " + arg);
                std::string value = argv[i];
                if (arg == "--x-compact-gc-clauses") config.compact_gc_clauses=integer_option<std::uint32_t>(value,arg);
                else if (arg == "--x-proof-byte-cap") config.x_proof_byte_cap=integer_option<std::uint64_t>(value,arg);
                else if (arg == "--proof") proof = std::filesystem::path(value);
                else if (arg == "--seed") config.seed = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--reduce-interval") config.reduce_interval = integer_option<int>(value, arg);
                else if (arg == "--vivify-budget") config.vivify_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--eliminate-budget") config.eliminate_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--strengthen-budget") config.strengthen_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--reach-minimize-start") config.reach_minimize_start = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--reach-minimize-budget") config.reach_minimize_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--split-probe-budget") config.split_probe_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--split-probe-start") config.split_probe_start = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--walk-start-ticks") config.walk_start_ticks = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--walk-budget") config.walk_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--walk-start-conflicts") config.walk_start_conflicts = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--x-walk-decision-gap") config.x_walk_decision_gap = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--deep-minimize-budget") config.deep_minimize_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--parity-budget") config.parity_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--bva-budget") config.bva_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--bva-max-variables") config.bva_max_variables = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--probe-start") config.probe_start = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--probe-budget") config.probe_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--target-window") config.target_window = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--reason-bump-budget") config.reason_bump_budget = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--search-warmup") config.search_warmup = integer_option<std::uint64_t>(value, arg);
                else if (arg == "--search-warmup-seconds") config.search_warmup_seconds = time_option(value);
                else if (arg == "--time-limit") config.time_limit_seconds = time_option(value);
                else stats_json = std::filesystem::path(value);
                continue;
            }
            if (arg == "--no-congruence") { config.congruence = false; continue; }
            if (arg == "--experimental-watched-vivify") { config.watched_vivify = true; continue; }
            if (arg == "--experimental-eliminate") { config.bounded_eliminate = true; continue; }
            if (arg == "--experimental-dynamic-lbd") { config.dynamic_lbd = true; continue; }
            if (arg == "--experimental-fixed-lbd-tier") { config.fixed_lbd_tier = true; continue; }
            if (arg == "--experimental-rank-lbd") { config.rank_lbd = true; continue; }
            if (arg == "--experimental-x-restarts") { config.x_restarts = true; continue; }
            if (arg == "--experimental-x-branch") { config.x_branch = true; continue; }
            if (arg == "--experimental-x-cooperate") { config.x_cooperate = true; config.local_walk = true; continue; }
            if (arg == "--experimental-x-no-feedback") { config.x_no_feedback = true; continue; }
            if (arg == "--experimental-x-retention") { config.x_retention = true; continue; }
            if (arg == "--experimental-x-inprocess") { config.x_inprocess = true; continue; }
            if (arg == "--experimental-specialized-hotpath") { config.specialized_hotpath = true; continue; }
            if (arg == "--experimental-walk-tick-trigger") { config.local_walk = true; config.walk_tick_trigger = true; continue; }
            if (arg == "--experimental-walk-reduced") { config.local_walk = true; config.walk_reduced = true; continue; }
            if (arg == "--experimental-local-walk") { config.local_walk = true; continue; }
            if (arg == "--experimental-target-phases") { config.target_phases = true; continue; }
            if (arg == "--experimental-reason-bump") { config.reason_bump = true; continue; }
            if (arg == "--experimental-recent-use") { config.recent_use = true; continue; }
            if (arg == "--experimental-short-ssr") { config.short_ssr = true; continue; }
            if (arg == "--experimental-implication-strengthen") { config.implication_strengthen = true; continue; }
            if (arg == "--strengthen-keep-activity") { config.strengthen_keep_activity = true; continue; }
            if (arg == "--experimental-split-probe") { config.split_probe = true; continue; }
            if (arg == "--experimental-root-probe") { config.root_probe = true; continue; }
            if (arg == "--experimental-bva") { config.experimental_bva = true; continue; }
            if (arg == "--experimental-bva-multicenter") { config.experimental_bva = true; config.bva_multicenter = true; continue; }
            if (arg == "--experimental-fast-core") { config.fast_core = true; continue; }
            if (arg == "--experimental-fast-bcp") { config.fast_bcp = true; continue; }
            if (arg == "--experimental-quotient-reach") { config.reach_minimize = true; config.quotient_reach = true; continue; }
            if (arg == "--experimental-reach-minimize") { config.reach_minimize = true; continue; }
            if (arg == "--experimental-deep-minimize") { config.deep_minimize = true; continue; }
            if (arg == "--experimental-parity-sparse-hall") { config.parity_sparse_hall = true; config.parity_cardinality = true; config.parity_refutation = true; config.parity_lrat_output = true; config.parity_compact = true; config.parity_locality = true; continue; }
            if (arg == "--experimental-parity-cardinality") { config.parity_cardinality = true; config.parity_refutation = true; config.parity_lrat_output = true; config.parity_compact = true; config.parity_locality = true; continue; }
            if (arg == "--experimental-parity-or-collapse") { config.parity_or_collapse = true; config.parity_refutation = true; config.parity_lrat_output = true; config.parity_compact = true; config.parity_locality = true; continue; }
            if (arg == "--experimental-parity-lrat") { config.parity_refutation = true; config.parity_compact = true; config.parity_locality = true; config.parity_lrat_output = true; continue; }
            if (arg == "--experimental-parity-sliced") { config.parity_refutation = true; config.parity_compact = true; config.parity_locality = true; config.parity_sliced = true; continue; }
            if (arg == "--experimental-parity-locality") { config.parity_refutation = true; config.parity_compact = true; config.parity_locality = true; continue; }
            if (arg == "--experimental-parity-compact") { config.parity_refutation = true; config.parity_compact = true; continue; }
            if (arg == "--experimental-parity") { config.parity_refutation = true; continue; }
            if (arg == "--experimental-literal-cache") { config.fast_bcp = true; config.literal_cache = true; continue; }
            if (arg == "--experimental-simplify") { config.simplify = true; continue; }
            if (arg == "--experimental-binary-minimize") { config.binary_minimize = true; continue; }
            if (arg == "--experimental-clause-decay") { config.clause_decay = 0.999; continue; }
            if (arg == "--no-simplify") { config.simplify = false; continue; }
            if (arg == "--no-binary-minimize") { config.binary_minimize = false; continue; }
            if (arg == "--no-clause-decay") { config.clause_decay = 1.0; continue; }
            if (arg == "--telemetry") { config.telemetry = true; continue; }
            if (arg == "--profile-core") { config.profile_core = true; continue; }
            if (arg == "--stats") { show_stats = true; continue; }
            if (!arg.empty() && arg[0] == '-') throw std::invalid_argument("unknown option: " + arg);
            if (!input.empty()) throw std::invalid_argument("multiple input files supplied");
            input = arg;
        }
        if (input.empty()) throw std::invalid_argument("missing CNF input path");
        require_distinct_paths(input,proof,stats_json);
        if(threads<1||threads>8)throw std::invalid_argument("threads must be in 1..8");
        if(legacy&&(hybrid||compact))throw std::invalid_argument("legacy and Hybrid/Compact are mutually exclusive");
        const bool modern_options=modern||!modern_features.empty()||reduction_override.has_value();
        if(compact&&modern_options)throw std::invalid_argument("modern search requires the general CDCL lane");
        if(!legacy&&!compact&&!hybrid&&!compact_incompatible)hybrid=true;
        if((compact||hybrid)&&compact_incompatible&&!modern_options)
            throw std::invalid_argument("advanced legacy flags require --legacy or --modern");
        const auto prepare_start=std::chrono::steady_clock::now();
        const satsolv::PreparedInput prepared(input);
        const auto& cnf_path=prepared.path();
        const double preparation_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-prepare_start).count();
        if(compact&&hybrid)throw std::invalid_argument("select compact or hybrid, not both");
        if((compact||hybrid)&&(!config.compact_gc_clauses||config.compact_gc_clauses>2000000))throw std::invalid_argument("invalid compact GC interval");
        std::uint64_t estimate=0;
        if(hybrid){
            // Conservative byte estimate of historical input, descriptors,
            // watches and variable arrays. No family names or expected truth.
            std::ifstream in(cnf_path);std::string line;
            bool found=false;
            while(std::getline(in,line)){
                const auto first=line.find_first_not_of(" \t\r\n");
                if(first==std::string::npos||line[first]=='c')continue;
                std::istringstream hs(line.substr(first));std::string p,k,extra;long long v=-1,c=-1;
                if(!(hs>>p>>k>>v>>c)||p!="p"||k!="cnf"||(hs>>extra)||v<0||v>2147483647LL/2||c<0||c>2147483647LL)throw satsolv::ParseError("invalid hybrid DIMACS header");
                const auto bytes=std::filesystem::file_size(cnf_path);
                const auto lim=std::numeric_limits<std::uint64_t>::max();
                const auto fixed=128ULL*static_cast<std::uint64_t>(v)+112ULL*static_cast<std::uint64_t>(c);
                estimate=bytes>(lim-fixed)/2?lim:fixed+2*bytes;
                found=true;break;
            }
            if(!found)throw satsolv::ParseError("missing hybrid DIMACS header");
            compact=estimate>=1536ULL*1024*1024;
            if(!config.x_proof_byte_cap)config.x_proof_byte_cap=2ULL*1024*1024*1024;
            if(!compact)satsolv::apply_qualified_profile(config);
        }
        if(!compact){
            if(modern)satsolv::apply_modern_profile(config);
            for(const auto& [name,enabled]:modern_features)satsolv::set_modern_feature(config,name,enabled);
            if(reduction_override){
                config.modern_reduction=*reduction_override;
                if(*reduction_override==satsolv::ReductionSchedule::Fixed)config.modern_pressure=false;
            }
        }else if(modern_options){
            std::cerr<<"c modern CDCL features skipped: memory-admitted Compact route\n";
        }
        if(config.omega_chrono_replay&&(compact||!config.chronological))throw std::invalid_argument("incremental replay requires chronological general lane");
        if(config.omega_indexed_watches&&compact&&!hybrid)throw std::invalid_argument("indexed watches require general lane or Hybrid");
        if(config.omega_compact_watch_cache&&!compact&&!hybrid)throw std::invalid_argument("watch cache requires Compact or Hybrid");
        // Profiling is diagnostic only and available in both native lanes.
        double parse_seconds=preparation_seconds;
        satsolv::SolveOutput result=[&](){
            if(compact){
                auto r=satsolv::solve_compact(cnf_path,config,proof);
                r.stats.portfolio_threads=1;
                return r;
            }
            const auto parse_start=std::chrono::steady_clock::now();
            const satsolv::Formula formula=satsolv::parse_dimacs(cnf_path);
            parse_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-parse_start).count();
            return satsolv::solve_portfolio(formula,config,threads,proof);
        }();
        if(hybrid){result.stats.hybrid_route=compact?2:1;result.stats.hybrid_estimated_bytes=estimate;}
        // Recheck after proof creation (including aliases resolved only after
        // creation on case-insensitive filesystems). Do not publish a result
        // before successful completion of requested certificate/telemetry IO.
        require_distinct_paths(input,proof,stats_json);
        if (stats_json) write_stats_json(*stats_json, result, parse_seconds, config.seed);
        if (result.result == satsolv::SolveResult::Sat) {
            std::cout << "s SATISFIABLE\n";
            std::cout << "v";
            std::size_t column = 1;
            for (int lit : result.model) {
                const std::string token = " " + std::to_string(lit);
                if (column + token.size() > 78) {
                    std::cout << " 0\nv";
                    column = 1;
                }
                std::cout << token;
                column += token.size();
            }
            std::cout << " 0\n";
        } else if (result.result == satsolv::SolveResult::Unsat) {
            std::cout << "s UNSATISFIABLE\n";
        } else {
            std::cout << "s UNKNOWN\n";
        }

        if (show_stats) {
            const auto& s = result.stats;
            std::cerr << std::fixed << std::setprecision(6)
                      << "c parse_seconds " << parse_seconds << "\n"
                      << "c solve_seconds " << s.solve_seconds << "\n"
                      << "c conflicts " << s.conflicts << "\n"
                      << "c decisions " << s.decisions << "\n"
                      << "c propagations " << s.propagations << "\n"
                      << "c restarts " << s.restarts << "\n"
                      << "c learnt_clauses " << s.learnt_clauses << "\n"
                      << "c deleted_learnt_clauses " << s.deleted_learnt_clauses << "\n"
                      << "c max_trail " << s.max_trail << "\n"
                      << "c proof_bytes " << s.proof_bytes << "\n";
        }
        if (result.result == satsolv::SolveResult::Sat) return 10;
        if (result.result == satsolv::SolveResult::Unsat) return 20;
        return 0;
    } catch (const satsolv::ParseError& e) {
        std::cerr << "c PARSE_ERROR: " << e.what() << "\n";
        return 2;
    } catch (const std::invalid_argument& e) {
        std::cerr << "c USAGE_ERROR: " << e.what() << "\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "c INTERNAL_ERROR: " << e.what() << "\n";
        return 3;
    }
}

