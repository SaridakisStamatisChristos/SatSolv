#include "satsolv/parity.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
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
struct Stop {};
struct Work {
    std::uint64_t& used;
    std::uint64_t cap;
    const std::function<bool()>& stop;
    std::uint64_t next_check=0;
    void take(std::uint64_t cost=1) {
        if(cost>cap-used)throw Stop{};
        used+=cost;
        if(used>=next_check){next_check=used+1024;if(stop())throw Stop{};}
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

class Certificate {
    struct Node {int left=0,right=0,root=0;};
    std::vector<Node> nodes_{{}};
    std::vector<int> leaves_;
    std::unordered_map<std::uint64_t,int> node_cache_,gate_cache_;
    Work& work_;
    ParityResult& result_;
    int fresh_;
    std::uint64_t proof_literals_=0;
    int root(int node)const{return nodes_[static_cast<Id>(node)].root;}
    void emit(Clause c,bool definition=false){
        work_.take(1+c.size());
        if(result_.proof.size()>=max_records||c.size()>max_literals-proof_literals_)throw Stop{};
        if(!definition){
            std::sort(c.begin(),c.end());
            c.erase(std::unique(c.begin(),c.end()),c.end());
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l))return;
        }
        proof_literals_+=c.size();result_.proof.push_back(std::move(c));
    }
    int gate(int a,int b) {
        if(a==0)return b;
        if(b==0)return a;
        if(a==b)return 0;
        const auto key=pair_key(a,b);
        const auto found=gate_cache_.find(key);
        if(found!=gate_cache_.end())return found->second;
        if(fresh_>=std::numeric_limits<int>::max()/2-1)throw Stop{};
        const int c=++fresh_;
        // The fresh first literal is the RAT pivot. Opposite-pivot
        // resolvents of the definition are tautologies.
        emit({c,a,-b},true);emit({c,-a,b},true);
        emit({-c,a,b},true);emit({-c,-a,-b},true);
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
    void split(Clause& c,const Clause& atoms,Id at){
        if(at==atoms.size()){emit(c);return;}
        c.push_back(atoms[at]);split(c,atoms,at+1);
        c.back()=-atoms[at];split(c,atoms,at+1);
        c.pop_back();emit(c);
    }
    void prove(Clause target,Clause atoms){
        atoms.erase(std::remove(atoms.begin(),atoms.end(),0),atoms.end());
        std::sort(atoms.begin(),atoms.end());
        atoms.erase(std::unique(atoms.begin(),atoms.end()),atoms.end());
        split(target,atoms,0);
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
        equivalent(raw,root(out),{root(x.left),root(x.right),root(y.left),root(y.right)});
        return out;
    }
    struct Term{int node;bool value;};
    Term combine(Term a,Term b){
        const int out=merge(a.node,b.node);
        const int raw=gate(root(a.node),root(b.node));
        const bool value=a.value!=b.value;
        // Raw may be a simplified XOR of identical roots. If their
        // proved units disagree, the empty clause is already RUP.
        if(!raw&&value){emit({});return {0,true};}
        if(raw)emit({value?raw:-raw});
        if(root(out))emit({value?root(out):-root(out)});
        else if(value){emit({});return {0,true};}
        return {out,value};
    }
public:
    Certificate(int n,Work& work,ParityResult& result)
        :leaves_(static_cast<Id>(n)+1),work_(work),result_(result),fresh_(n){}
    bool build(const std::vector<Equation>& rows,const List& ids,int n){
        // Recheck the algebraic dependency independently of discovery.
        std::vector<bool> odd(static_cast<Id>(n)+1,false);bool charge=false;
        for(Id i:ids){charge^=rows[i].rhs;for(int v:rows[i].variables){work_.take();odd[static_cast<Id>(v)]=!odd[static_cast<Id>(v)];}}
        if(!charge||std::any_of(odd.begin(),odd.end(),[](bool x){return x;}))
            throw std::logic_error("invalid parity dependency");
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
            prove({row.rhs?lit:-lit},row.variables);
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
                        return true;
                    }
                    next.push_back(t);
                }
            }
            terms.swap(next);
        }
        if(terms.size()!=1||terms[0].node!=0||!terms[0].value)
            throw std::logic_error("parity dependency did not reduce to contradiction");
        emit({});result_.proof_variables=fresh_;result_.extensions=static_cast<std::uint64_t>(fresh_-n);
        return true;
    }
};
}

ParityResult refute_parity(const Formula& formula,std::uint64_t budget,
    const std::function<bool()>& interrupted){
    ParityResult result;
    if(formula.variables<1||formula.variables>200000||formula.clauses.size()>1000000||budget==0||interrupted())return result;
    Work work{result.work,budget,interrupted};
    try {
        const auto rows=extract(formula,work);
        result.equations=rows.size();
        if(rows.empty())return result;
        auto support=component_dependency(rows,formula.variables,work);
        if(support.empty())support=gaussian_dependency(rows,formula.variables,work);
        if(support.empty())return result;
        result.dependency_rows=support.size();
        Certificate certificate(formula.variables,work,result);
        if(certificate.build(rows,support,formula.variables)&&!interrupted()){
            result.refuted=true;return result;
        }
    }catch(const Stop&){}
    // Transactional failure: no partial proof is exposed to CDCL.
    result.proof.clear();result.extensions=0;result.proof_variables=0;
    return result;
}
} // namespace satsolv
