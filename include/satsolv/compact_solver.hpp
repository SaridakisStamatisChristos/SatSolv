#pragma once
#include "satsolv/solver.hpp"
namespace satsolv {
SolveOutput solve_compact(const std::filesystem::path&, const SolverConfig&,
                          const std::optional<std::filesystem::path>&);
}
