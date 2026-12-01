#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>

namespace satsolv {
struct LocalSearchResult {
    bool found = false;
    std::uint64_t work = 0, flips = 0, restarts = 0;
    std::uint64_t best_unsat = 0;
    std::vector<int> model;
};

// A SAT-only search. On exhaustion, interruption, or a contradiction
// under fixed roots, return no model, never an UNSAT conclusion.
LocalSearchResult local_search(const Formula& formula,
    const std::vector<std::int8_t>& fixed,
    const std::vector<std::int8_t>& phase,
    bool warm, std::uint64_t seed, std::uint64_t budget,
    const std::function<bool()>& interrupted);
}
