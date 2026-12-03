#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>

namespace satsolv {
struct LocalWalkOptions {
    bool cached_scores=false, feedback=false, pair_moves=false;
    // Audit-only exact oracle; not part of the production CLI.
    bool audit_scores=false;
    std::uint64_t pair_stale=256;
    bool progressive=false;
    bool repair=false, probabilistic=false;
};
struct LocalWalkResult {
    bool found=false;
    std::vector<int> model;
    std::vector<std::int8_t> best_phase;
    std::uint64_t repair_work=0, repair_attempts=0, repair_found=0, repair_variables=0;
    std::uint64_t activation_rounds=0, activated_clauses=0;
    std::uint64_t hint_unsat=0, score_checks=0, pair_attempts=0, pair_moves=0;
    std::uint64_t work=0, flips=0, initial_unsat=0, best_unsat=0, fixed=0;
};
// SAT-only exact neighborhood repair; no global UNSAT claim.
LocalWalkResult repair_model(const Formula&,const std::vector<std::int8_t>&,
    std::uint64_t budget,const std::function<bool()>& interrupted);
// SAT-only lane: original-CNF model or no claim. No CDCL state is mutated.
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted,LocalWalkOptions options={},
                           const std::function<bool()>& repair_interrupted={});
}
