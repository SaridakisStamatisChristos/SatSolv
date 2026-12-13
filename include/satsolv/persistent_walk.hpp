#pragma once
#include "satsolv/local_walk.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace satsolv {
// A private SAT-only search session. State survives budget slices. No learned
// clause, partial assignment or unsuccessful result is asserted into CDCL.
class PersistentWalk {
    const Formula& original_;
    std::uint64_t seed_, work_=0, flips_=0, initial_=0, best_=0, revision_=0;
    bool ready_=false, rejected_=false;
    std::vector<std::vector<int>> clauses_;
    std::vector<std::vector<std::uint32_t>> occurrence_;
    std::vector<std::uint8_t> values_;
    std::vector<std::int8_t> best_phase_;
    std::vector<std::uint32_t> count_, pos_, bad_;
    std::uint64_t random() noexcept;
    void add_bad(std::uint32_t);
    void remove_bad(std::uint32_t);
    bool init(const std::vector<std::int8_t>&,std::uint64_t,const std::function<bool()>&);
    bool charge(std::uint64_t,std::uint64_t) noexcept;
public:
    explicit PersistentWalk(const Formula& f,std::uint64_t seed):original_(f),seed_(seed){}
    LocalWalkResult advance(const std::vector<std::int8_t>&,std::uint64_t absolute_cap,const std::function<bool()>&);
    const std::vector<std::int8_t>& hint() const noexcept { return best_phase_; }
    std::uint64_t revision() const noexcept { return revision_; }
    std::uint64_t work() const noexcept { return work_; }
    bool finished() const noexcept { return rejected_; }
    bool charge_feedback(std::uint64_t cap) noexcept {return charge(best_phase_.size(),cap);}
};
}
