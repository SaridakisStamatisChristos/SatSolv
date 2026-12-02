#include "satsolv/parity.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>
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
ParityResult refute_or_collapse(const Formula& input,std::uint64_t budget,const std::function<bool()>& interrupted){
    ParityResult out;
    if(input.variables<2||input.variables>100000||input.clauses.size()>300000||!budget||interrupted())return out;
    std::uint64_t next_check=0,literals=0,hints=0;
    const auto take=[&](std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next_check){next_check=out.work+1024;if(interrupted())throw Stop{};}
    };
    const int original=static_cast<int>(input.clauses.size());
    const auto emit=[&](Clause c,Clause h){
        take(1+c.size()+h.size());
        if(out.proof.size()>=record_cap||c.size()>literal_cap-literals||h.size()>hint_cap-hints)throw Stop{};
        literals+=c.size();hints+=h.size();
        out.proof.push_back(std::move(c));out.hints.push_back(std::move(h));
        return original+static_cast<int>(out.proof.size());
    };
    try{
        const Id n=static_cast<Id>(input.variables)+1;
        std::vector<Clause> db;
        std::vector<std::vector<int>> pos(n),neg(n);
        std::map<Clause,int> index;
        db.reserve(input.clauses.size());
        // Strict raw DIMACS IDs. Decline non-simple clauses rather than
        // change their checker semantics. Duplicate whole clauses allowed.
        for(const auto& src:input.clauses){
            take(1+src.size());
            if(src.size()>64||src.empty())throw Stop{};
            Clause c=src;
            for(int l:c)if(!l||l==std::numeric_limits<int>::min()||var(l)>input.variables)throw std::invalid_argument("collapse literal range");
            std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())throw Stop{};
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l))throw Stop{};
            const int id=static_cast<int>(db.size())+1;
            index.emplace(c,id);
            for(int l:c)(l>0?pos:neg)[static_cast<Id>(var(l))].push_back(id);
            db.push_back(std::move(c));
        }
        std::vector<int> rep(n),positive_reason(n),negative_reason(n);
        for(int a=1;a<=input.variables;++a)rep[static_cast<Id>(a)]=a;
        auto mirror=[&](int id,int from,int to)->int{
            Clause c=db[static_cast<Id>(id-1)];
            take(1+c.size());
            if(std::binary_search(c.begin(),c.end(),to)||std::binary_search(c.begin(),c.end(),-to))return 0;
            const auto it=std::lower_bound(c.begin(),c.end(),from);
            if(it==c.end()||*it!=from)throw std::logic_error("collapse incidence");
            *it=to;std::sort(c.begin(),c.end());
            const auto found=index.find(c);return found==index.end()?0:found->second;
        };
        std::vector<bool> used(n,false);
        for(int a=1;a<=input.variables&&out.collapsed_pairs<4096;++a){
            take();
            const auto ai=static_cast<Id>(a);
            if(used[ai]||pos[ai].empty()||neg[ai].empty())continue;
            for(int b:db[static_cast<Id>(pos[ai].front()-1)]){
                take();
                if(b<=a)continue;
                const auto bi=static_cast<Id>(b);
                if(used[bi]||pos[bi].size()!=pos[ai].size()||neg[bi].empty())continue;
                take(pos[ai].size());
                if(pos[ai]!=pos[bi])continue;
                Clause ha,hb;bool valid=true;
                // RAT (b,-a): every original negative b occurrence
                // resolves to an existing mirrored negative a clause.
                for(int id:neg[bi]){
                    const int m=mirror(id,-b,-a);
                    if(!m){valid=false;break;}hb.push_back(-id);hb.push_back(m);
                }
                if(!valid)continue;
                for(int id:neg[ai]){
                    const int m=mirror(id,-a,-b);
                    if(!m){valid=false;break;}ha.push_back(-id);ha.push_back(m);
                }
                if(!valid)continue;
                // Disjoint pivots: previous equality additions never
                // contain a or b. The first new equality is the only
                // additional opposite-pivot clause for the second;
                // its resolvent is tautological.
                const int ab=emit({b,-a},std::move(hb));
                ha.push_back(-ab);
                const int ba=emit({a,-b},std::move(ha));
                rep[bi]=a;positive_reason[bi]=ba;negative_reason[bi]=ab;
                used[ai]=used[bi]=true;++out.collapsed_pairs;break;
            }
        }
        if(!out.collapsed_pairs)throw Stop{};
        Formula reduced{input.variables,{}};
        std::map<Clause,int> reduced_ids;
        std::vector<int> origin;
        for(Id i=0;i<db.size();++i){
            const auto& c=db[i];take(1+c.size());
            Clause mapped,reason;bool changed=false;
            for(int l:c){
                const auto v=static_cast<Id>(var(l));const int r=rep[v];
                mapped.push_back(l>0?r:-r);
                if(r!=var(l)){
                    changed=true;
                    const int id=l>0?positive_reason[v]:negative_reason[v];
                    if(!id)throw std::logic_error("missing equality");
                    reason.push_back(id);
                }
            }
            std::sort(mapped.begin(),mapped.end());mapped.erase(std::unique(mapped.begin(),mapped.end()),mapped.end());
            bool taut=false;
            for(int l:mapped)if(std::binary_search(mapped.begin(),mapped.end(),-l)){taut=true;break;}
            if(taut)continue;
            if(reduced_ids.find(mapped)!=reduced_ids.end())continue;
            int id=static_cast<int>(i)+1;
            // Under falsification of the transformed clause, equality
            // clauses force every replaced literal false, then original
            // clause conflicts. No assumption of equal variables needed.
            if(changed){reason.push_back(id);id=emit(mapped,std::move(reason));}
            reduced_ids.emplace(mapped,id);origin.push_back(id);reduced.clauses.push_back(std::move(mapped));
        }
        out.collapsed_clauses=input.clauses.size()-reduced.clauses.size();
        // Keep the original variable numbering; fresh parity pivots
        // therefore cannot collide with original variables.
        const auto prefix=out.proof.size();
        auto r=refute_parity(reduced,budget-out.work,interrupted,true,true,true);
        take(r.work);
        if(!r.refuted)throw Stop{};
        const int base=static_cast<int>(origin.size());
        for(Id i=0;i<r.proof.size();++i){
            Clause hs=std::move(r.hints[i]);
            for(int& h:hs){
                const int old=var(h);
                const int mapped=old<=base?origin[static_cast<Id>(old-1)]:original+static_cast<int>(prefix)+old-base;
                h=h<0?-mapped:mapped;
            }
            // RAT groups must remain sorted by opposite clause ID.
            // Fresh parity definitions only reference other fresh
            // definition clauses, whose remapping is monotone.
            emit(std::move(r.proof[i]),std::move(hs));
        }
        for(const auto& d:r.deletions){
            const auto size=out.proof[prefix+d.second].size();
            take(1+size);
            if(out.proof.size()+out.deletions.size()>=record_cap||size>literal_cap-literals)throw Stop{};
            literals+=size;out.deletions.emplace_back(prefix+d.first,prefix+d.second);
        }
        if(interrupted())throw Stop{};
        out.refuted=true;out.proof_variables=r.proof_variables;out.equations=r.equations;
        out.dependency_rows=r.dependency_rows;out.extensions=r.extensions;out.attempted_records=out.proof.size();out.attempted_literals=literals;
        return out;
    }catch(const Stop&){
        out.proof.clear();out.hints.clear();out.deletions.clear();
        return out;
    }
}
} // namespace satsolv
