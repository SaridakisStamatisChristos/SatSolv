#include "satsolv/local_walk.hpp"
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
namespace satsolv {
namespace {
using Id=std::size_t;
Id var(int l){return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l);}
struct Stop {};
struct Repair {
    const Formula& f;
    const std::vector<std::int8_t>& hint;
    std::uint64_t budget;
    const std::function<bool()>& stop;
    LocalWalkResult& out;
    std::vector<int> mapping,vars;
    std::vector<std::vector<int>> rows;
    std::uint64_t next=0;
    void take(std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next){next=out.work+std::min<std::uint64_t>(1024,std::numeric_limits<std::uint64_t>::max()-out.work);if(stop())throw Stop{};}
    }
    bool truth(int l)const{return (hint[var(l)]!=0)==(l>0);}
    void select(int l){
        const auto v=var(l);
        if(mapping[v])return;
        if(vars.size()==20)return;
        vars.push_back(static_cast<int>(v));mapping[v]=static_cast<int>(vars.size());
    }
    // Complete search within the chosen neighborhood. Scan propagation
    // is bounded by the same work counter. At most 20 recursive decisions.
    bool dfs(std::vector<std::int8_t>& values){
        take(values.size());
        bool changed=true;
        while(changed){
            changed=false;
            for(const auto& row:rows){
                take();int last=0;unsigned unknown=0;bool sat=false;
                for(int l:row){take();const auto a=values[var(l)];if(a<0){last=l;++unknown;}else if((a!=0)==(l>0)){sat=true;break;}}
                if(sat)continue;
                if(!unknown)return false;
                if(unknown==1){values[var(last)]=static_cast<std::int8_t>(last>0);changed=true;}
            }
        }
        Id v=1;while(v<values.size()&&values[v]>=0){take();++v;}
        if(v==values.size())return true;
        const auto preferred=hint[static_cast<Id>(vars[v-1])];
        for(auto bit:{preferred,static_cast<std::int8_t>(1-preferred)}){
            take(values.size());auto child=values;child[v]=bit;
            if(dfs(child)){values.swap(child);return true;}
        }
        return false;
    }
    void run(){
        const auto n=static_cast<Id>(f.variables);
        take(n+1);mapping.assign(n+1,0);
        std::uint64_t literals=0;
        // First pass must cover every clause and validate all literals.
        // Select all variables of currently unsatisfied clauses, up to 20.
        for(const auto& row:f.clauses){
            take(1+row.size());if(row.size()>8000000-literals)return;literals+=row.size();
            bool sat=false;
            for(int l:row){if(!l||var(l)>n)return;sat|=truth(l);}
            if(!sat){++out.initial_unsat;for(int l:row)select(l);}
        }
        out.best_unsat=out.initial_unsat;
        // One deterministic boundary expansion: if every satisfied literal
        // belongs to the free set, add its other variables until the cap.
        // All clauses are still checked in the residual, including omitted ones.
        for(const auto& row:f.clauses){
            if(vars.size()==20)break;
            take(1+row.size());bool touches=false,outside_true=false;
            for(int l:row){touches|=mapping[var(l)]!=0;outside_true|=!mapping[var(l)]&&truth(l);}
            if(touches&&!outside_true)for(int l:row)select(l);
        }
        out.repair_variables=vars.size();
        for(const auto& row:f.clauses){
            take(1+row.size());bool sat=false;std::vector<int> residual;
            for(int l:row){const int v=mapping[var(l)];if(v)residual.push_back(l>0?v:-v);else if(truth(l)){sat=true;break;}}
            if(sat)continue;
            std::sort(residual.begin(),residual.end());residual.erase(std::unique(residual.begin(),residual.end()),residual.end());
            bool taut=false;for(int l:residual)if(std::binary_search(residual.begin(),residual.end(),-l)){taut=true;break;}
            if(taut)continue;
            if(residual.empty())return;
            rows.push_back(std::move(residual));
        }
        std::vector<std::int8_t> values(vars.size()+1,-1);
        if(!dfs(values))return;
        take(n+1);std::vector<int> model;model.reserve(n);
        for(Id v=1;v<=n;++v){const auto b=mapping[v]?values[static_cast<Id>(mapping[v])]:hint[v];const auto l=static_cast<int>(v);model.push_back(b?l:-l);}
        for(const auto& row:f.clauses){
            take();bool sat=false;for(int l:row){take();if(model[var(l)-1]==l){sat=true;break;}}
            if(!sat)return;
        }
        if(stop())return;
        out.model=std::move(model);out.found=true;out.best_unsat=0;out.repair_found=1;
    }
};
}
LocalWalkResult repair_model(const Formula& f,const std::vector<std::int8_t>& hint,
    std::uint64_t budget,const std::function<bool()>& interrupted){
    LocalWalkResult out;
    if(!budget||f.variables<0||f.variables>1000000||f.clauses.size()>2000000||
       hint.size()!=static_cast<Id>(f.variables)+1||interrupted())return out;
    out.repair_attempts=1;
    try{
        Repair r{f,hint,budget,interrupted,out,{},{},{},0};
        r.take(hint.size());
        for(Id v=1;v<hint.size();++v)if(hint[v]!=0&&hint[v]!=1){out.repair_work=out.work;return out;}
        r.run();
    }catch(const Stop&){}
    out.repair_work=out.work;return out;
}
}
