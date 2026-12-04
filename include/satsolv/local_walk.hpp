#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>

namespace satsolv {
struct LocalWalkResult {
    bool found=false;
    std::vector<int> model;
    std::uint64_t work=0, flips=0, initial_unsat=0, best_unsat=0, fixed=0;
};
// A separately instantiated walker captures the best complete phase.
struct WalkHintResult {
    LocalWalkResult walk;
    std::vector<std::int8_t> phase;
};
WalkHintResult walk_model_hint(const Formula&,const std::vector<std::int8_t>&,
    std::uint64_t seed,std::uint64_t budget,const std::function<bool()>& interrupted);
struct ExactCoverResult {
    LocalWalkResult walk;
    bool eligible=false, exhausted=false, hint_found=false, restricted_found=false;
    std::uint64_t nodes=0, decisions=0, forced=0, exclusions=0, backtracks=0;
    std::uint64_t attempts=0, candidates=0, restricted_fixed=0, hint_work=0, hint_best=0;
    std::uint64_t min_uncovered=0;
};
// Exact feasibility search on a recognized covering/conflict subsystem.
// Even exhaustive failure is private: no global UNSAT or proof mutation.
ExactCoverResult exact_cover(const Formula&,const std::vector<std::int8_t>&,
    std::uint64_t seed,std::uint64_t budget,bool guided,
    const std::function<bool()>& interrupted,const std::function<bool()>& hint_interrupted);
// SAT-only lane: original-CNF model or no claim. No CDCL state is mutated.
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted);
}
