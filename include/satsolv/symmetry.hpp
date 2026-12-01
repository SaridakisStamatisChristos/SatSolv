#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>

namespace satsolv {
struct SymmetryResult {
    Formula formula;
    std::vector<int> representatives;
    std::uint64_t work=0, attempts=0, symmetries=0, moved_variables=0, proof_clauses=0;
};
// Bounded, exact positive-variable involution detection and lex restriction.
// Representatives map each input variable to a variable of the final CNF.
// Only independently verified automorphisms may produce proof additions.
SymmetryResult break_symmetries(const Formula& input, std::uint64_t budget,
    std::uint64_t max_rounds, const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted);
void restore_symmetry_model(std::vector<int>& model, const std::vector<int>& representatives);
}
