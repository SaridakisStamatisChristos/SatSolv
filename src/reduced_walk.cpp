#include "satsolv/reduced_walk.hpp"
#include "satsolv/simplifier.hpp"
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace satsolv {
namespace {
std::size_t magnitude(int l){
    return static_cast<std::size_t>(l<0?-static_cast<std::int64_t>(l):l);
}
bool valid_model(const Formula& original,const std::vector<int>& model,
                 ReducedWalkResult& out,const std::function<bool()>& stop){
    if(model.size()!=static_cast<std::size_t>(original.variables)||stop())return false;
    auto charge=[&](){
        ++out.validation_work;
        return (out.validation_work&4095U)!=0U||!stop();
    };
    for(std::size_t i=0;i<model.size();++i)
        if(!charge()||magnitude(model[i])!=i+1)return false;
    for(const auto& row:original.clauses){
        if(!charge())return false;
        bool sat=false;
        for(int l:row){
            if(!charge())return false;
            const auto v=magnitude(l);
            if(!v||v>model.size())return false;
            if(model[v-1]==l){sat=true;break;}
        }
        if(!sat)return false;
    }
    return !stop();
}
}
ReducedWalkResult walk_reduced_model(const Formula& original,const CongruenceResult* quotient,
    const std::vector<std::int8_t>& phase,std::uint64_t seed,
    std::uint64_t eliminate_budget,std::uint64_t walk_budget,
    const std::function<bool()>& interrupted){
    ReducedWalkResult out;
    if(!eliminate_budget||!walk_budget||original.variables<0||original.variables>200000||
       original.clauses.size()>1000000||interrupted())return out;
    const bool use_quotient=quotient&&quotient->applied;
    const Formula& core=use_quotient?quotient->formula:original;
    if(core.variables!=original.variables||core.clauses.size()>1000000)return out;
    if(use_quotient){
        if(quotient->representatives.size()!=static_cast<std::size_t>(original.variables)+1)return out;
        for(std::size_t i=1;i<quotient->representatives.size();++i){
            const auto v=magnitude(quotient->representatives[i]);
            if(!v||v>static_cast<std::size_t>(original.variables))return out;
            if((i&4095U)==0U&&interrupted())return out;
        }
    }
    // Existing bounded Davis-Putnam elimination operates on a private copy.
    // Charge its existing deterministic budget, reject overlarge raw input,
    // and keep the original wall deadline. Never log its resolvents.
    std::uint64_t raw=0;
    for(const auto& row:core.clauses){
        if(row.empty()||row.size()>2000000-raw)return out;
        raw+=row.size();
        for(int l:row){
            const auto v=magnitude(l);
            if(!v||v>static_cast<std::size_t>(core.variables))return out;
            if((++out.validation_work&4095U)==0U&&interrupted())return out;
        }
    }
    if(interrupted())return out;
    auto reduced=eliminate_bounded(core,eliminate_budget,[](const std::vector<int>&){},interrupted);
    out.elimination_work=reduced.elimination_work;
    out.eliminated=reduced.eliminations.size();
    if(interrupted())return out;
    const Formula& target=reduced.applied?reduced.formula:core;
    out.reduced_clauses=target.clauses.size();
    if(out.eliminated==0&&(!use_quotient||core.clauses.size()>=original.clauses.size()))return out;
    auto walk=walk_model(target,phase,seed,walk_budget,interrupted);
    out.walk_work=walk.work;out.flips=walk.flips;
    if(!walk.found||interrupted())return out;
    try{
        if(reduced.applied)extend_model(walk.model,reduced.eliminations);
        if(use_quotient)restore_equivalent_model(walk.model,quotient->representatives);
    }catch(const std::logic_error&){out.rejected=true;return out;}
    if(!valid_model(original,walk.model,out,interrupted)){
        out.rejected=true;return out;
    }
    out.model=std::move(walk.model);out.found=true;
    return out;
}
}
