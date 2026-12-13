#include "satsolv/persistent_walk.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace satsolv {
namespace {
using U=std::uint32_t;
using Id=std::size_t;
constexpr U absent=std::numeric_limits<U>::max();
Id variable(int l) noexcept { return static_cast<Id>(l<0?-static_cast<std::int64_t>(l):l); }
}
std::uint64_t PersistentWalk::random() noexcept {
    auto x=(seed_+=0x9e3779b97f4a7c15ULL);
    x=(x^(x>>30U))*0xbf58476d1ce4e5b9ULL;
    x=(x^(x>>27U))*0x94d049bb133111ebULL;
    return x^(x>>31U);
}
bool PersistentWalk::charge(std::uint64_t n,std::uint64_t cap) noexcept {
    if(work_>cap||n>cap-work_)return false;
    work_+=n;return true;
}
void PersistentWalk::add_bad(U c){
    if(pos_[c]!=absent)throw std::logic_error("persistent walk duplicate bad clause");
    pos_[c]=static_cast<U>(bad_.size());bad_.push_back(c);
}
void PersistentWalk::remove_bad(U c){
    const U p=pos_[c];if(p==absent)throw std::logic_error("persistent walk missing bad clause");
    const U last=bad_.back();bad_[p]=last;pos_[last]=p;bad_.pop_back();pos_[c]=absent;
}
bool PersistentWalk::init(const std::vector<std::int8_t>& phases,std::uint64_t cap,const std::function<bool()>& stop){
    // A canceled setup is terminal for this private lane. Never expose a
    // partially initialized occurrence index to the next slice.
    if(original_.variables<0||original_.variables>1000000||original_.clauses.size()>2000000)return false;
    const auto n=static_cast<Id>(original_.variables);
    if(!charge(4*(n+1)+4*original_.clauses.size(),cap)||stop())return false;
    occurrence_.resize(n+1);values_.resize(n+1);
    std::vector<std::uint8_t> marks(n+1,0);
    for(Id v=1;v<=n;++v)values_[v]=static_cast<std::uint8_t>(v<phases.size()&&phases[v]>=0?phases[v]!=0:random()&1ULL);
    std::uint64_t total=0;
    for(const auto& row:original_.clauses){
        if(row.empty()||row.size()>4096||row.size()>8000000-total||!charge(4*row.size()+1,cap)||stop())return false;
        total+=row.size();
        std::vector<int> clean;clean.reserve(row.size());bool taut=false;
        for(int l:row){
            const auto v=variable(l);if(!v||v>n)return false;
            const auto bit=static_cast<std::uint8_t>(l>0?1:2);
            if(marks[v]&&marks[v]!=bit)taut=true;
            if(!marks[v]){marks[v]=bit;clean.push_back(l);}
        }
        for(int l:clean)marks[variable(l)]=0;
        if(taut)continue;
        const auto id=static_cast<U>(clauses_.size());
        for(int l:clean)occurrence_[variable(l)].push_back(2U*id+static_cast<U>(l>0));
        clauses_.push_back(std::move(clean));
    }
    count_.assign(clauses_.size(),0);pos_.assign(clauses_.size(),absent);bad_.reserve(clauses_.size());
    for(Id i=0;i<clauses_.size();++i){
        if(stop())return false;
        for(int l:clauses_[i])if((values_[variable(l)]!=0)==(l>0))++count_[i];
        if(!count_[i])add_bad(static_cast<U>(i));
    }
    initial_=best_=bad_.size();ready_=true;return true;
}
LocalWalkResult PersistentWalk::advance(const std::vector<std::int8_t>& phases,std::uint64_t cap,const std::function<bool()>& stop){
    LocalWalkResult out;
    auto finish=[&](){out.work=work_;out.flips=flips_;out.initial_unsat=initial_;out.best_unsat=best_;return out;};
    if(rejected_||stop()||work_>=cap)return finish();
    if(!ready_&&!init(phases,cap,stop)){rejected_=true;return finish();}
    while(!stop()){
        if(bad_.size()<best_)best_=bad_.size();
        if(bad_.empty()){
            if(!charge(values_.size(),cap))break;
            bool valid=true;
            for(const auto& row:original_.clauses){
                if(!charge(1+row.size(),cap)||stop()){valid=false;break;}
                bool sat=false;for(int l:row)if((values_[variable(l)]!=0)==(l>0)){sat=true;break;}
                if(!sat){valid=false;rejected_=true;break;}
            }
            if(valid&&!stop()){
                out.model.reserve(values_.size()-1);
                for(Id v=1;v<values_.size();++v){const auto l=static_cast<int>(v);out.model.push_back(values_[v]?l:-l);}
                out.found=true;
            }
            break;
        }
        if(!charge(1,cap))break;
        const auto& row=clauses_[bad_[static_cast<Id>(random()%bad_.size())]];
        if(!charge(row.size(),cap))break;
        Id choice=variable(row[static_cast<Id>(random()%row.size())]);
        if(random()%100>= (flips_%1024<768?20U:45U)){
            auto min_score=std::numeric_limits<std::int64_t>::max();std::uint64_t ties=0;
            bool complete=true;
            for(int l:row){
                const auto v=variable(l);
                if(!charge(occurrence_[v].size(),cap)||stop()){complete=false;break;}
                std::int64_t score=0;
                for(auto edge:occurrence_[v]){
                    const auto c=edge>>1U;const bool before=(edge&1U)==values_[v];
                    if(before&&count_[c]==1)++score;
                    else if(!before&&count_[c]==0)--score;
                }
                if(score<min_score){min_score=score;choice=v;ties=1;}
                else if(score==min_score&&random()%++ties==0)choice=v;
            }
            if(!complete)break;
        }
        // The entire mutation is charged BEFORE updating counters, so a
        // budget/deadline boundary cannot leave a half-applied variable flip.
        if(!charge(1+occurrence_[choice].size(),cap)||stop())break;
        for(auto edge:occurrence_[choice]){
            const auto c=edge>>1U;
            if((edge&1U)==values_[choice]){
                if(!count_[c])throw std::logic_error("persistent walk count underflow");
                if(--count_[c]==0)add_bad(c);
            }else if(count_[c]++==0)remove_bad(c);
        }
        values_[choice]^=1U;++flips_;
        if(bad_.size()<best_){
            best_=bad_.size();
            if(charge(values_.size(),cap)){best_phase_.assign(values_.begin(),values_.end());++revision_;}
        }
    }
    return finish();
}
}
