#pragma once
#include "satsolv/local_walk.hpp"
#include "satsolv/congruence.hpp"

namespace satsolv {
struct ReducedWalkResult {
    bool found=false;
    std::vector<int> model;
    std::uint64_t elimination_work=0, eliminated=0, reduced_clauses=0;
    std::uint64_t walk_work=0, flips=0, validation_work=0;
    bool rejected=false;
};
// Optional quotient must be a congruence result of the original formula.
// No proof callback, no mutation of the CDCL database. The final gate
// accepts only an independently checked original-variable model.
ReducedWalkResult walk_reduced_model(const Formula& original,const CongruenceResult* quotient,
    const std::vector<std::int8_t>& phase,std::uint64_t seed,
    std::uint64_t eliminate_budget,std::uint64_t walk_budget,
    const std::function<bool()>& interrupted);
}
