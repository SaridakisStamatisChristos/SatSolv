#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <map>
#include <numeric>
#include <utility>
#include <vector>

namespace satsolv::component_detail {
using CNF=std::vector<std::vector<int>>;
inline constexpr std::uint64_t scan_cap=262144, search_cap=131072, attempt_cap=12;
inline constexpr std::size_t node_cap=1023, cache_cap=32, trial_cap=128;
inline int variable(int l) noexcept {return l<0?-l:l;}
enum class Truth {Unknown,Sat,Unsat};
struct Result {
    Truth truth=Truth::Unknown;
    std::vector<int> model;
    CNF proof; // postorder RUP blockers, final record empty on UNSAT
};
inline std::vector<CNF> partition(int n,CNF clauses) {
    std::vector<int> parent(static_cast<std::size_t>(n)+1),size(parent.size(),1);
    std::iota(parent.begin(),parent.end(),0);
    const auto find=[&](int v){while(parent[static_cast<std::size_t>(v)]!=v){
        auto& p=parent[static_cast<std::size_t>(v)];p=parent[static_cast<std::size_t>(p)];v=p;
    }return v;};
    for(const auto& c:clauses){
        if(c.empty())return {};
        for(int l:c){int a=find(variable(c.front())),b=find(variable(l));if(a==b)continue;
            if(size[static_cast<std::size_t>(a)]<size[static_cast<std::size_t>(b)])std::swap(a,b);
            parent[static_cast<std::size_t>(b)]=a;size[static_cast<std::size_t>(a)]+=size[static_cast<std::size_t>(b)];
        }
    }
    std::map<int,CNF> groups;
    for(auto& c:clauses)groups[find(variable(c.front()))].push_back(std::move(c));
    std::vector<CNF> out;out.reserve(groups.size());
    for(auto& [id,cs]:groups){(void)id;out.push_back(std::move(cs));}
    std::stable_sort(out.begin(),out.end(),[](const CNF& a,const CNF& b){return a.size()<b.size();});
    return out;
}
struct MaskClause {std::uint32_t pos=0,neg=0;};
class LocalSearch {
    const std::vector<int>& vars_;
    const std::vector<MaskClause>& clauses_;
    std::uint64_t& work_;
    std::size_t nodes_=0;
    std::vector<int> path_;
    Result result_;
    bool charge(){if(work_>=search_cap)return false;++work_;return true;}
    Truth visit(std::uint32_t known,std::uint32_t values){
        if(nodes_>=node_cap||!charge())return Truth::Unknown;
        ++nodes_;
        std::uint32_t branch=0;
        for(;;){
            bool changed=false;int width=33;branch=0;
            for(const auto& c:clauses_){
                if(!charge())return Truth::Unknown;
                if((c.pos&c.neg)||(c.pos&values&known)||(c.neg&~values&known))continue;
                const auto open=(c.pos|c.neg)&~known;
                if(!open){result_.proof.push_back(path_);return Truth::Unsat;}
                const int count=std::popcount(open);
                if(count==1){known|=open;if(c.pos&open)values|=open;else values&=~open;changed=true;}
                else if(count<width){width=count;branch=open&(~open+1U);}
            }
            if(!changed)break;
        }
        if(!branch){
            result_.model.clear();
            for(std::size_t i=0;i<vars_.size();++i)
                result_.model.push_back((values&(std::uint32_t{1}<<i))?vars_[i]:-vars_[i]);
            return Truth::Sat;
        }
        const int v=vars_[static_cast<std::size_t>(std::countr_zero(branch))];
        path_.push_back(-v);
        const auto first=visit(known|branch,values|branch);
        if(first!=Truth::Unsat){path_.pop_back();return first;}
        path_.back()=v;
        const auto second=visit(known|branch,values&~branch);
        path_.pop_back();
        if(second!=Truth::Unsat)return second;
        result_.proof.push_back(path_);
        return Truth::Unsat;
    }
public:
    LocalSearch(const std::vector<int>& vars,const std::vector<MaskClause>& cs,std::uint64_t& work)
        :vars_(vars),clauses_(cs),work_(work){}
    Result run(){
        result_.truth=visit(0,0);
        if(result_.truth!=Truth::Unsat)result_.proof.clear();
        if(result_.truth!=Truth::Sat)result_.model.clear();
        return std::move(result_);
    }
};
// Exact global literal IDs and clause equality: never trust a hash, a
// component ID, the trail level, or a stale watch/descriptor address.
class Cache {
    struct Entry {CNF key;Result result;};
    std::vector<Entry> entries_;
public:
    void clear(){entries_.clear();}
    Result solve(CNF key,std::uint64_t& work,std::uint64_t& hits){
        if(key.empty()||key.size()>256||work>=search_cap)return {};
        std::size_t literals=0;std::vector<int> vars;
        for(auto& c:key){
            if(c.empty()||c.size()>24||c.size()>1024-literals)return {};
            literals+=c.size();
            if(c.size()>search_cap-work)return {};
            work+=c.size();
            std::sort(c.begin(),c.end());
            c.erase(std::unique(c.begin(),c.end()),c.end());
            for(int l:c)vars.push_back(variable(l));
        }
        std::sort(vars.begin(),vars.end());vars.erase(std::unique(vars.begin(),vars.end()),vars.end());
        if(vars.size()>24)return {};
        std::sort(key.begin(),key.end());key.erase(std::unique(key.begin(),key.end()),key.end());
        for(const auto& e:entries_){
            if(literals>search_cap-work)return {};
            work+=literals;
            if(e.key==key){++hits;return e.result;}
        }
        std::vector<MaskClause> cs;cs.reserve(key.size());
        for(const auto& c:key){
            MaskClause m;
            for(int l:c){
                const auto i=static_cast<std::size_t>(std::lower_bound(vars.begin(),vars.end(),variable(l))-vars.begin());
                const auto b=std::uint32_t{1}<<i;if(l>0)m.pos|=b;else m.neg|=b;
            }
            cs.push_back(m);
        }
        auto r=LocalSearch(vars,cs,work).run();
        if(r.truth!=Truth::Unknown&&r.proof.size()<=128){
            if(entries_.size()==cache_cap)entries_.erase(entries_.begin());
            entries_.push_back({std::move(key),r});
        }
        return r;
    }
};
} // namespace satsolv::component_detail
