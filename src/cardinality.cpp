#include "satsolv/parity.hpp"
#include <algorithm>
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
constexpr Id group_cap=4096, witness_cap=160;
int var(int l){return l<0?-l:l;}
Pair key(int a,int b){return {std::min(a,b),std::max(a,b)};}
struct Work {
    ParityResult& out;std::uint64_t budget;const std::function<bool()>& interrupted;
    std::uint64_t next_check=0;
    void take(std::uint64_t n=1){
        if(n>budget-out.work)throw Stop{};
        out.work+=n;
        if(out.work>=next_check){next_check=out.work+1024;if(interrupted())throw Stop{};}
    }
};
struct Group {Clause lits;int id=0;};
struct Grid {
    std::vector<Clause> cells;
    std::vector<int> alo;
    std::vector<std::map<std::pair<Id,Id>,int>> amo;
};
struct Witness {std::vector<Clause> cells;std::vector<int> alo;unsigned kind=0;};
class Discover {
    Work& work;
    const Formula& input;
    bool sparse_hall;
    bool incidence_hall;
    std::map<Pair,int> binary;
    std::vector<Group> groups;
    int exclude(int a,int b){
        work.take();
        if(!a||!b||var(a)==var(b))return 0;
        const auto it=binary.find(key(-a,-b));
        return it==binary.end()?0:it->second;
    }
    bool exact(const Group& g){
        for(Id i=0;i<g.lits.size();++i)for(Id j=i+1;j<g.lits.size();++j)
            if(!exclude(g.lits[i],g.lits[j]))return false;
        return true;
    }
    // A maximum matching with iterative augmenting paths. A single
    // unmatched left root and its alternating closure give |L|=|R|+1.
    Witness hall(const std::vector<Id>& left,const std::vector<Id>& right,
                 const std::map<int,std::vector<Id>>& incidence){
        if(left.empty()||right.empty()||left.size()>group_cap||right.size()>group_cap)return {};
        std::map<Id,Id> right_index;
        for(Id j=0;j<right.size();++j){work.take();right_index.emplace(right[j],j);}
        std::vector<std::vector<std::pair<Id,int>>> edges(left.size());
        for(Id i=0;i<left.size();++i){
            std::set<Id> used;
            for(int l:groups[left[i]].lits){
                work.take();
                const auto& ids=incidence.at(l);
                if(ids.size()!=2)return {};
                const Id other=ids[0]==left[i]?ids[1]:ids[0];
                const auto it=right_index.find(other);
                if(it==right_index.end()||!used.insert(it->second).second)return {};
                edges[i].emplace_back(it->second,l);
            }
        }
        const Id none=std::numeric_limits<Id>::max();
        std::vector<Id> ml(left.size(),none),mr(right.size(),none);
        auto search=[&](Id root,std::vector<Id>& parent,std::vector<std::uint8_t>& seen)->Id{
            parent.assign(right.size(),none);seen.assign(left.size(),0);
            std::vector<Id> queue{root};seen[root]=1;
            for(Id head=0;head<queue.size();++head){
                work.take();const Id u=queue[head];
                for(const auto& e:edges[u]){
                    work.take();const Id v=e.first;
                    if(parent[v]!=none)continue;
                    parent[v]=u;
                    if(mr[v]==none)return v;
                    if(!seen[mr[v]]){seen[mr[v]]=1;queue.push_back(mr[v]);}
                }
            }
            return none;
        };
        std::vector<Id> parent;std::vector<std::uint8_t> seen;
        for(Id i=0;i<left.size();++i){
            work.take();Id v=search(i,parent,seen);
            while(v!=none){work.take();const Id u=parent[v],old=ml[u];ml[u]=v;mr[v]=u;v=old;}
        }
        for(Id root=0;root<left.size();++root){
            work.take();if(ml[root]!=none)continue;
            if(search(root,parent,seen)!=none)throw std::logic_error("cardinality matching not maximal");
            std::vector<Id> ls,rs;
            for(Id i=0;i<seen.size();++i)if(seen[i])ls.push_back(i);
            for(Id j=0;j<parent.size();++j)if(parent[j]!=none)rs.push_back(j);
            if(ls.size()!=rs.size()+1||ls.size()>witness_cap||rs.empty())continue;
            Witness w;w.kind=1;
            std::map<Id,Id> column;std::set<int> variables;
            for(Id j=0;j<rs.size();++j)column.emplace(rs[j],j);
            bool valid=true;
            for(Id i:ls){
                Clause row(rs.size(),0);
                for(const auto& e:edges[i]){
                    work.take();const auto it=column.find(e.first);
                    if(it==column.end()||!variables.insert(var(e.second)).second){valid=false;break;}
                    row[it->second]=e.second;
                }
                if(!valid)break;
                w.cells.push_back(std::move(row));w.alo.push_back(groups[left[i]].id);
            }
            if(valid)return w;
        }
        return {};
    }
    Witness matching(){
        std::vector<std::uint8_t> active(groups.size(),0);
        std::map<int,std::vector<Id>> incidence;
        for(Id i=0;i<groups.size();++i)if(exact(groups[i])){
            active[i]=1;
            for(int l:groups[i].lits){work.take();incidence[l].push_back(i);}
        }
        std::vector<int> color(groups.size(),-1);
        for(Id seed=0;seed<groups.size();++seed){
            work.take();if(!active[seed]||color[seed]>=0)continue;
            std::vector<Id> q{seed},sides[2];color[seed]=0;bool valid=true;
            for(Id head=0;head<q.size();++head){
                const Id i=q[head];sides[color[i]].push_back(i);
                for(int l:groups[i].lits){
                    work.take();const auto& occ=incidence.at(l);
                    if(occ.size()!=2)valid=false;
                    for(Id j:occ){
                        work.take();if(i==j)continue;
                        if(color[j]<0){color[j]=1-color[i];q.push_back(j);}
                        else if(color[j]==color[i])valid=false;
                    }
                }
            }
            if(!valid)continue;
            auto w=hall(sides[0],sides[1],incidence);if(w.kind)return w;
            w=hall(sides[1],sides[0],incidence);if(w.kind)return w;
        }
        return {};
    }
    // For disjoint equal-width ALO rows, align other rows to an anchor
    // by exact binary exclusion bijections. A clique of width+1 rows
    // with pairwise verified aligned exclusions is a pigeonhole witness.
    Witness aligned(){
        for(Id width=3;width<=32;++width){
            std::vector<Id> rows;std::set<int> occupied;
            for(Id i=0;i<groups.size();++i){
                work.take();if(groups[i].lits.size()!=width)continue;
                bool disjoint=true;
                for(int l:groups[i].lits)if(occupied.contains(var(l)))disjoint=false;
                if(!disjoint)continue;
                rows.push_back(i);for(int l:groups[i].lits)occupied.insert(var(l));
                if(rows.size()>=128)break;
            }
            if(rows.size()<=width)continue;
            for(Id anchor=0;anchor<rows.size();++anchor){
                work.take();
                std::vector<Clause> mapped{groups[rows[anchor]].lits};
                std::vector<int> ids{groups[rows[anchor]].id};
                for(Id b=anchor+1;b<rows.size();++b){
                    Clause aligned_row(width,0);std::set<int> used;bool ok=true;
                    for(Id j=0;j<width&&ok;++j){
                        for(int x:groups[rows[b]].lits)if(exclude(mapped[0][j],x)){
                            if(aligned_row[j]){ok=false;break;}aligned_row[j]=x;
                        }
                        if(!aligned_row[j]||!used.insert(aligned_row[j]).second)ok=false;
                    }
                    if(ok){mapped.push_back(std::move(aligned_row));ids.push_back(groups[rows[b]].id);}
                }
                if(mapped.size()<=width)continue;
                const Id n=mapped.size();
                std::vector<std::vector<std::uint8_t>> adj(n,std::vector<std::uint8_t>(n,0));
                for(Id i=1;i<n;++i)for(Id j=i+1;j<n;++j){
                    bool compatible=true;
                    for(Id k=0;k<width;++k)if(!exclude(mapped[i][k],mapped[j][k])){compatible=false;break;}
                    if(compatible)adj[i][j]=adj[j][i]=1;
                }
                std::vector<Id> selected{0},pool;
                for(Id i=1;i<n;++i)pool.push_back(i);
                // Bounded exact clique search, not an inference from
                // greedy color counts. The common work cap interrupts it.
                const auto clique=[&](auto&& self,std::vector<Id> candidates)->bool{
                    work.take();
                    if(selected.size()==width+1)return true;
                    while(selected.size()+candidates.size()>=width+1){
                        work.take();const Id v=candidates.back();candidates.pop_back();
                        std::vector<Id> next;
                        for(Id u:candidates){work.take();if(adj[v][u])next.push_back(u);}
                        selected.push_back(v);
                        if(self(self,std::move(next)))return true;
                        selected.pop_back();
                    }
                    return false;
                };
                if(clique(clique,std::move(pool))){
                    Witness w;w.kind=2;
                    for(Id i:selected){w.cells.push_back(mapped[i]);w.alo.push_back(ids[i]);}
                    return w;
                }
            }
        }
        return {};
    }
    // Construct candidate capacity-one columns without requiring a column ALO.
    // Every selected row is an original ALO; every column is an explicitly
    // pairwise-excluded clique. A greedy cover is only a witness search, never
    // a proof that no other cover exists. The existing independent verify()
    // and LRAT constructor remain the sole acceptance path.
    Witness cover_hall(unsigned order){
        const Id original_size=groups.size();
        std::vector<Id> ranked;
        ranked.reserve(original_size);
        for(Id i=0;i<original_size;++i){work.take();ranked.push_back(i);}
        // Both polarities of an exact binary row can be valid ALOs.
        // Prefer the signed orientation with more witnessed exclusion edges
        // before selecting variable-disjoint rows. This is formula-local;
        // it cannot strengthen any logical claim or bypass verify().
        if(order!=2){
            std::map<int,Id> degree;
            for(const auto& entry:binary){
                work.take();
                ++degree[-entry.first.first];++degree[-entry.first.second];
            }
            std::vector<Id> score(original_size,0);
            for(Id i=0;i<original_size;++i)for(int l:groups[i].lits){
                work.take();const auto it=degree.find(l);
                if(it!=degree.end())score[i]+=it->second;
            }
            std::stable_sort(ranked.begin(),ranked.end(),[&](Id a,Id b){
                const Id aw=groups[a].lits.size(),bw=groups[b].lits.size();
                if(aw!=bw)return order==0?aw<bw:aw>bw;
                return score[a]>score[b];
            });
        }
        std::vector<Id> left;
        std::set<int> occupied;
        std::map<int,Id> owner;
        for(Id i:ranked){
            bool disjoint=true;
            for(int l:groups[i].lits){work.take();if(occupied.contains(var(l)))disjoint=false;}
            if(!disjoint)continue;
            left.push_back(i);
            for(int l:groups[i].lits){work.take();occupied.insert(var(l));owner.emplace(l,i);}
        }
        if(left.size()<2)return {};
        std::map<int,Clause> neighbors;
        for(const auto& entry:binary){
            work.take();
            const int a=-entry.first.first,b=-entry.first.second;
            const auto ia=owner.find(a),ib=owner.find(b);
            if(ia==owner.end()||ib==owner.end()||ia->second==ib->second)continue;
            neighbors[a].push_back(b);neighbors[b].push_back(a);
        }
        std::vector<Clause> columns;
        std::map<int,Id> placed;
        for(Id i:left)for(int l:groups[i].lits){
            work.take();
            std::map<Id,Id> hits;
            const auto n=neighbors.find(l);
            if(n!=neighbors.end())for(int x:n->second){
                work.take();
                const auto p=placed.find(x);
                if(p!=placed.end())++hits[p->second];
            }
            Id chosen=columns.size(),best=0;
            for(const auto& h:hits){
                work.take();
                if(h.second==columns[h.first].size()&&h.second>best){chosen=h.first;best=h.second;}
            }
            if(chosen==columns.size()){
                if(columns.size()>=group_cap)return {};
                columns.emplace_back();
            }
            columns[chosen].push_back(l);
            placed.emplace(l,chosen);
        }
        std::vector<Id> right;
        std::map<int,std::vector<Id>> incidence;
        for(Id j=0;j<columns.size();++j){
            work.take();
            const Id synthetic=groups.size();
            right.push_back(synthetic);
            for(int l:columns[j]){work.take();incidence.emplace(l,std::vector<Id>{owner.at(l),synthetic});}
            groups.push_back({std::move(columns[j]),0});
        }
        auto w=hall(left,right,incidence);
        groups.resize(original_size);
        if(w.kind)w.kind=3;
        return w;
    }
    Witness sparse_cover(){
        // Retain original v13 search order and add unit ALOs only after it
        // finds no witness. Additional discovery has a fixed work ceiling;
        // the successful witness's proof uses the unchanged remaining budget.
        const auto limit=work.budget;
        work.budget=work.out.work+std::min<std::uint64_t>(3000000,limit-work.out.work);
        Witness found;
        try{
            std::set<int> units;
            for(Id i=0;i<input.clauses.size()&&groups.size()<group_cap;++i){
                work.take();
                const auto& c=input.clauses[i];
                if(c.size()==1&&units.insert(c[0]).second)
                    groups.push_back({c,static_cast<int>(i)+1});
            }
            for(unsigned order=0;order<3&&!found.kind;++order)found=cover_hall(order);
        }catch(const Stop&){work.budget=limit;return {};}
        work.budget=limit;
        return found;
    }
    // Exact-cover incidence recovery: signed literals are edges between
    // original exact-one obligations. Singleton edges get virtual capacity
    // nodes, which may never serve as ALO rows. Discover only; verify() checks
    // the original ALO IDs, variable disjointness and every column mutex.
    Witness incidence_cover(){
        groups.clear(); // sparse_cover can have aborted with temporary nodes
        std::set<Clause> known;
        for(Id i=0;i<input.clauses.size();++i){
            const auto& src=input.clauses[i];work.take(1+src.size());
            if(src.empty()||src.size()>64)continue;
            Clause c=src;std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())continue;
            bool taut=false;
            for(int l:c){work.take();if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}}
            if(taut||!exact(Group{c,0})||!known.insert(c).second)continue;
            if(groups.size()>=group_cap)return {};
            groups.push_back({std::move(c),static_cast<int>(i)+1});
        }
        const Id real=groups.size();
        if(real<2)return {};
        std::map<int,std::vector<Id>> incidence;
        for(Id i=0;i<real;++i)for(int l:groups[i].lits){
            work.take();incidence[l].push_back(i);
        }
        // A literal in >2 exact-one obligations is not a graph edge.
        // Leave it in incidence: the connected component is rejected below.
        for(auto& entry:incidence){
            work.take();
            if(entry.second.size()!=1)continue;
            if(groups.size()>=group_cap)return {};
            entry.second.push_back(groups.size());
            groups.push_back({{entry.first},0});
        }
        std::vector<int> color(groups.size(),-1);
        for(Id seed=0;seed<real;++seed){
            work.take();if(color[seed]>=0)continue;
            std::vector<Id> queue{seed},sides[2];color[seed]=0;bool valid=true;
            for(Id head=0;head<queue.size();++head){
                work.take();
                const Id u=queue[head];sides[color[u]].push_back(u);
                for(int l:groups[u].lits){
                    work.take();const auto& occ=incidence.at(l);
                    if(occ.size()!=2)valid=false;
                    for(Id v:occ){
                        work.take();if(v==u)continue;
                        if(color[v]<0){color[v]=1-color[u];queue.push_back(v);}
                        else if(color[v]==color[u])valid=false;
                    }
                }
            }
            if(!valid)continue;
            for(unsigned orientation=0;orientation<2;++orientation){
                std::vector<Id> left;
                for(Id u:sides[orientation]){work.take();if(u<real)left.push_back(u);}
                auto w=hall(left,sides[1-orientation],incidence);
                if(w.kind){w.kind=4;return w;}
            }
        }
        return {};
    }
    Witness bounded_incidence(){
        const auto limit=work.budget;
        work.budget=work.out.work+std::min<std::uint64_t>(3000000,limit-work.out.work);
        Witness found;
        try{found=incidence_cover();}
        catch(const Stop&){work.budget=limit;return {};}
        work.budget=limit;return found;
    }
public:
    Discover(Work& w,const Formula& f,bool sparse,bool incidence):work(w),input(f),sparse_hall(sparse),incidence_hall(incidence){}
    Witness run(){
        std::set<Clause> known;
        for(Id i=0;i<input.clauses.size();++i){
            const auto& src=input.clauses[i];work.take(1+src.size());
            for(int l:src)if(!l||l==std::numeric_limits<int>::min()||var(l)>input.variables)
                throw std::invalid_argument("cardinality literal range");
            if(src.size()<2||src.size()>64)continue;
            Clause c=src;std::sort(c.begin(),c.end());
            if(std::adjacent_find(c.begin(),c.end())!=c.end())continue;
            bool taut=false;
            for(int l:c)if(std::binary_search(c.begin(),c.end(),-l)){taut=true;break;}
            if(taut)continue;
            const int id=static_cast<int>(i)+1;
            if(c.size()==2)binary.emplace(key(c[0],c[1]),id);
            // Bound candidate groups; binaries used as ALO only when
            // their opposite binary exists. Wide groups are preferred.
            if(c.size()>2&&groups.size()<group_cap&&known.insert(c).second)groups.push_back({std::move(c),id});
        }
        for(const auto& b:binary){
            work.take();if(groups.size()>=group_cap)break;
            const auto p=b.first;
            if(binary.contains(key(-p.first,-p.second)))groups.push_back({{p.first,p.second},b.second});
        }
        auto w=matching();if(w.kind)return w;
        w=aligned();if(w.kind)return w;
        if(sparse_hall){w=sparse_cover();if(w.kind)return w;}
        if(incidence_hall)return bounded_incidence();
        return {};
    }
    Grid verify(const Witness& w){
        Grid g;g.cells=w.cells;g.alo=w.alo;
        const Id m=g.cells.size();
        if(m<2||m>witness_cap||g.alo.size()!=m||g.cells[0].size()+1!=m)throw Stop{};
        const Id h=m-1;g.amo.resize(h);std::set<int> variables;
        for(Id i=0;i<m;++i){
            if(g.cells[i].size()!=h)throw Stop{};
            Clause row;
            for(int l:g.cells[i])if(l){work.take();if(!variables.insert(var(l)).second)throw Stop{};row.push_back(l);}
            auto original=input.clauses[static_cast<Id>(g.alo[i]-1)];
            std::sort(row.begin(),row.end());std::sort(original.begin(),original.end());
            if(row.empty()||row!=original)throw Stop{};
        }
        for(Id j=0;j<h;++j){
            std::vector<Id> nonzero;
            for(Id i=0;i<m;++i){work.take();if(g.cells[i][j])nonzero.push_back(i);}
            for(Id a=0;a<nonzero.size();++a)for(Id b=a+1;b<nonzero.size();++b){
                const Id i=nonzero[a],k=nonzero[b];const int id=exclude(g.cells[i][j],g.cells[k][j]);
                if(!id)throw Stop{};
                g.amo[j].emplace(std::pair{i,k},id);
            }
        }
        return g;
    }
};
class Certify {
    Work& work;const Formula& input;ParityResult& out;
    int fresh;const int originals;
    std::uint64_t literals=0,hint_count=0;
    int emit(Clause c,Clause hints){
        work.take(1+c.size()+hints.size());
        if(out.proof.size()>=record_cap||c.size()>literal_cap-literals||hints.size()>hint_cap-hint_count)throw Stop{};
        literals+=c.size();hint_count+=hints.size();
        out.proof.push_back(std::move(c));out.hints.push_back(std::move(hints));
        return originals+static_cast<int>(out.proof.size());
    }
    const Clause& get(int id)const{
        if(id<=0)throw std::logic_error("cardinality proof ID");
        if(id<=originals)return input.clauses[static_cast<Id>(id-1)];
        return out.proof.at(static_cast<Id>(id-originals-1));
    }
    // Replay a local unit propagation trace against exact original or
    // already emitted IDs. No unverified SAT/cardinality oracle in proof.
    bool rup(const Clause& goal,const Clause& premises,Clause& hints){
        std::map<int,int> assignment;
        for(int l:goal){
            const int v=var(l),value=l>0?-1:1;
            const auto [it,inserted]=assignment.emplace(v,value);
            if(!inserted&&it->second!=value)throw std::logic_error("tautological proof goal");
        }
        hints.clear();bool change=true;
        while(change){
            change=false;
            for(int id:premises){
                work.take();const auto& c=get(id);
                bool sat=false;int unit=0;unsigned unassigned=0;
                for(int l:c){
                    work.take();const auto it=assignment.find(var(l));
                    if(it==assignment.end()){++unassigned;unit=l;}
                    else if((it->second>0)==(l>0)){sat=true;break;}
                }
                if(sat)continue;
                if(!unassigned){hints.push_back(id);return true;}
                if(unassigned==1){hints.push_back(id);assignment.emplace(var(unit),unit>0?1:-1);change=true;}
            }
        }
        return false;
    }
    int prove(Clause goal,const Clause& premises,const Clause& pivots,Id start=0){
        Clause hs;
        if(rup(goal,premises,hs))return emit(std::move(goal),std::move(hs));
        for(Id j=start;j<pivots.size();++j){
            const int v=var(pivots[j]);if(!v)continue;
            if(std::any_of(goal.begin(),goal.end(),[v](int l){return var(l)==v;}))continue;
            Clause a=goal,b=goal;a.push_back(v);b.push_back(-v);
            const int ia=prove(std::move(a),premises,pivots,j+1);
            const int ib=prove(std::move(b),premises,pivots,j+1);
            return emit(std::move(goal),{ia,ib});
        }
        throw std::logic_error("cardinality local RUP exhausted");
    }
    static int mutex_id(const Grid& g,Id column,Id a,Id b){
        if(!g.cells[a][column]||!g.cells[b][column])return 0;
        if(a>b)std::swap(a,b);
        return g.amo[column].at({a,b});
    }
    static void add(Clause& p,int id){if(id)p.push_back(id);}
    // y <-> x OR (a AND b), fresh pivot first. Missing x is false.
    // If a or b is absent the old x is reused. Each positive-y RAT
    // step has tautological resolvents with both negative-y clauses.
    int define(int x,int a,int b,Clause& ids){
        if(!a||!b)return x;
        if(fresh>=std::numeric_limits<int>::max()/2)throw Stop{};
        const int y=++fresh;
        Clause c{-y,a},d{-y,b};if(x){c.push_back(x);d.push_back(x);}
        const int i=emit(std::move(c),{}),j=emit(std::move(d),{});
        ids={i,j};
        if(x)ids.push_back(emit({y,-x},{-i,-j}));
        ids.push_back(emit({y,-a,-b},{-i,-j}));
        return y;
    }
public:
    Certify(Work& w,const Formula& f):work(w),input(f),out(w.out),fresh(f.variables),originals(static_cast<int>(f.clauses.size())){}
    bool build(Grid g){
        while(!g.cells.empty()){
            work.take();const Id m=g.cells.size(),h=m-1;
            if(!h){
                // The row ALO was already derived as the empty clause.
                return !out.proof.empty()&&out.proof.back().empty();
            }
            // Choose a low-degree row, then the least-populated hole
            // incident to it, limiting sparse substitution fill.
            Id last=0,min_degree=h+1;
            std::vector<Id> degree(h,0);
            for(Id i=0;i<m;++i){
                Id count=0;
                for(Id j=0;j<h;++j){work.take();if(g.cells[i][j]){++count;++degree[j];}}
                if(!count)throw std::logic_error("empty live cardinality row");
                if(count<min_degree){min_degree=count;last=i;}
            }
            Id hole=h;
            for(Id j=0;j<h;++j)if(g.cells[last][j]&&(hole==h||degree[j]<degree[hole]))hole=j;
            if(hole==h)throw std::logic_error("missing cardinality pivot");
            std::vector<Id> rows,cols;
            for(Id i=0;i<m;++i)if(i!=last)rows.push_back(i);
            for(Id j=0;j<h;++j)if(j!=hole)cols.push_back(j);
            Grid next;next.cells.assign(rows.size(),Clause(cols.size(),0));next.alo.resize(rows.size());next.amo.resize(cols.size());
            std::vector<std::vector<Clause>> defs(rows.size(),std::vector<Clause>(cols.size()));
            for(Id i=0;i<rows.size();++i)for(Id j=0;j<cols.size();++j){
                work.take();next.cells[i][j]=define(g.cells[rows[i]][cols[j]],g.cells[rows[i]][hole],g.cells[last][cols[j]],defs[i][j]);
            }
            for(Id i=0;i<rows.size();++i){
                const Id old=rows[i];Clause row,premises;
                for(Id j=0;j<cols.size();++j){
                    work.take();if(next.cells[i][j])row.push_back(next.cells[i][j]);
                    premises.insert(premises.end(),defs[i][j].begin(),defs[i][j].end());
                }
                add(premises,g.alo[old]);add(premises,mutex_id(g,hole,old,last));add(premises,g.alo[last]);
                next.alo[i]=prove(row,premises,{});
                if(row.empty()){out.proof_variables=fresh;return true;}
            }
            for(Id j=0;j<cols.size();++j){
                const Id col=cols[j];std::vector<Id> nonzero;
                for(Id i=0;i<rows.size();++i){work.take();if(next.cells[i][j])nonzero.push_back(i);}
                for(Id aa=0;aa<nonzero.size();++aa)for(Id bb=aa+1;bb<nonzero.size();++bb){
                    work.take();const Id i=nonzero[aa],k=nonzero[bb],a=rows[i],b=rows[k];
                    int id=0;
                    if(defs[i][j].empty()&&defs[k][j].empty())id=mutex_id(g,col,a,b);
                    else{
                        Clause premises=defs[i][j];premises.insert(premises.end(),defs[k][j].begin(),defs[k][j].end());
                        add(premises,mutex_id(g,col,a,b));add(premises,mutex_id(g,col,a,last));
                        add(premises,mutex_id(g,col,b,last));add(premises,mutex_id(g,hole,a,b));
                        id=prove({-next.cells[i][j],-next.cells[k][j]},premises,{g.cells[a][col],g.cells[b][col]});
                    }
                    if(!id)throw std::logic_error("cardinality exclusion ID");
                    next.amo[j].emplace(std::pair{i,k},id);
                }
            }
            g=std::move(next);
        }
        return false;
    }
    void finish(){out.extensions=static_cast<std::uint64_t>(fresh-input.variables);out.proof_variables=fresh;out.attempted_records=out.proof.size();out.attempted_literals=literals;}
};
}
ParityResult refute_cardinality(const Formula& input,std::uint64_t budget,const std::function<bool()>& interrupted,bool sparse_hall,bool incidence_hall){
    ParityResult out;
    if(input.variables<2||input.variables>200000||input.clauses.size()>300000||!budget||interrupted())return out;
    Work work{out,budget,interrupted};
    try{
        Discover detect(work,input,sparse_hall,incidence_hall);auto w=detect.run();
        if(!w.kind)return out;
        auto g=detect.verify(w);
        out.cardinality_rows=g.cells.size();out.cardinality_columns=g.cells[0].size();out.cardinality_kind=w.kind;
        Certify proof(work,input);
        if(!proof.build(std::move(g))||out.proof.empty()||!out.proof.back().empty()||interrupted())throw Stop{};
        proof.finish();out.refuted=true;return out;
    }catch(const Stop&){
        out.proof.clear();out.hints.clear();out.deletions.clear();out.extensions=0;out.proof_variables=0;
        return out;
    }
}
} // namespace satsolv
