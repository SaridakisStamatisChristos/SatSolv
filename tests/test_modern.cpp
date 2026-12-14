#include "satsolv/solver.hpp"
#include <cassert>
#include <algorithm>
#include <limits>
#include <iostream>
namespace satsolv {
struct SolverSearchTestAccess {
    static bool model_ok(const Formula& f,const std::vector<int>& m){
        for(const auto& row:f.clauses){
            bool ok=false;
            for(int l:row){const int v=l<0?-l:l;ok=ok||m[static_cast<std::size_t>(v-1)]==l;}
            if(!ok)return false;
        }
        return true;
    }
    static void retention(){
        using R=ReductionSchedule;using U=std::uint64_t;
        assert(Solver::reduction_gap(R::Linear,0)==2000);
        assert(Solver::reduction_gap(R::Linear,190)==59000);
        assert(Solver::reduction_gap(R::Sqrt,399)==20000);
        assert(Solver::reduction_gap(R::Linear3000,10)==6000);
        assert(Solver::reduction_gap(R::Linear,std::numeric_limits<U>::max())==std::numeric_limits<U>::max());
        for(bool pressure:{false,true}){
            SolverConfig cfg;cfg.modern_reduction=R::Linear;cfg.modern_pressure=pressure;cfg.pressure_threshold=1;
            Solver s(cfg);s.reset(32);
            const int core=s.add_clause({1,2,3},true,2);
            const int mid=s.add_clause({1,2,4},true,5);
            const int stale=s.add_clause({1,2,5},true,6);
            const int locked=s.add_clause({1,2,6},true,9);
            const int binary=s.add_clause({1,7},true,9);
            s.clauses_[static_cast<std::size_t>(stale)].used=false;
            s.clauses_[static_cast<std::size_t>(stale)].activity=100;
            s.clauses_[static_cast<std::size_t>(locked)].reason_refs=1;
            for(int v=8;v<15;++v){
                const int id=s.add_clause({1,2,v},true,8);
                s.clauses_[static_cast<std::size_t>(id)].activity=static_cast<double>(v);
            }
            s.stats_.conflicts=2000;s.advance_reduction();
            assert(s.next_reduce_==4300&&s.stats_.next_reduction==4300);
            assert(s.stats_.reductions==1&&s.stats_.tier_demotions==1);
            assert(s.stats_.deleted_learnt_clauses==(pressure?6U:4U));
            assert(s.stats_.pressure_reductions==static_cast<U>(pressure));
            for(int id:{core,mid,stale,locked,binary})assert(!s.clauses_[static_cast<std::size_t>(id)].deleted);
            assert(s.clauses_[static_cast<std::size_t>(stale)].tier==2);
            s.stats_.conflicts=std::numeric_limits<U>::max()-1;s.advance_reduction();
            assert(s.next_reduce_==std::numeric_limits<U>::max());
            s.reset(32);assert(s.next_reduce_==2000&&s.stats_.tier_demotions==0);
        }
    }
    static void chronological(){
        SolverConfig cfg;cfg.chronological=true;cfg.literal_cache=true;cfg.fast_bcp=true;
        Solver s(cfg);s.reset(16);
        const int reason=s.add_clause({-1,3},false);
        s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(1,-1));
        s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(2,-1));
        assert(s.propagate()==-1&&s.levels_[3]==1);
        s.cancel_until(1);
        assert(s.value_lit(3)==1&&s.value_lit(2)<0&&s.clauses_[static_cast<std::size_t>(reason)].reason_refs==1);
        assert(s.propagate()==-1&&s.stats_.chrono_retained==1);
        s.cancel_until(0);
        assert(s.value_lit(3)<0&&s.clauses_[static_cast<std::size_t>(reason)].reason_refs==0);
        s.reset(16);
        for(int v=1;v<=12;++v){s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(v,-1));}
        const int conflict=s.add_clause({-1,-12},false);
        std::vector<int> learnt;int jump=0;
        s.analyze(conflict,learnt,jump);
        assert(jump==1&&learnt[0]==-12);
        s.cancel_until(11);
        const int id=s.add_clause(learnt,true,2);assert(s.enqueue(-12,id));
        assert(s.levels_[12]==1);
        s.cancel_until(1);assert(s.value_lit(-12)==1&&s.value_lit(2)<0);
        assert(s.propagate()==-1);
        s.cancel_until(0);assert(s.value_lit(-12)<0);
    }
    static void ordering(){
        SolverConfig cfg;cfg.vmtf=true;cfg.rephase=true;cfg.trail_reuse=true;
        Solver s(cfg);s.reset(8);
        s.bump_variable(4);assert(s.pick_branch_lit()==4);
        s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(4,-1));
        s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(1,-1));
        s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(2,-1));
        assert(s.restart_level()==2);
        s.cancel_until(0);s.best_phase_.assign(9,0);s.original_phase_.assign(9,1);
        s.walker_phase_.assign(9,0);s.walker_phase_[2]=1;
        s.apply_rephase();assert(s.saved_phase_[1]==0);
        s.apply_rephase();assert(s.saved_phase_[1]==1);
        s.apply_rephase();assert(s.saved_phase_[1]==0);
        s.apply_rephase();assert(s.saved_phase_[2]==1&&s.stats_.rephases==4);
    }
    static void locality(){
        Solver s;s.reset(8);
        s.add_clause({5,6,7},false);s.add_clause({1,2,3},false);s.add_clause({3,4,8},true,3);
        std::vector<std::vector<int>> before;
        for(const auto& c:s.clauses_){std::vector<int> row;for(std::size_t k=0;k<c.size;++k)row.push_back(s.clause_lit(c,k));before.push_back(row);}
        s.repack_literals();
        assert(s.stats_.locality_repacks==1&&s.stats_.locality_literals==9);
        for(std::size_t i=0;i<before.size();++i)
            for(std::size_t k=0;k<before[i].size();++k)assert(s.clause_lit(s.clauses_[i],k)==before[i][k]);
    }
    static void preprocessing(){
        const Formula wide{200001,{{1,2},{1,2,4},{-1,2,3},{-3,5}}};
        const auto emit=[](const std::vector<int>&){};
        const auto stop=[](){return false;};
        auto reduced=eliminate_bounded(wide,8000000,emit,stop,true);
        assert(reduced.applied&&reduced.workspace_estimate>0&&reduced.subsumed>0&&reduced.ssr_removed>0);
        assert(!eliminate_bounded(wide,8000000,emit,stop,true,1024).applied);
        const Formula f{6,{{1,2},{-1,2},{2,3},{-3,4},{5},{-5,6}}};
        SolverConfig cfg;cfg.congruence=false;cfg.modern_inprocess=true;
        Solver s(cfg);s.reset(f.variables);
        for(const auto& c:f.clauses)s.add_clause(c,false);
        std::vector<Elimination> extension;
        assert(s.root_inprocess(extension)==-1&&s.stats_.inprocess_rounds==1&&!extension.empty());
        Formula live;live.variables=f.variables;
        for(const auto& c:s.clauses_)if(!c.deleted){
            std::vector<int> row;for(std::size_t k=0;k<c.size;++k)row.push_back(s.clause_lit(c,k));
            live.clauses.push_back(std::move(row));
        }
        auto r=Solver().solve(live);assert(r.result==SolveResult::Sat);
        extend_model(r.model,extension);assert(model_ok(f,r.model));
        cfg={};cfg.congruence=false;apply_modern_profile(cfg);
        Solver modern(cfg);
        for(int i=0;i<4;++i){
            auto a=modern.solve(f);assert(a.result==SolveResult::Sat&&model_ok(f,a.model));
            const Formula u{2,{{1,2},{1,-2},{-1,2},{-1,-2}}};
            assert(modern.solve(u).result==SolveResult::Unsat);
        }
    }
};
}
int main(){
    satsolv::SolverSearchTestAccess::retention();
    satsolv::SolverSearchTestAccess::chronological();
    satsolv::SolverSearchTestAccess::ordering();
    satsolv::SolverSearchTestAccess::locality();
    satsolv::SolverSearchTestAccess::preprocessing();
    std::cout<<"PASS modern policy, chronological trail, restart reuse, VMTF/rephase, locality, BVE/SSR/inprocessing\n";
}
