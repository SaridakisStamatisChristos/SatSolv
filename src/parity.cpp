#include "satsolv/parity.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <fstream>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace satsolv {
namespace {
using Clause=std::vector<int>;
using Id=std::size_t;
using List=std::vector<Id>;
constexpr std::size_t max_records=4000000;
constexpr std::uint64_t max_literals=24000000;
struct Stop { unsigned reason; };
struct Work {
    std::uint64_t& used;
    std::uint64_t cap;
    const std::function<bool()>& stop;
    std::uint64_t next_check=0;
    void take(std::uint64_t cost=1) {
        if(cost>cap-used)throw Stop{1};
        used+=cost;
        if(used>=next_check){next_check=used+1024;if(stop())throw Stop{2};}
    }
};
struct Equation {Clause variables;bool rhs=false;};
int var(int l) noexcept {return l<0?-l:l;}
std::uint64_t pair_key(int a,int b) {
    if(a>b)std::swap(a,b);
    return (static_cast<std::uint64_t>(static_cast<unsigned>(a))<<32U)|static_cast<unsigned>(b);
}

std::vector<Equation> extract(const Formula& f,Work& work) {
    // Each bit records one distinct forbidden assignment. A parity row
    // exists only if ALL assignments of the forbidden parity are present.
    std::map<Clause,std::uint64_t> patterns;
    for(const auto& c:f.clauses) {
        work.take(1+c.size());
        for(int l:c){const auto v=l<0?-static_cast<std::int64_t>(l):l;
            if(v<=0||v>f.variables)throw std::invalid_argument("parity literal range");}
        if(c.empty()||c.size()>6)continue;
        Clause sorted=c;
        std::sort(sorted.begin(),sorted.end(),[](int a,int b){return var(a)<var(b);});
        Clause vars;unsigned mask=0;bool valid=true;
        for(int l:sorted){
            const int v=var(l);
            if(!vars.empty()&&vars.back()==v){valid=false;break;}
            if(l<0)mask|=1U<<vars.size();
            vars.push_back(v);
        }
        if(valid)patterns[std::move(vars)]|=std::uint64_t{1}<<mask;
    }
    std::vector<Equation> rows;
    for(const auto& [vs,masks]:patterns) {
        work.take(1U<<vs.size());
        std::uint64_t odd=0,even=0;
        for(unsigned i=0;i<(1U<<vs.size());++i)
            ((std::popcount(i)&1)!=0?odd:even)|=std::uint64_t{1}<<i;
        if((masks&odd)==odd)rows.push_back({vs,false});
        if((masks&even)==even)rows.push_back({vs,true});
    }
    return rows;
}

// Linear incidence component pass: any component with even occurrence
// count for every variable and odd total charge is a contradiction.
List component_dependency(const std::vector<Equation>& rows,int n,Work& work) {
    std::vector<List> incidence(static_cast<Id>(n)+1);
    for(Id i=0;i<rows.size();++i)for(int v:rows[i].variables){
        work.take();incidence[static_cast<Id>(v)].push_back(i);
    }
    std::vector<bool> visited(rows.size(),false),seen(static_cast<Id>(n)+1,false);
    for(Id i=0;i<rows.size();++i){
        work.take();
        if(visited[i])continue;
        List queue{i};visited[i]=true;bool even=true,rhs=false;
        for(Id j=0;j<queue.size();++j){
            work.take();const auto& row=rows[queue[j]];rhs^=row.rhs;
            for(int v:row.variables){
                const auto k=static_cast<Id>(v);
                if(seen[k])continue;
                seen[k]=true;
                even&=(incidence[k].size()%2==0);
                for(Id r:incidence[k]){
                    work.take();if(!visited[r]){visited[r]=true;queue.push_back(r);}
                }
            }
        }
        if(even&&rhs)return queue;
    }
    return {};
}

template<class T>std::vector<T> symmetric_difference(const std::vector<T>& a,
        const std::vector<T>& b,Work& work) {
    work.take(1+a.size()+b.size());
    std::vector<T> out;out.reserve(a.size()+b.size());
    std::set_symmetric_difference(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(out));
    return out;
}

// General sparse GF(2) elimination with provenance. The component fast
// path avoids quadratic Gaussian fill on large graph parity systems.
List gaussian_dependency(const std::vector<Equation>& rows,int n,Work& work) {
    if(rows.size()>4096)return {};
    struct Reduced{Clause variables;List support;bool rhs;};
    std::vector<Reduced> basis;
    std::vector<Id> pivots(static_cast<Id>(n)+1,std::numeric_limits<Id>::max());
    for(Id i=0;i<rows.size();++i){
        Reduced r{rows[i].variables,{i},rows[i].rhs};
        while(!r.variables.empty()){
            work.take();
            auto& p=pivots[static_cast<Id>(r.variables.front())];
            if(p==std::numeric_limits<Id>::max()){p=basis.size();basis.push_back(std::move(r));break;}
            const auto& b=basis[p];
            r.variables=symmetric_difference(r.variables,b.variables,work);
            r.support=symmetric_difference(r.support,b.support,work);
            r.rhs^=b.rhs;
            if(r.variables.empty()&&r.rhs)return r.support;
        }
    }
    return {};
}

// A row incident to a variable of degree one cannot have coefficient
// one in any zero-sum row dependency. Repeated removal therefore
// preserves every contradiction dependency, including its provenance.
// The remaining connected components are independent GF(2) systems.
List peeled_dependency(const std::vector<Equation>& rows,int n,Work& work,ParityResult& result){
    const Id nv=static_cast<Id>(n)+1;
    std::vector<List> incidence(nv);
    std::vector<Id> degree(nv,0);
    std::vector<std::uint8_t> live(rows.size(),1),seen_var(nv,0),seen_row(rows.size(),0);
    for(Id i=0;i<rows.size();++i)for(int v:rows[i].variables){
        work.take();const auto k=static_cast<Id>(v);incidence[k].push_back(i);++degree[k];
    }
    List leaves;
    for(Id v=1;v<nv;++v){work.take();if(degree[v]==1)leaves.push_back(v);}
    for(Id head=0;head<leaves.size();++head){
        work.take();const auto v=leaves[head];if(degree[v]!=1)continue;
        Id row=rows.size();
        for(Id i:incidence[v]){work.take();if(live[i]){row=i;break;}}
        if(row==rows.size())throw std::logic_error("parity peel degree invariant");
        live[row]=0;++result.peeled_rows;
        for(int x:rows[row].variables){
            work.take();auto& d=degree[static_cast<Id>(x)];
            if(!d)throw std::logic_error("parity peel underflow");
            if(--d==1)leaves.push_back(static_cast<Id>(x));
        }
    }
    for(Id seed=0;seed<rows.size();++seed){
        work.take();if(!live[seed]||seen_row[seed])continue;
        ++result.residual_components;
        List ids{seed};seen_row[seed]=1;bool even=true,charge=false;
        for(Id j=0;j<ids.size();++j){
            work.take();const auto& row=rows[ids[j]];charge^=row.rhs;
            for(int x:row.variables){
                const auto v=static_cast<Id>(x);work.take();
                if(seen_var[v])continue;
                seen_var[v]=1;even&=(degree[v]%2==0);
                for(Id i:incidence[v]){
                    work.take();if(live[i]&&!seen_row[i]){seen_row[i]=1;ids.push_back(i);}
                }
            }
        }
        if(even&&charge)return ids;
        // Exact sparse elimination per component. No global row-count
        // cutoff. Charge all XOR work, and cap stored basis cells at 4M
        // including provenance. Skip a component on storage exhaustion
        // rather than declaring it satisfiable.
        struct Reduced{Clause variables;List support;bool rhs;};
        std::map<int,Id> pivots;
        std::vector<Reduced> basis;
        constexpr std::uint64_t cell_cap=4000000;
        std::uint64_t cells=0;
        bool exhausted=false;
        for(Id i:ids){
            work.take();Reduced row{rows[i].variables,{i},rows[i].rhs};
            while(!row.variables.empty()){
                work.take();
                const int v=row.variables.front();const auto it=pivots.find(v);
                if(it==pivots.end()){
                    const auto size=row.variables.size()+row.support.size();
                    if(size>cell_cap-cells){exhausted=true;break;}
                    cells+=size;result.elimination_cells=std::max(result.elimination_cells,cells);
                    pivots.emplace(v,basis.size());basis.push_back(std::move(row));break;
                }
                const auto& b=basis[it->second];
                row.variables=symmetric_difference(row.variables,b.variables,work);
                row.support=symmetric_difference(row.support,b.support,work);
                row.rhs^=b.rhs;
                if(row.variables.empty()&&row.rhs)return row.support;
                if(row.variables.size()+row.support.size()>cell_cap){exhausted=true;break;}
            }
            if(exhausted)break;
        }
    }
    return {};
}

class Certificate {
    struct Node {int left=0,right=0,root=0;};
    std::vector<Node> nodes_{{}};
    std::vector<int> leaves_;
    std::unordered_map<std::uint64_t,int> node_cache_,gate_cache_;
    Work& work_;
    ParityResult& result_;
    int fresh_;
    std::uint64_t proof_literals_=0;
    bool compact_,lrat_,locality_,sliced_;
    int originals_;
    std::uint64_t hint_count_=0;
    static constexpr Id original_id=std::numeric_limits<Id>::max();
    struct ClauseHash {
        std::size_t operator()(const Clause& c)const noexcept{
            std::size_t h=0;
            for(int l:c)h^=std::hash<int>{}(l)+static_cast<std::size_t>(0x9e3779b9U)+(h<<6U)+(h>>2U);
            return h;
        }
    };
    std::unordered_map<Clause,Id,ClauseHash> records_;
    std::unordered_map<Clause,int,ClauseHash> original_ids_;
    std::vector<Id> last_;
    int root(int node)const{return nodes_[static_cast<Id>(node)].root;}
    static bool normalize(Clause& c){
        std::sort(c.begin(),c.end());c.erase(std::unique(c.begin(),c.end()),c.end());
        for(int l:c)if(std::binary_search(c.begin(),c.end(),-l))return false;
        return true;
    }
    int lrat_id(Clause c)const{
        if(!normalize(c))throw std::logic_error("LRAT tautological premise");
        const auto it=records_.find(c);
        if(it==records_.end())throw std::logic_error("missing LRAT premise");
        if(it->second==original_id){
            const auto o=original_ids_.find(c);
            if(o==original_ids_.end())throw std::logic_error("missing LRAT original ID");
            return o->second;
        }
        return originals_+1+static_cast<int>(it->second);
    }
    Id emit(Clause c,bool definition=false,std::vector<int> hints={}){
        work_.take(1+c.size());
        Clause key;
        if(compact_){key=c;if(!normalize(key))return original_id;
            const auto found=records_.find(key);
            if(found!=records_.end())return found->second;}
        if(!definition&&!normalize(c))return original_id;
        if(result_.proof.size()>=max_records||c.size()>max_literals-proof_literals_)throw Stop{3};
        const Id id=result_.proof.size();
        if(lrat_){
            if(!definition&&hints.empty())throw std::logic_error("missing LRAT RUP hints");
            if(hints.size()>48000000-hint_count_)throw Stop{3};
            work_.take(hints.size());hint_count_+=hints.size();
            result_.hints.push_back(std::move(hints));
        }
        if(compact_){records_.emplace(std::move(key),id);last_.push_back(id);}
        proof_literals_+=c.size();result_.proof.push_back(std::move(c));
        result_.attempted_records=result_.proof.size();result_.attempted_literals=proof_literals_;
        return id;
    }
    void touch(Id id){
        if(!compact_||id==original_id)return;
        if(id>=last_.size()||result_.proof.empty())throw std::logic_error("invalid proof lifetime");
        last_[id]=std::max(last_[id],result_.proof.size()-1);
    }
    void mark(Clause c){
        if(!compact_||!normalize(c))return;
        const auto it=records_.find(c);
        if(it==records_.end())throw std::logic_error("missing retained proof premise");
        touch(it->second);
    }
    void mark_gate(int a,int b,int c){
        if(!a||!b||a==b)return;
        mark({c,a,-b});mark({c,-a,b});mark({-c,a,b});mark({-c,-a,-b});
    }
    void mark_eq(int a,int b){
        if(a==b)return;
        if(!a){mark({-b});return;}
        if(!b){mark({-a});return;}
        mark({-a,b});mark({a,-b});
    }
    void mark_tree(int id){
        if(!compact_||!id)return;
        const auto n=nodes_[static_cast<Id>(id)];
        if(!n.left&&!n.right)return;
        mark_gate(root(n.left),root(n.right),n.root);
        mark_tree(n.left);mark_tree(n.right);
    }
    void slice_dependencies(){
        const Id count=result_.proof.size();
        if(count==0||result_.hints.size()!=count||!result_.proof.back().empty())
            throw std::logic_error("proof slice shape");
        std::vector<std::uint8_t> keep(count,0);
        keep.back()=1;
        // Exact backward dependency closure of the final empty clause.
        // Positive antecedents are unit-propagation witnesses; negative
        // antecedents enumerate the opposite-pivot clauses of fresh RAT
        // definitions. Removing other additions cannot introduce an
        // additional opposite-pivot obligation.
        for(Id i=count;i>0;--i){
            work_.take();
            if(!keep[i-1])continue;
            for(int h:result_.hints[i-1]){
                work_.take();
                if(!h)throw std::logic_error("zero proof hint");
                const int id=h<0?-h:h;
                if(id<=originals_)continue;
                const Id dep=static_cast<Id>(id-originals_-1);
                if(dep>=i-1)throw std::logic_error("noncausal proof hint");
                keep[dep]=1;
            }
        }
        std::vector<Id> remap(count,original_id);
        Id used=0;
        for(Id i=0;i<count;++i){work_.take();if(keep[i])remap[i]=used++;}
        std::vector<Clause> proof,hints;
        proof.reserve(used);hints.reserve(used);
        last_.assign(used,0);proof_literals_=0;
        for(Id i=0;i<count;++i){
            work_.take();
            if(!keep[i])continue;
            const Id next=remap[i];
            auto& hs=result_.hints[i];
            last_[next]=next;
            for(int& h:hs){
                work_.take();
                const int id=h<0?-h:h;
                if(id<=originals_)continue;
                const Id dep=remap[static_cast<Id>(id-originals_-1)];
                if(dep==original_id||dep>=next)throw std::logic_error("missing retained antecedent");
                last_[dep]=std::max(last_[dep],next);
                const int mapped=originals_+1+static_cast<int>(dep);
                h=h<0?-mapped:mapped;
            }
            proof_literals_+=result_.proof[i].size();
            proof.push_back(std::move(result_.proof[i]));hints.push_back(std::move(hs));
        }
        result_.pruned_records=count-used;
        result_.proof.swap(proof);result_.hints.swap(hints);
        // Original clause IDs remain unchanged. No original clause or
        // unit is deleted by the subsequent scheduling phase.
    }
    void schedule(){
        if(!compact_)return;
        if(sliced_)slice_dependencies();
        // Never delete originals, units, or the final empty clause.
        // Keeping extra clauses is harmless: non-definition steps are RUP,
        // and every definition pivot is new. Choose early lifetimes first
        // without enlarging the original total proof-size limits.
        std::vector<std::pair<Id,Id>> candidates;
        const auto end=result_.proof.size()-1;
        for(Id i=0;i<end;++i){
            work_.take();
            if(last_[i]<end&&result_.proof[i].size()>1)candidates.emplace_back(last_[i],i);
        }
        std::sort(candidates.begin(),candidates.end());
        for(auto event:candidates){
            const auto size=result_.proof[event.second].size();
            if(result_.proof.size()+result_.deletions.size()>=max_records)break;
            if(size>max_literals-proof_literals_)continue;
            work_.take(1+size);proof_literals_+=size;
            result_.deletions.push_back(event);
        }
    }
    int gate(int a,int b) {
        if(a==0)return b;
        if(b==0)return a;
        if(a==b)return 0;
        const auto key=pair_key(a,b);
        const auto found=gate_cache_.find(key);
        if(found!=gate_cache_.end())return found->second;
        if(fresh_>=std::numeric_limits<int>::max()/2-1)throw Stop{4};
        const int c=++fresh_;
        // The fresh first literal is the RAT pivot. Opposite-pivot
        // resolvents of the definition are tautologies.
        emit({c,a,-b},true);emit({c,-a,b},true);
        std::vector<int> rat_hints;
        if(lrat_){rat_hints={-lrat_id({c,a,-b}),-lrat_id({c,-a,b})};
            std::sort(rat_hints.begin(),rat_hints.end(),[](int x,int y){return -x < -y;});}
        emit({-c,a,b},true,rat_hints);emit({-c,-a,-b},true,rat_hints);
        if(lrat_){mark({c,a,-b});mark({c,-a,b});}
        gate_cache_.emplace(key,c);
        return c;
    }
    int leaf(int v) {
        auto& id=leaves_[static_cast<Id>(v)];
        if(id==0){id=static_cast<int>(nodes_.size());nodes_.push_back({0,0,v});}
        return id;
    }
    int join(int a,int b){
        if(!a&&!b)return 0;
        // Ordered node IDs, since interval positions are significant.
        const auto key=(static_cast<std::uint64_t>(static_cast<unsigned>(a))<<32U)|static_cast<unsigned>(b);
        const auto found=node_cache_.find(key);
        if(found!=node_cache_.end())return found->second;
        work_.take();
        const int id=static_cast<int>(nodes_.size());
        nodes_.push_back({a,b,gate(root(a),root(b))});
        node_cache_.emplace(key,id);
        return id;
    }
    int singleton(int v,int lo,int hi){
        work_.take();
        if(lo==hi)return leaf(v);
        const int mid=lo+(hi-lo)/2;
        return v<=mid?join(singleton(v,lo,mid),0):join(0,singleton(v,mid+1,hi));
    }

    // Exhaustive Shannon split over at most six local atoms.
    // Leaf clauses are RUP by gate propagation; each internal clause
    // is RUP by resolving the two already-proven guarded children.
    Id split(Clause& c,const Clause& atoms,Id at){
        if(at==atoms.size())return emit(c);
        c.push_back(atoms[at]);const Id left=split(c,atoms,at+1);
        c.back()=-atoms[at];const Id right=split(c,atoms,at+1);
        c.pop_back();const Id parent=emit(c);touch(left);touch(right);return parent;
    }
    void prove(Clause target,Clause atoms){
        atoms.erase(std::remove(atoms.begin(),atoms.end(),0),atoms.end());
        std::sort(atoms.begin(),atoms.end());
        atoms.erase(std::unique(atoms.begin(),atoms.end()),atoms.end());
        split(target,atoms,0);
    }
    // Small local proof calculus. Definitions and child equivalences have
    // already been emitted to DRAT. Local propagation is merely a search
    // oracle for shorter RUP derivations, not a new inference rule.
    struct Local {
        struct Bits {std::uint32_t p=0,n=0;};
        std::vector<int> vars;
        std::vector<Bits> clauses;
        std::vector<Clause> premises;
        std::uint32_t bit(int v){
            auto it=std::find(vars.begin(),vars.end(),v);
            if(it==vars.end()){
                if(vars.size()>=32)throw std::logic_error("local parity cone too wide");
                vars.push_back(v);return 1U<<(vars.size()-1);
            }
            return 1U<<static_cast<unsigned>(it-vars.begin());
        }
        void add(const Clause& c){
            Bits b;for(int l:c)(l>0?b.p:b.n)|=bit(var(l));
            clauses.push_back(b);premises.push_back(c);
        }
        void gate(int a,int b,int c){
            if(!a||!b||a==b)return;
            add({c,a,-b});add({c,-a,b});add({-c,a,b});add({-c,-a,-b});
        }
        void eq(int a,int b){
            if(a==b)return;
            if(!a){add({-b});return;}
            if(!b){add({-a});return;}
            add({-a,b});add({a,-b});
        }
        bool rup(const Clause& c,std::uint32_t& assigned,List* hints=nullptr){
            std::uint32_t t=0,f=0;
            for(int l:c)(l>0?f:t)|=bit(var(l));
            if(t&f)return true;
            bool changed=true;
            while(changed){
                changed=false;
                for(Id i=0;i<clauses.size();++i){
                    const auto b=clauses[i];
                    if((b.p&t)||(b.n&f))continue;
                    const auto free=(b.p|b.n)&~(t|f);
                    if(!free){if(hints)hints->push_back(i);return true;}
                    if((free&(free-1U))!=0)continue;
                    if(hints)hints->push_back(i);
                    if(b.p&free)t|=free;else f|=free;
                    changed=true;
                }
            }
            assigned=t|f;return false;
        }
    };
    Id local_split(Clause& c,const Clause& atoms,Local& local){
        work_.take();
        std::uint32_t assigned=0;
        List trail;
        if(local.rup(c,assigned,lrat_?&trail:nullptr)){
            std::vector<int> hints;
            if(lrat_)for(Id id:trail)hints.push_back(lrat_id(local.premises[id]));
            return emit(c,false,std::move(hints));
        }
        int pivot=0;
        for(int v:atoms)if(!(assigned&local.bit(v))){pivot=v;break;}
        if(!pivot)throw std::logic_error("local parity equality is not forced");
        c.push_back(pivot);const Id left=local_split(c,atoms,local);
        std::vector<int> hints;
        if(lrat_)hints.push_back(lrat_id(c));
        c.back()=-pivot;const Id right=local_split(c,atoms,local);
        if(lrat_)hints.push_back(lrat_id(c));
        c.pop_back();const Id parent=emit(c,false,std::move(hints));touch(left);touch(right);return parent;
    }
    void local_tree(int id,Local& local){
        if(!id)return;
        const auto n=nodes_[static_cast<Id>(id)];
        if(!n.left&&!n.right)return;
        local_tree(n.left,local);local_tree(n.right,local);
        local.gate(root(n.left),root(n.right),n.root);
    }
    void local_row(const Equation& row,int tree){
        Local local;local_tree(tree,local);
        for(unsigned mask=0;mask<(1U<<row.variables.size());++mask){
            if(((std::popcount(mask)&1)!=0)==row.rhs)continue;
            Clause c;for(Id j=0;j<row.variables.size();++j)
                c.push_back((mask&(1U<<j))?-row.variables[j]:row.variables[j]);
            local.add(c);
        }
        const int r=root(tree);local_prove({row.rhs?r:-r},row.variables,local);
        if(compact_)for(const auto& premise:local.premises)mark(premise);
    }
    void local_prove(Clause c,Clause atoms,Local& local){
        atoms.erase(std::remove(atoms.begin(),atoms.end(),0),atoms.end());
        std::sort(atoms.begin(),atoms.end());
        atoms.erase(std::unique(atoms.begin(),atoms.end()),atoms.end());
        local_split(c,atoms,local);
    }
    void local_equivalent(int a,int b,const Clause& atoms,Local& local){
        if(a==b)return;
        if(!a){local_prove({-b},atoms,local);return;}
        if(!b){local_prove({-a},atoms,local);return;}
        local_prove({-a,b},atoms,local);
        local.add({-a,b});
        local_prove({a,-b},atoms,local);
    }
    void equivalent(int a,int b,const Clause& atoms){
        if(a==b)return;
        if(!a){prove({-b},atoms);return;}
        if(!b){prove({-a},atoms);return;}
        prove({-a,b},atoms);prove({a,-b},atoms);
    }
    int merge(int a,int b){
        work_.take();
        if(!a)return b;
        if(!b)return a;
        if(a==b)return 0;
        // Copy nodes: recursive insertion may reallocate nodes_.
        const auto x=nodes_[static_cast<Id>(a)],y=nodes_[static_cast<Id>(b)];
        if((!x.left&&!x.right)||(!y.left&&!y.right))throw std::logic_error("misaligned parity trie");
        const int l=merge(x.left,y.left),r=merge(x.right,y.right);
        const int out=join(l,r);
        const int raw=gate(x.root,y.root);
        // Child merges have proved their equivalences before this step.
        // Every assignment to the four child roots propagates both sides.
        if(raw!=root(out)){
            const int xl=root(x.left),xr=root(x.right),yl=root(y.left),yr=root(y.right);
            const int lr=gate(xl,yl),rr=gate(xr,yr);
            Local local;
            local.gate(xl,xr,x.root);local.gate(yl,yr,y.root);
            local.gate(x.root,y.root,raw);
            local.gate(xl,yl,lr);local.gate(xr,yr,rr);
            local.eq(lr,root(l));local.eq(rr,root(r));
            local.gate(root(l),root(r),root(out));
            local_equivalent(raw,root(out),{xl,xr,yl,yr},local);
            if(compact_)for(const auto& premise:local.premises)mark(premise);
        }
        return out;
    }
    struct Term{int node;bool value;};
    // Build the canonical row trie directly, without proving identities
    // for intermediate singleton sums. Positions are separate from CNF IDs.
    int direct_tree(const Clause& ordered,const std::vector<int>& rank,
                    Id begin,Id end,int lo,int hi){
        work_.take();
        if(begin==end)return 0;
        if(lo==hi){
            if(end-begin!=1)throw std::logic_error("duplicate direct trie leaf");
            return leaf(ordered[begin]);
        }
        const int mid=lo+(hi-lo)/2;
        Id split=begin;
        while(split<end&&rank[static_cast<Id>(ordered[split])]<=mid){work_.take();++split;}
        const int l=direct_tree(ordered,rank,begin,split,lo,mid);
        const int r=direct_tree(ordered,rank,split,end,mid+1,hi);
        return join(l,r);
    }

    struct MergePlan {
        struct Item {Id source=0,left=0,right=0;Clause support;bool leaf=false;};
        std::vector<Item> items;
        std::vector<int> rank;
        Id root=0;
        int active_variables=0;
    };
    MergePlan plan(const std::vector<Equation>& rows,const List& ids,int n){
        MergePlan p;
        p.rank.assign(static_cast<Id>(n)+1,0);
        List frontier;
        for(Id id:ids){frontier.push_back(p.items.size());p.items.push_back({id,0,0,rows[id].variables,true});}
        // Deterministic heavy-edge matching of equation groups. Pair only
        // live disjoint groups; the support of a parent is exact GF(2)
        // symmetric difference. Restrict fanout to bound dense incidence.
        std::vector<List> incidence(static_cast<Id>(n)+1);
        while(frontier.size()>1){
            for(auto& list:incidence)list.clear();
            for(Id i=0;i<frontier.size();++i)
                for(int v:p.items[frontier[i]].support){work_.take();incidence[static_cast<Id>(v)].push_back(i);}
            std::vector<bool> used(frontier.size(),false);
            List next;
            Id fallback=0;
            for(Id i=0;i<frontier.size();++i){
                work_.take();
                if(used[i])continue;
                used[i]=true;
                std::map<Id,unsigned> overlap;
                for(int v:p.items[frontier[i]].support){
                    const auto& incident=incidence[static_cast<Id>(v)];
                    unsigned scanned=0;
                    for(Id j:incident){
                        work_.take();
                        if(!used[j])++overlap[j];
                        if(++scanned>=64)break;
                    }
                }
                Id best=frontier.size();unsigned score=0;
                for(const auto& [j,count]:overlap){
                    if(best==frontier.size()||count>score||
                       (count==score&&p.items[frontier[j]].support.size()<p.items[frontier[best]].support.size())){
                        best=j;score=count;
                    }
                }
                if(best==frontier.size()){
                    while(fallback<frontier.size()&&used[fallback]){work_.take();++fallback;}
                    if(fallback==frontier.size()){next.push_back(frontier[i]);continue;}
                    best=fallback;
                }
                used[best]=true;
                const Id left=frontier[i],right=frontier[best];
                auto support=symmetric_difference(p.items[left].support,p.items[right].support,work_);
                next.push_back(p.items.size());
                p.items.push_back({0,left,right,std::move(support),false});
            }
            frontier.swap(next);
        }
        p.root=frontier.front();
        if(!p.items[p.root].support.empty())throw std::logic_error("nonempty proof plan root");
        // Traverse the coarsening tree in leaf order. Rank an original
        // variable at its first occurrence, keeping nearby row supports
        // close in the interval trie. Never rename a literal in the proof.
        List stack{p.root};
        while(!stack.empty()){
            work_.take();const auto id=stack.back();stack.pop_back();
            const auto& x=p.items[id];
            if(x.leaf){
                for(int v:x.support){work_.take();if(!p.rank[static_cast<Id>(v)])p.rank[static_cast<Id>(v)]=++p.active_variables;}
            }else{stack.push_back(x.right);stack.push_back(x.left);}
        }
        return p;
    }
    // At a term-combination root, both input parities are already proved
    // units. Prove the output unit directly in the local cone instead of
    // introducing another raw XOR and proving two unnecessary equalities.
    Term combine_local(Term a,Term b){
        work_.take();
        if(!a.node)return b;
        if(!b.node)return a;
        const bool value=a.value!=b.value;
        Local local;
        local.add({a.value?root(a.node):-root(a.node)});
        local.add({b.value?root(b.node):-root(b.node)});
        if(a.node==b.node){
            if(value)local_prove({}, {},local);
            if(compact_)for(const auto& premise:local.premises)mark(premise);
            return {0,value};
        }
        const auto x=nodes_[static_cast<Id>(a.node)],y=nodes_[static_cast<Id>(b.node)];
        if((!x.left&&!x.right)||(!y.left&&!y.right))throw std::logic_error("misaligned local parity trie");
        const int l=merge(x.left,y.left),r=merge(x.right,y.right);
        const int out=join(l,r);
        const int xl=root(x.left),xr=root(x.right),yl=root(y.left),yr=root(y.right);
        const int lr=gate(xl,yl),rr=gate(xr,yr);
        local.gate(xl,xr,x.root);local.gate(yl,yr,y.root);
        local.gate(xl,yl,lr);local.gate(xr,yr,rr);
        local.eq(lr,root(l));local.eq(rr,root(r));
        local.gate(root(l),root(r),root(out));
        if(root(out))local_prove({value?root(out):-root(out)},{xl,xr,yl,yr},local);
        else if(value)local_prove({}, {xl,xr,yl,yr},local);
        if(compact_)for(const auto& premise:local.premises)mark(premise);
        return {out,value};
    }
    bool build_local(const std::vector<Equation>& rows,const List& ids,int n){
        auto p=plan(rows,ids,n);
        std::vector<Term> terms(p.items.size(),{0,false});
        // Process plan nodes in topological order (all leaves then parents).
        for(Id i=0;i<p.items.size();++i){
            work_.take();const auto& item=p.items[i];
            if(item.leaf){
                const auto& row=rows[item.source];
                auto ordered=row.variables;
                std::sort(ordered.begin(),ordered.end(),[&](int a,int b){return p.rank[static_cast<Id>(a)]<p.rank[static_cast<Id>(b)];});
                const int tree=direct_tree(ordered,p.rank,0,ordered.size(),1,p.active_variables);
                if(!root(tree))throw std::logic_error("empty source parity row");
                local_row(row,tree);
                terms[i]={tree,row.rhs};
            }else{
                auto t=combine_local(terms[item.left],terms[item.right]);
                if(!t.node&&t.value){
                    result_.proof_variables=fresh_;result_.extensions=static_cast<std::uint64_t>(fresh_-n);
                    schedule();return true;
                }
                terms[i]=t;
            }
        }
        throw std::logic_error("locality plan failed to derive contradiction");
    }
    Term combine(Term a,Term b){
        const int out=merge(a.node,b.node);
        const int raw=gate(root(a.node),root(b.node));
        const bool value=a.value!=b.value;
        // Raw may be a simplified XOR of identical roots. If their
        // proved units disagree, the empty clause is already RUP.
        if(lrat_){
            Local local;
            if(root(a.node))local.add({a.value?root(a.node):-root(a.node)});
            if(root(b.node))local.add({b.value?root(b.node):-root(b.node)});
            local.gate(root(a.node),root(b.node),raw);local.eq(raw,root(out));
            if(!raw&&value)local_prove({}, {},local);
            else{
                if(raw){Clause unit{value?raw:-raw};local_prove(unit,{},local);local.add(unit);}
                if(root(out))local_prove({value?root(out):-root(out)},{},local);
                else if(value)local_prove({}, {},local);
            }
            for(const auto& premise:local.premises)mark(premise);
        }else if(!raw&&value)emit({});
        else{
            if(raw)emit({value?raw:-raw});
            if(root(out))emit({value?root(out):-root(out)});
            else if(value)emit({});
        }
        if(compact_){
            if(root(a.node))mark({a.value?root(a.node):-root(a.node)});
            if(root(b.node))mark({b.value?root(b.node):-root(b.node)});
            mark_gate(root(a.node),root(b.node),raw);
            if(raw)mark({value?raw:-raw});
            mark_eq(raw,root(out));
        }
        return {out,value};
    }
public:
    Certificate(const Formula& formula,Work& work,ParityResult& result,bool compact,bool lrat,bool locality,bool sliced)
        :leaves_(static_cast<Id>(formula.variables)+1),work_(work),result_(result),fresh_(formula.variables),compact_(compact||lrat||sliced),lrat_(lrat||sliced),locality_(locality||sliced),sliced_(sliced),originals_(static_cast<int>(formula.clauses.size())){
        if(compact_)for(Id i=0;i<formula.clauses.size();++i){
            auto c=formula.clauses[i];work_.take(1+c.size());
            const auto old_size=c.size();
            if(c.empty()||c.size()>12||!normalize(c)||(lrat_&&old_size!=c.size()))continue;
            if(lrat_)original_ids_.emplace(c,static_cast<int>(i)+1);
            records_.emplace(std::move(c),original_id);
        }
    }
    bool build(const std::vector<Equation>& rows,const List& ids,int n){
        // Recheck the algebraic dependency independently of discovery.
        std::vector<bool> odd(static_cast<Id>(n)+1,false);bool charge=false;
        for(Id i:ids){charge^=rows[i].rhs;for(int v:rows[i].variables){work_.take();odd[static_cast<Id>(v)]=!odd[static_cast<Id>(v)];}}
        if(!charge||std::any_of(odd.begin(),odd.end(),[](bool x){return x;}))
            throw std::logic_error("invalid parity dependency");
        if(locality_)return build_local(rows,ids,n);
        std::vector<Term> terms;
        terms.reserve(ids.size());
        for(Id i:ids){
            const auto& row=rows[i];
            int tree=0;
            // Each singleton has disjoint support; merge proves equality
            // of intermediate XOR gates as necessary.
            for(int v:row.variables)tree=merge(tree,singleton(v,1,n));
            const int lit=root(tree);
            if(!lit)throw std::logic_error("empty source parity row");
            if(lrat_)local_row(row,tree);
            else{prove({row.rhs?lit:-lit},row.variables);mark_tree(tree);}
            terms.push_back({tree,row.rhs});
        }
        while(terms.size()>1){
            std::vector<Term> next;next.reserve((terms.size()+1)/2);
            for(Id i=0;i<terms.size();i+=2){
                if(i+1==terms.size())next.push_back(terms[i]);
                else{
                    auto t=combine(terms[i],terms[i+1]);
                    if(!t.node&&t.value){
                        result_.proof_variables=fresh_;result_.extensions=static_cast<std::uint64_t>(fresh_-n);
                        schedule();return true;
                    }
                    next.push_back(t);
                }
            }
            terms.swap(next);
        }
        if(terms.size()!=1||terms[0].node!=0||!terms[0].value)
            throw std::logic_error("parity dependency did not reduce to contradiction");
        if(lrat_)throw std::logic_error("missing explicit local contradiction");
        emit({});result_.proof_variables=fresh_;result_.extensions=static_cast<std::uint64_t>(fresh_-n);
        schedule();return true;
    }
};
}

ParityResult refute_parity(const Formula& formula,std::uint64_t budget,
    const std::function<bool()>& interrupted,bool compact,bool lrat,bool locality,bool sliced,bool large){
    ParityResult result;
    if(formula.variables<1||formula.variables>200000||formula.clauses.size()>1000000||budget==0||interrupted())return result;
    Work work{result.work,budget,interrupted};
    try {
        const auto rows=extract(formula,work);
        result.equations=rows.size();
        if(rows.empty())return result;
        auto support=component_dependency(rows,formula.variables,work);
        if(support.empty())support=gaussian_dependency(rows,formula.variables,work);
        if(support.empty()&&large&&rows.size()>4096)support=peeled_dependency(rows,formula.variables,work,result);
        if(support.empty())return result;
        result.dependency_rows=support.size();
        Certificate certificate(formula,work,result,compact,lrat,locality,sliced);
        if(certificate.build(rows,support,formula.variables)&&!interrupted()){
            result.refuted=true;return result;
        }
        result.abort_reason=2;
    }catch(const Stop& stop){result.abort_reason=stop.reason;}
    // Transactional failure: no partial proof is exposed to CDCL.
    result.proof.clear();result.deletions.clear();result.hints.clear();result.extensions=0;result.proof_variables=0;
    return result;
}
std::uint64_t write_parity_lrat(const ParityResult& r,std::size_t original,const std::filesystem::path& output){
    if(!r.refuted||r.hints.size()!=r.proof.size()||r.proof.empty()||!r.proof.back().empty())
        throw std::logic_error("LRAT certificate shape");
    std::ofstream out(output,std::ios::out|std::ios::trunc|std::ios::binary);
    if(!out)throw std::runtime_error("cannot open LRAT proof output");
    std::size_t cursor=0;
    for(std::size_t i=0;i<r.proof.size();++i){
        const auto id=original+1+i;out<<id<<' ';
        for(int lit:r.proof[i])out<<lit<<' ';
        out<<"0 ";for(int hint:r.hints[i])out<<hint<<' ';out<<"0\n";
        if(cursor<r.deletions.size()&&r.deletions[cursor].first==i){
            out<<id<<" d ";
            while(cursor<r.deletions.size()&&r.deletions[cursor].first==i)
                out<<original+1+r.deletions[cursor++].second<<' ';
            out<<"0\n";
        }
    }
    if(cursor!=r.deletions.size())throw std::logic_error("LRAT deletion shape");
    out.flush();if(!out)throw std::runtime_error("LRAT proof write failed");
    out.close();if(out.fail())throw std::runtime_error("LRAT close failed");
    return std::filesystem::file_size(output);
}
} // namespace satsolv
