#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>
namespace satsolv {
struct FunctionalResult {
    Formula formula;
    bool applied=false;
    std::uint64_t work=0, definitions=0, compositions=0, equivalences=0, units=0, proof_clauses=0;
};
FunctionalResult functional_cuts(const Formula& input,std::uint64_t budget,
    const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted);
}
