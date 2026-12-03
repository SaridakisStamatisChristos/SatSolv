#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>
namespace satsolv {
struct LearnedFactorPlan {
    std::uint64_t work=0;
    int fresh=0;
    std::vector<std::size_t> removed;
    std::vector<std::vector<int>> definition, shortened;
};
// Eligible input rows are live, unlocked, unassigned learned clauses.
// A positive fresh variable represents a recurring disjunction of two literals.
LearnedFactorPlan plan_learned_factor(int variables,const std::vector<std::vector<int>>& rows,
    std::uint64_t budget,const std::function<bool()>& interrupted);
}
