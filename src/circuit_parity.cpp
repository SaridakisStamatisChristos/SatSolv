#include "satsolv/parity.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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
using Pair=std::pair<int,int>;
struct Stop{};
constexpr Id record_cap=4000000;
constexpr std::uint64_t literal_cap=24000000,hint_cap=48000000;
int var(int l){return l<0?-l:l;}
Pair key(int a,int b){return {std::min(a,b),std::max(a,b)};}
struct Gate{int out=0,a=0,b=0;std::array<int,3> ids{};};
bool value(int lit,int a,int b,unsigned mask){
    const int v=var(lit);
    if(v!=a&&v!=b)throw std::logic_error("circuit support invariant");
    return (((mask>>(v==a?0U:1U))&1U)!=0U)==(lit>0);
}
}
ParityResult refute_circuit_parity(const Formula& input,std::uint64_t budget,const std::function<bool()>& interrupted){
    ParityResult out;
    if(input.variables<3||input.variables>200000||input.clauses.size()>500000||!budget||interrupted())return out;
    std::uint64_t next_check=0,literals=0,hint_count=0;
    const auto take=[&](std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next_check){next_check=out.work+1024;if(interrupted())throw Stop{};}
    };
    const auto emit=[&](Clause c,Clause h){
        take(1+c.size()+h.size());
        if(out.proof.size()>=record_cap||c.size()>literal_cap-literals||h.size()>hint_cap-hint_count)throw Stop{};
        literals+=c.size();hint_count+=h.size();
        out.proof.push_back(std::move(c));out.hints.push_back(std::move(h));
    };
    try{
        std::map<Pair,int> binaries;
        std::set<Clause> known;
        std::vector<std::pair<Clause,int>> ternaries;
        for(Id i=0;i<input.clauses.size();++i){
            const auto& src=input.clauses[i];take(1+src.size());
            for(int l:src)if(!l||l==std::numeric_limits<int>::min()||var(l)>input.variables)throw std::invalid_argument("circuit literal range");
            if(src.size()<2||src.size()>3)continue;
            Clause c=src;std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())continue;
            bool taut=false;
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
            if(taut||!known.insert(c).second)continue;
            const int id=static_cast<int>(i)+1;
            if(c.size()==2)binaries.emplace(key(c[0],c[1]),id);
            else ternaries.emplace_back(std::move(c),id);
        }
        std::vector<Gate> gates;
        std::vector<std::vector<Id>> definitions(static_cast<Id>(input.variables)+1);
        std::map<Pair,Id> representative;
        // Exact AND(a,b)=out with signed literals and original proof IDs.
        // All orientations inspected; no dependence on DIMACS numbering.
        for(const auto& item:ternaries)for(Id i=0;i<3;++i){
            take();const auto& c=item.first;const int y=c[i];
            const auto ab=key(-c[(i+1)%3],-c[(i+2)%3]);
            const auto x=binaries.find(key(-y,ab.first)),z=binaries.find(key(-y,ab.second));
            if(x==binaries.end()||z==binaries.end())continue;
            auto& defs=definitions[static_cast<Id>(var(y))];
            if(defs.size()>=8)continue;
            if(gates.size()>=200000)throw Stop{};
            const Id id=gates.size();
            defs.push_back(id);gates.push_back({y,ab.first,ab.second,{x->second,z->second,item.second}});
        }
        out.circuit_gates=gates.size();
        if(gates.empty())return out;
        // Independent local RUP replay: derive exact hint sequence, not
        // a truth-table assertion. All premises are simple original
        // binary/ternary clauses. Never expose a failed partial prefix.
        const auto derive=[&](Clause goal,const Clause& premises)->bool{
            std::sort(goal.begin(),goal.end());
            if(known.contains(goal))return true;
            if(out.proof.size()>=200000||input.clauses.size()+out.proof.size()>=999999)throw Stop{};
            std::map<int,int> assignment;
            for(int l:goal){
                const auto [it,ok]=assignment.emplace(var(l),l>0?-1:1);
                if(!ok&&it->second!=(l>0?-1:1))return false;
            }
            Clause hs;bool change=true;
            while(change){
                change=false;
                for(int id:premises){
                    take();const auto& c=input.clauses[static_cast<Id>(id-1)];
                    bool sat=false;int unit=0;unsigned unassigned=0;
                    for(int l:c){
                        take();const auto it=assignment.find(var(l));
                        if(it==assignment.end()){unit=l;++unassigned;}
                        else if((it->second>0)==(l>0)){sat=true;break;}
                    }
                    if(sat)continue;
                    if(!unassigned){
                        hs.push_back(id);known.insert(goal);emit(std::move(goal),std::move(hs));return true;
                    }
                    if(unassigned==1){hs.push_back(id);assignment.emplace(var(unit),unit>0?1:-1);change=true;}
                }
            }
            return false;
        };
        // Exact congruence between outputs of the same signed AND.
        // Each implication is RUP from the two complete definitions.
        for(Id i=0;i<gates.size();++i){
            take();const auto& g=gates[i];
            const auto [it,inserted]=representative.emplace(key(g.a,g.b),i);
            if(inserted)continue;
            const auto& p=gates[it->second];
            if(var(p.out)==var(g.out))continue;
            Clause ids(p.ids.begin(),p.ids.end());ids.insert(ids.end(),g.ids.begin(),g.ids.end());
            if(!derive({-p.out,g.out},ids)||!derive({p.out,-g.out},ids))throw std::logic_error("circuit congruence RUP");
            ++out.circuit_equivalences;
        }
        // Depth-two affine cuts: parent AND of two signed child outputs
        // whose exact binary AND definitions have equal absolute support.
        // Enumerate the four input assignments; accept only XOR/XNOR.
        // Distinct variables prevent cyclic local reasoning and tautologies.
        for(const auto& parent:gates){
            const auto& left=definitions[static_cast<Id>(var(parent.a))];
            const auto& right=definitions[static_cast<Id>(var(parent.b))];
            bool found=false;
            for(Id i:left){
                if(found)break;
                for(Id j:right){
                    take();const auto& a=gates[i];const auto& b=gates[j];
                    const auto support=key(var(a.a),var(a.b));
                    if(support!=key(var(b.a),var(b.b)))continue;
                    const int x=support.first,y=support.second;
                    if(x==y||x==var(parent.out)||y==var(parent.out)||x==var(parent.a)||y==var(parent.a)||x==var(parent.b)||y==var(parent.b))continue;
                    unsigned mask=0;
                    for(unsigned k=0;k<4;++k){
                        const bool av=value(a.a,x,y,k)&&value(a.b,x,y,k);
                        const bool bv=value(b.a,x,y,k)&&value(b.b,x,y,k);
                        const bool p=(av==(parent.a==a.out))&&(bv==(parent.b==b.out));
                        if(p)mask|=1U<<k;
                    }
                    if(mask!=6U&&mask!=9U)continue;
                    Clause ids(parent.ids.begin(),parent.ids.end());
                    ids.insert(ids.end(),a.ids.begin(),a.ids.end());ids.insert(ids.end(),b.ids.begin(),b.ids.end());
                    for(unsigned k=0;k<4;++k){
                        Clause c{(k&1U)?-x:x,(k&2U)?-y:y,(mask&(1U<<k))?parent.out:-parent.out};
                        if(!derive(std::move(c),ids))throw std::logic_error("circuit affine RUP");
                    }
                    ++out.circuit_xors;found=true;break;
                }
            }
        }
        out.circuit_prefix=out.proof.size();
        if(out.proof.empty())return out;
        Formula augmented=input;
        augmented.clauses.insert(augmented.clauses.end(),out.proof.begin(),out.proof.end());
        const auto prefix=out.proof.size();
        // Raw IDs already agree: originals, RUP prefix, algebraic proof.
        // Only this new mechanism activates large component elimination.
        auto r=refute_parity(augmented,budget-out.work,interrupted,true,true,true,false,true);
        take(r.work);
        out.equations=r.equations;out.dependency_rows=r.dependency_rows;
        out.peeled_rows=r.peeled_rows;out.residual_components=r.residual_components;out.elimination_cells=r.elimination_cells;
        if(!r.refuted)throw Stop{};
        for(Id i=0;i<r.proof.size();++i)emit(std::move(r.proof[i]),std::move(r.hints[i]));
        for(const auto& d:r.deletions){
            const auto size=out.proof[prefix+d.second].size();take(1+size);
            if(out.proof.size()+out.deletions.size()>=record_cap||size>literal_cap-literals)throw Stop{};
            literals+=size;out.deletions.emplace_back(prefix+d.first,prefix+d.second);
        }
        if(interrupted())throw Stop{};
        out.refuted=true;out.proof_variables=r.proof_variables;out.extensions=r.extensions;
        out.attempted_records=out.proof.size();out.attempted_literals=literals;
        return out;
    }catch(const Stop&){
        out.proof.clear();out.hints.clear();out.deletions.clear();
        return out;
    }
}
} // namespace satsolv
