#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
namespace satsolv {
struct SweepResult {
    std::uint64_t work=0, samples=0, attempts=0;
    std::vector<std::pair<int,int>> equivalences;
    std::vector<std::vector<int>> additions;
};
// Clausal equivalence candidates from deterministic partial-propagation
// signatures. Both directions must have a concrete RUP derivation, possibly
// via a single bounded split. Nothing is emitted from an incomplete proof.
SweepResult sweep_equivalences(const Formula&,std::uint64_t budget,
                               const std::function<bool()>& interrupted);
}
