#include "satsolv/solver.hpp"
#include "satsolv/local_walk.hpp"

namespace satsolv {
// Separate translation unit deliberately keeps this cold-path implementation
// out of Solver::solve's search loop in the ordinary non-LTO build.
LocalWalkResult Solver::reduced_walk(const Formula& formula,const SimplifyResult& simplified,
    const SimplifyResult& eliminated,const CongruenceResult& congruent,
    const std::function<bool()>& stop,const std::function<bool()>& walk_stop){
    LocalWalkResult walk;
    // Private live irredundant snapshot, preserving
    // signed representative and elimination coordinates.
    Formula reduced;reduced.variables=nvars_;
    const auto cap=config_.walk_budget/4;
    auto charge=[&](std::uint64_t n){if(n>cap-stats_.walk_snapshot_work)return false;stats_.walk_snapshot_work+=n;return !stop();};
    bool complete=nvars_<=1000000&&clauses_.size()<=2000000;
    std::uint64_t lits=0;
    if(complete)for(const auto& c:clauses_){
        if(!charge(1)){complete=false;break;}
        if(c.deleted||c.learnt)continue;
        if(c.size>8000000-lits||!charge(c.size)){complete=false;break;}
        lits+=c.size;std::vector<int> row;row.reserve(c.size);bool satisfied=false;
        for(std::size_t k=0;k<c.size;++k){
            const int l=clause_lit(c,k);const auto v=static_cast<std::size_t>(var(l));
            if(assigns_[v]>=0&&levels_[v]==0){if(value_lit(l)==1){satisfied=true;break;}}
            else row.push_back(l);
        }
        if(!satisfied)reduced.clauses.push_back(std::move(row));
    }
    if(complete)for(int v=1;v<=nvars_;++v){
        if(!charge(1)){complete=false;break;}
        const auto idx=static_cast<std::size_t>(v);
        if(assigns_[idx]>=0&&levels_[idx]==0)reduced.clauses.push_back({assigns_[idx]?v:-v});
    }
    const auto remaining=config_.walk_budget-stats_.walk_snapshot_work;
    if(!complete){
        walk=walk_model(formula,saved_phase_,config_.seed,remaining,stop);
    }else{
        ++stats_.walk_reduced_rounds;
        walk=walk_model(reduced,saved_phase_,config_.seed,remaining-remaining/4,walk_stop);
        if(walk.found){
            auto left=remaining-walk.work;const auto before=left;
            auto reserve=[&](std::uint64_t n){if(n>left)return false;left-=n;return !stop();};
            bool valid=walk.model.size()==static_cast<std::size_t>(nvars_)&&reserve(walk.model.size());
            for(const auto* pass:{&simplified,&eliminated}){
                if(!valid||!pass->applied)continue;
                valid=reserve(2*walk.model.size());
                for(const auto& e:pass->eliminations){
                    if(!valid||!reserve(1)){valid=false;break;}
                    for(const auto& c:e.parents)if(!reserve(1+c.size())){valid=false;break;}
                }
                if(valid)extend_model(walk.model,pass->eliminations);
            }
            if(valid&&congruent.applied){
                valid=reserve(2*walk.model.size());
                if(valid)restore_equivalent_model(walk.model,congruent.representatives);
            }
            if(valid){
                walk.model.resize(static_cast<std::size_t>(formula.variables));
                ++stats_.walk_original_checks;
                for(const auto& row:formula.clauses){
                    if(!reserve(1+row.size())){valid=false;break;}
                    bool sat=false;for(int l:row)if(walk.model[static_cast<std::size_t>(var(l)-1)]==l){sat=true;break;}
                    if(!sat){valid=false;break;}
                }
            }
            if(!valid||stop()){walk.found=false;walk.model.clear();++stats_.walk_rejected_models;}
            walk.work+=before-left;
        }
    }
    walk.work+=stats_.walk_snapshot_work;
    return walk;
}
}
