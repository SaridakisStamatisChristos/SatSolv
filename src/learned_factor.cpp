#include "satsolv/learned_factor.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <utility>
namespace satsolv {
LearnedFactorPlan plan_learned_factor(int variables,const std::vector<std::vector<int>>& rows,
    std::uint64_t budget,const std::function<bool()>& interrupted){
    LearnedFactorPlan out;
    if(variables<1||variables>=std::numeric_limits<int>::max()/2||rows.size()>4096||!budget||interrupted())return out;
    auto take=[&](std::uint64_t n){if(n>budget-out.work)return false;out.work+=n;return !interrupted();};
    using Pair=std::pair<int,int>;
    std::map<Pair,std::vector<std::size_t>> index;
    for(std::size_t i=0;i<rows.size();++i){
        const auto& row=rows[i];if(!take(1+row.size()))return out;
        if(row.size()<4||row.size()>16)continue;
        auto sorted=row;std::sort(sorted.begin(),sorted.end());
        bool invalid=false;
        for(int l:sorted){const auto v=l<0?-static_cast<std::int64_t>(l):l;if(!v||v>variables)return out;if(std::binary_search(sorted.begin(),sorted.end(),-l))invalid=true;}
        if(invalid||std::adjacent_find(sorted.begin(),sorted.end())!=sorted.end())continue;
        for(std::size_t a=0;a<sorted.size();++a)for(std::size_t b=a+1;b<sorted.size();++b){
            if(!take(1))return out;
            auto& ids=index[{sorted[a],sorted[b]}];if(ids.size()<32)ids.push_back(i);
        }
    }
    Pair best{};std::vector<std::size_t> chosen;
    for(const auto& [pair,ids]:index){if(!take(1))return out;if(ids.size()>chosen.size()){best=pair;chosen=ids;}}
    if(chosen.size()<8||!take(7))return out;
    const int fresh=variables+1;
    std::vector<std::vector<int>> shortened;
    for(auto id:chosen){const auto& row=rows[id];if(!take(1+row.size()))return out;std::vector<int> c{fresh};for(int l:row)if(l!=best.first&&l!=best.second)c.push_back(l);shortened.push_back(std::move(c));}
    if(interrupted())return out;
    out.fresh=fresh;out.removed=std::move(chosen);out.definition={{-fresh,best.first,best.second},{fresh,-best.first},{fresh,-best.second}};out.shortened=std::move(shortened);return out;
}
}
