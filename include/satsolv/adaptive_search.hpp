#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace satsolv {
// Heuristic-only controller. Fixed-point, deterministic, bounded state.
// No formula identity, expected answer, proof or assignment enters a policy.
class AdaptiveSearch {
    std::uint64_t fast_=0, slow_=0, age_=0;
    std::size_t best_=0, last_=0;
    bool stable_=false, initialized_=false;
public:
    bool stable() const noexcept { return stable_; }
    void observe(int lbd, std::size_t trail) noexcept {
        const auto v=256ULL*static_cast<std::uint64_t>(std::max(1,lbd));
        if(!initialized_){ fast_=slow_=v; initialized_=true; }
        else { fast_=(fast_*15+v)/16; slow_=(slow_*255+v)/256; }
        if(age_<8192) ++age_;
        best_=std::max(best_,trail); last_=trail;
    }
    bool restart_due(std::uint64_t since,std::uint64_t legacy) const noexcept {
        if(stable_) return since>=std::clamp<std::uint64_t>(legacy,512,8192);
        return since>=1024 || (since>=64 && initialized_ && fast_*100>slow_*115);
    }
    // Mode transitions occur only at legal root restarts. Long phases are
    // bounded; quality and trail deterioration can shorten stable phases.
    bool restarted() noexcept {
        const bool change=stable_
            ? (age_>=8192 || (age_>=2048 && fast_*100>slow_*125 && last_<best_/2))
            : (age_>=2048);
        if(change){ stable_=!stable_; age_=0; best_=last_=0; }
        return change;
    }
    double decay() const noexcept { return stable_ ? 0.97 : 0.85; }
};
}
