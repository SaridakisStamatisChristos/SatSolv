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
// Conflict-feasible covering lane: recognizes an exact structural class
// from clauses, not instance identity. Failure has no UNSAT semantics.
struct CoverWalkResult {
    LocalWalkResult walk;
    bool eligible=false;
    std::uint64_t moves=0, evictions=0, restarts=0, candidates=0;
};
CoverWalkResult cover_walk(const Formula&,const std::vector<std::int8_t>& phase,
    std::uint64_t seed,std::uint64_t budget,const std::function<bool()>& interrupted);
// SAT-only lane: original-CNF model or no claim. No CDCL state is mutated.
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted);
}
