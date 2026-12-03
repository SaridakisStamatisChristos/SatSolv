#pragma once
#include "satsolv/parser.hpp"
#include <cstdint>
#include <functional>
#include <vector>
#include <utility>
#include <cstddef>
#include <filesystem>

namespace satsolv {
struct ParityResult {
    bool refuted=false;
    int proof_variables=0;
    std::uint64_t work=0, equations=0, dependency_rows=0, extensions=0;
    std::uint64_t attempted_records=0, attempted_literals=0, pruned_records=0;
    std::uint64_t collapsed_pairs=0, collapsed_clauses=0;
    std::uint64_t cardinality_rows=0, cardinality_columns=0, cardinality_kind=0;
    std::uint64_t resolution_work=0, resolution_pivots=0, resolution_refuted=0;
    unsigned abort_reason=0;
    std::vector<std::vector<int>> proof;
    std::vector<std::pair<std::size_t,std::size_t>> deletions;
    std::vector<std::vector<int>> hints;
};
// Only a fully constructed extended-resolution contradiction is accepted.
// No SAT or UNSAT conclusion from incomplete clause recognition or a budget stop.
ParityResult refute_parity(const Formula& formula,std::uint64_t budget,
    const std::function<bool()>& interrupted,bool compact=false,bool lrat=false,bool locality=false,bool sliced=false);
ParityResult refute_or_collapse(const Formula& formula,std::uint64_t budget,const std::function<bool()>& interrupted);
ParityResult refute_cardinality(const Formula& formula,std::uint64_t budget,const std::function<bool()>& interrupted,bool sparse_hall=false);
// Transactional bounded-width Davis-Putnam refutation; RUP-only LRAT.
ParityResult refute_resolution(const Formula& formula,std::uint64_t budget,const std::function<bool()>& interrupted);
std::uint64_t write_parity_lrat(const ParityResult& result,std::size_t original_clauses,const std::filesystem::path& output);
}
