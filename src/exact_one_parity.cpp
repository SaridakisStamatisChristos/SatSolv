#include "satsolv/parity.hpp"
#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Clause=std::vector<int>;
using Id=std::size_t;
struct Stop{};
constexpr Id record_cap=4000000;
constexpr std::uint64_t literal_cap=24000000,hint_cap=48000000;
int var(int l){return l<0?-l:l;}
}
ParityResult refute_exact_one(const Formula& input,std::uint64_t budget,const std::function<bool()>& interrupted){
    ParityResult out;
    if(input.variables<3||input.variables>200000||input.clauses.size()>300000||!budget||interrupted())return out;
    std::uint64_t next_check=0,literals=0,hints=0;
    const auto take=[&](std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next_check){next_check=out.work+1024;if(interrupted())throw Stop{};}
    };
    const auto emit=[&](Clause c,Clause h){
        take(1+c.size()+h.size());
        if(out.proof.size()>=record_cap||c.size()>literal_cap-literals||h.size()>hint_cap-hints)throw Stop{};
        literals+=c.size();hints+=h.size();
        out.proof.push_back(std::move(c));out.hints.push_back(std::move(h));
    };
    try{
        std::map<std::pair<int,int>,int> binaries;
        std::set<Clause> known;
        std::vector<Clause> groups;
        // Exact raw clause IDs. Only simple non-tautological clauses
        // witness exclusions or covers; ignore other clauses, retaining
        // them unchanged in the original prefix.
        for(Id i=0;i<input.clauses.size();++i){
            const auto& src=input.clauses[i];take(1+src.size());
            if(src.size()<2||src.size()>6)continue;
            Clause c=src;
            for(int l:c)if(!l||l==std::numeric_limits<int>::min()||var(l)>input.variables)throw std::invalid_argument("exact-one literal range");
            std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())continue;
            bool taut=false;
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
            if(taut)continue;
            if(c.size()==2)binaries.emplace(std::pair{c[0],c[1]},static_cast<int>(i)+1);
            if(known.insert(c).second&&c.size()>=3)groups.push_back(std::move(c));
        }
        // Every even assignment to a signed exact-one cover is
        // forbidden: all-zero by the original ALO, >=2 true by a
        // witnessed binary exclusion. Each new clause has a single
        // original binary RUP hint (its negation falsifies that binary).
        for(const auto& g:groups){
            take(1+g.size());bool complete=true;
            int exclusion[6][6]{};
            for(Id i=0;i<g.size();++i)for(Id j=i+1;j<g.size();++j){
                take();
                const std::pair<int,int> key{std::min(-g[i],-g[j]),std::max(-g[i],-g[j])};
                const auto it=binaries.find({key.first,key.second});
                if(it==binaries.end())complete=false;
                else exclusion[i][j]=it->second;
            }
            if(!complete)continue;
            ++out.exact_one_rows;
            for(unsigned mask=1;mask<(1U<<g.size());++mask){
                take(1+g.size());
                if(std::popcount(mask)%2!=0)continue;
                Clause c;Id a=g.size(),b=g.size();
                for(Id j=0;j<g.size();++j){
                    const bool on=(mask&(1U<<j))!=0;
                    c.push_back(on?-g[j]:g[j]);
                    if(on){if(a==g.size())a=j;else if(b==g.size())b=j;}
                }
                std::sort(c.begin(),c.end());
                if(known.find(c)!=known.end())continue;
                if(out.proof.size()>=200000||input.clauses.size()+out.proof.size()>=999999)throw Stop{};
                if(a>=g.size()||b>=g.size()||!exclusion[a][b])throw std::logic_error("exact-one witness invariant");
                known.insert(c);emit(std::move(c),{exclusion[a][b]});++out.exact_one_additions;
            }
        }
        if(!out.exact_one_additions)throw Stop{};
        Formula augmented=input;
        augmented.clauses.insert(augmented.clauses.end(),out.proof.begin(),out.proof.end());
        const auto prefix=out.proof.size();
        auto r=refute_parity(augmented,budget-out.work,interrupted,true,true,true);
        take(r.work);
        if(!r.refuted)throw Stop{};
        // The augmented formula consists of originals followed by the
        // exact RUP prefix. Thus every LRAT hint ID is already the
        // correct ID in the composed original-formula proof.
        for(Id i=0;i<r.proof.size();++i)emit(std::move(r.proof[i]),std::move(r.hints[i]));
        for(const auto& d:r.deletions){
            const auto size=out.proof[prefix+d.second].size();take(1+size);
            if(out.proof.size()+out.deletions.size()>=record_cap||size>literal_cap-literals)throw Stop{};
            literals+=size;out.deletions.emplace_back(prefix+d.first,prefix+d.second);
        }
        if(interrupted())throw Stop{};
        out.refuted=true;out.proof_variables=r.proof_variables;out.equations=r.equations;
        out.dependency_rows=r.dependency_rows;out.extensions=r.extensions;
        out.attempted_records=out.proof.size();out.attempted_literals=literals;
        return out;
    }catch(const Stop&){
        out.proof.clear();out.hints.clear();out.deletions.clear();
        return out;
    }
}
} // namespace satsolv
