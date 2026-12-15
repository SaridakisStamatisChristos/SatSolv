#include "satsolv/solver.hpp"
#include <cassert>
#include <algorithm>
#include <limits>
#include <iostream>
#include <random>
#include <set>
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
    static void omega_replay(){
        SolverConfig cfg;cfg.chronological=true;cfg.literal_cache=true;cfg.fast_bcp=true;
        cfg.omega_indexed_watches=true;cfg.omega_chrono_replay=true;
        Solver s(cfg);s.reset(12);
        for(const auto& c:std::vector<std::vector<int>>{{1},{-1,2},{-3,4},{-5,6}})s.add_clause(c,false);
        auto decide=[&](int l){s.trail_lim_.push_back(s.trail_.size());assert(s.enqueue(l,-1));};
        assert(s.propagate()==-1&&s.trail_.size()==2);
        decide(3);assert(s.propagate()==-1&&s.trail_.size()==4);
        decide(5);assert(s.propagate()==-1&&s.trail_.size()==6);
        s.cancel_until(1);assert(s.qhead_==4&&s.trail_.size()==4);
        const auto before=s.stats_.propagations;
        assert(s.propagate()==-1&&s.stats_.propagations==before);
        s.cancel_until(0);assert(s.qhead_==2&&s.trail_.size()==2&&s.stats_.omega_replay_skipped==6);
        // A new binary watches a previously false root literal. It must
        // invalidate the old prefix, even if inserted at a deeper depth.
        decide(3);assert(s.propagate()==-1);
        decide(5);assert(s.propagate()==-1);
        s.add_clause({-1,7},false);
        s.cancel_until(1);assert(s.qhead_==0);
        assert(s.propagate()==-1&&s.value_lit(7)==1&&s.levels_[7]==0);
        assert(s.stats_.omega_replay_invalidations>0);
        s.cancel_until(0);assert(s.propagate()==-1&&s.value_lit(7)==1);
        // Insert immediately after a certified rewind, without another
        // cancellation. A fresh false watch must be reconsidered now.
        decide(3);assert(s.propagate()==-1);
        s.cancel_until(0);assert(s.qhead_>0);
        s.add_clause({-1,8},false);assert(s.qhead_==0);
        assert(s.propagate()==-1&&s.value_lit(8)==1);
        decide(3);assert(s.propagate()==-1);
        s.cancel_until(0);const auto prefix=s.qhead_;assert(prefix>0);
        const int asserted=s.add_clause({9,-1},true,2,true);
        assert(s.qhead_==prefix&&s.enqueue(9,asserted));
        assert(s.propagate()==-1&&s.value_lit(9)==1);
        // No checkpoint may be created by an unfinished/budgeted pass.
        s.reset(12);s.add_clause({-1,3},false);
        decide(1);decide(2);assert(s.propagate()==-1&&s.levels_[3]==1);
        s.cancel_until(1);assert(s.qhead_==0&&s.value_lit(3)==1);
        assert(s.propagate()==-1);
        s.omega_replay_epoch_=std::numeric_limits<std::uint64_t>::max();
        s.add_clause({-3,4},false);
        assert(s.omega_replay_epoch_==1&&s.omega_replay_checkpoints_.empty());
        s.cancel_until(0);assert(s.qhead_==0);
        s.reset(12);assert(s.stats_.omega_replay_skipped==0&&s.omega_replay_checkpoints_.empty());
    }
    static void omega_replay_differential(){
        std::mt19937 rng(0xA4C0DE);std::uint64_t skipped=0;
        for(int trial=0;trial<120;++trial){
            SolverConfig a;a.chronological=true;a.literal_cache=true;a.fast_bcp=true;
            a.omega_indexed_watches=(trial%2)==0;
            SolverConfig b=a;b.omega_chrono_replay=true;
            Solver x(a),y(b);constexpr int n=18;x.reset(n);y.reset(n);
            for(int j=0;j<35;++j){
                std::vector<int> c;std::set<int> used;
                const auto width=static_cast<std::size_t>(2+rng()%4);
                while(c.size()<width){const int v=1+static_cast<int>(rng()%n);if(used.insert(v).second)c.push_back((rng()&1U)?v:-v);}
                assert(x.add_clause(c,false)==y.add_clause(c,false));
            }
            auto check_closed=[](const Solver& z){
                for(const auto& c:z.clauses_)if(!c.deleted){
                    bool sat=false;int free=0;
                    for(std::size_t k=0;k<c.size;++k){
                        const int v=z.value_lit(z.clause_lit(c,k));sat|=v==1;free+=v<0;
                    }
                    assert(sat||free>=2);
                }
            };
            auto fix=[&](){
                const int u=x.propagate(),v=y.propagate();
                assert((u>=0)==(v>=0));
                if(u==-1&&v==-1){assert(x.assigns_==y.assigns_);check_closed(x);check_closed(y);}
                else assert(u>=0&&v>=0);
                return u;
            };
            assert(fix()==-1);
            for(int step=0;step<80;++step){
                std::vector<int> free;for(int v=1;v<=n;++v)if(x.assigns_[static_cast<std::size_t>(v)]<0)free.push_back(v);
                const auto depth=x.decision_level();
                if(depth&&(free.empty()||rng()%4==0)){
                    const int target=static_cast<int>(rng()%static_cast<unsigned>(depth));
                    x.cancel_until(target);y.cancel_until(target);
                }else if(!free.empty()){
                    int l=free[rng()%free.size()];if(rng()&1U)l=-l;
                    for(Solver* z:{&x,&y}){z->trail_lim_.push_back(z->trail_.size());assert(z->enqueue(l,-1));}
                }else break;
                if(fix()>=0){
                    x.cancel_until(0);y.cancel_until(0);
                    if(fix()>=0)break;
                }
            }
            skipped+=y.stats_.omega_replay_skipped;
        }
        assert(skipped>0);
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
    satsolv::SolverSearchTestAccess::omega_replay();
    satsolv::SolverSearchTestAccess::omega_replay_differential();
    satsolv::SolverSearchTestAccess::ordering();
    satsolv::SolverSearchTestAccess::locality();
    satsolv::SolverSearchTestAccess::preprocessing();
    std::cout<<"PASS modern policy, chronological trail, restart reuse, VMTF/rephase, locality, BVE/SSR/inprocessing\n";
}
