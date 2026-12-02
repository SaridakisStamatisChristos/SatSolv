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
// SAT-only lane: original-CNF model or no claim. No CDCL state is mutated.
LocalWalkResult walk_model(const Formula& formula,const std::vector<std::int8_t>& phase,
                           std::uint64_t seed,std::uint64_t budget,
                           const std::function<bool()>& interrupted);
}
