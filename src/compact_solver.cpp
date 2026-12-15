#include "satsolv/compact_solver.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <sstream>
#include <string_view>

namespace satsolv {
namespace {
using U=std::uint32_t;
constexpr U nil=std::numeric_limits<U>::max();
using Clock=std::chrono::steady_clock;
class PackedSolver {
    const SolverConfig& cfg_;
    Clock::time_point start_=Clock::now();
    SolverStats stats_{};
    // Diagnostic-only exclusive wall-clock attribution. No clock reads
    // are added to the unprofiled propagation inner loop.
    ProfilePhase profile_phase_=ProfilePhase::Setup;
    Clock::time_point phase_start_=start_;
    void switch_phase(ProfilePhase next) noexcept {
        if(!cfg_.profile_core||next==profile_phase_)return;
        const auto now=Clock::now();
        const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(now-phase_start_).count();
        stats_.profile_ns[static_cast<std::size_t>(profile_phase_)]+=static_cast<std::uint64_t>(std::max<std::int64_t>(0,elapsed));
        profile_phase_=next;phase_start_=now;++stats_.profile_clock_switches;
    }
    class PhaseScope {
        PackedSolver& owner_;
        ProfilePhase previous_;
    public:
        PhaseScope(PackedSolver& owner,ProfilePhase next) noexcept
            :owner_(owner),previous_(owner.profile_phase_){owner_.switch_phase(next);}
        ~PhaseScope(){owner_.switch_phase(previous_);}
        PhaseScope(const PhaseScope&)=delete;
        PhaseScope& operator=(const PhaseScope&)=delete;
    };
    std::ofstream proof_;
    bool proving_=false,root_bad_=false,heap_ready_=false;
    int n_=0;
    // Clause c occupies [off[c],off[c+1]); the two watch nodes
    // are 2*c and 2*c+1. No per-clause/per-literal allocations.
    std::vector<U> off_{0},heads_,next_,cuts_;
    // Optional sidecar: exact opposite watch encoded as literal index.
    // The high bit marks binary clauses; index is < 2^31 by parser contract.
    static constexpr U binary_tag=U{1}<<31;
    std::vector<U> watch_cache_;
    std::vector<int> lits_,reason_,level_,trail_;
    std::vector<std::int8_t> value_,phase_;
    std::vector<std::uint8_t> seen_;
    ReasonClosure omega_closure_;
    std::vector<double> score_;
    std::vector<std::uint64_t> rank_;
    IndexedHeap heap_;
    std::size_t q_=0,original_literals_=0;
    U original_end_=0;
    std::vector<U> quality_,lbd_marks_;
    U lbd_epoch_=0;
    std::size_t next_gc_clauses_=8192,next_gc_literals_=262144;
    static constexpr std::size_t clause_cap_=2000000,literal_cap_=8000000;
    double inc_=1.0;
    std::uint64_t ticks_=0;
    static int var(int l) noexcept {return l<0?-l:l;}
    static std::size_t vi(int l) noexcept {return static_cast<std::size_t>(var(l));}
    static std::size_t idx(int l) noexcept {return 2*(vi(l)-1)+static_cast<std::size_t>(l<0);}
    static U cache_word(int other,bool binary) noexcept {
        return static_cast<U>(idx(other))|(binary?binary_tag:U{0});
    }
    static int cache_literal(U word) noexcept {
        const U index=word&~binary_tag;
        const int v=static_cast<int>(index/2+1);
        return (index&1U)?-v:v;
    }
    bool expired() const {return cfg_.time_limit_seconds>0&&std::chrono::duration<double>(Clock::now()-start_).count()>=cfg_.time_limit_seconds;}
    bool poll(){return (++ticks_&8191U)==0&&expired();}
    int val(int l) const noexcept {
        const auto v=value_[vi(l)];return v<0?-1:static_cast<int>(l>0?v:1-v);
    }
    int depth() const {return static_cast<int>(cuts_.size());}
    static std::uint64_t mix(std::uint64_t x){
        x+=0x9e3779b97f4a7c15ULL;x=(x^(x>>30U))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27U))*0x94d049bb133111ebULL;return x^(x>>31U);
    }
    void byte(unsigned char b){
        if(!proving_)return;
        proof_.put(static_cast<char>(b));++stats_.proof_bytes;
    }
    void log(const std::vector<int>& row,bool deletion=false){
        PhaseScope scope(*this,ProfilePhase::Proof);
        if(!proving_)return;
        if(cfg_.x_proof_byte_cap){
            if(stats_.proof_bytes>cfg_.x_proof_byte_cap)throw ProofBudgetExceeded{};
            const auto left=cfg_.x_proof_byte_cap-stats_.proof_bytes;
            if(left<2||row.size()>(left-2)/5){
                std::uint64_t bytes=2;
                for(int l:row){U x=2U*static_cast<U>(var(l))+static_cast<U>(l<0);do{++bytes;x>>=7U;}while(x);}
                if(bytes>left)throw ProofBudgetExceeded{};
            }
        }
        byte(deletion?'d':'a');
        for(int l:row){
            U x=2U*static_cast<U>(var(l))+static_cast<U>(l<0);
            while(x>=128U){byte(static_cast<unsigned char>((x&127U)|128U));x>>=7U;}
            byte(static_cast<unsigned char>(x));
        }
        byte(0);if(!proof_)throw std::runtime_error("compact proof write failed");
    }
    bool enqueue(int l,int why){
        const auto v=vi(l);const int current=val(l);
        if(current>=0)return current==1;
        value_[v]=phase_[v]=static_cast<std::int8_t>(l>0);
        level_[v]=depth();reason_[v]=why;trail_.push_back(l);
        stats_.max_trail=std::max(stats_.max_trail,trail_.size());return true;
    }
    template<class T> void reserve_more(std::vector<T>& a,std::size_t extra){
        const auto need=a.size()+extra;
        if(need>a.capacity()){
            PhaseScope allocation_phase(*this,ProfilePhase::Allocation);
            const auto slack=std::max<std::size_t>(1024,a.capacity()/4);
            a.reserve(std::max(need,a.capacity()+slack));
        }
    }
    U append(const std::vector<int>& row){
        PhaseScope scope(*this,ProfilePhase::Insert);
        if(off_.size()-1>=static_cast<std::size_t>(std::numeric_limits<int>::max()/2)||
           row.size()>static_cast<std::size_t>(nil)-lits_.size())
            throw std::length_error("compact clause/index limit");
        const auto c=static_cast<U>(off_.size()-1);
        reserve_more(off_,1);reserve_more(next_,2);reserve_more(lits_,row.size());
        lits_.insert(lits_.end(),row.begin(),row.end());
        off_.push_back(static_cast<U>(lits_.size()));
        next_.push_back(nil);next_.push_back(nil);
        if(cfg_.omega_compact_watch_cache){
            reserve_more(watch_cache_,2);
            watch_cache_.push_back(row.size()>=2?cache_word(row[1],row.size()==2):nil);
            watch_cache_.push_back(row.size()>=2?cache_word(row[0],row.size()==2):nil);
        }
        if(row.size()>=2)for(U slot=0;slot<2;++slot){
            const U node=2*c+slot;const auto i=idx(row[slot]);
            next_[node]=heads_[i];heads_[i]=node;
        }
        return c;
    }
    void init(int variables,int clauses){
        n_=variables;const auto count=static_cast<std::size_t>(n_)+1;
        value_.assign(count,-1);phase_.assign(count,1);
        level_.assign(count,0);reason_.assign(count,-1);
        seen_.assign(count,0);heads_.assign(2*(count-1),nil);
        if(cfg_.omega_reason_closure){omega_closure_.reset(static_cast<std::size_t>(n_));stats_.omega_reason_workspace_bytes=omega_closure_.bytes();}
        trail_.reserve(count);cuts_.reserve(count);
        const auto reserve=std::min<std::size_t>(static_cast<std::size_t>(clauses),50000000);
        const auto slack=std::min<std::size_t>(2000000,std::max<std::size_t>(1024,reserve/16));
        {
            PhaseScope allocation_phase(*this,ProfilePhase::Allocation);
            off_.reserve(reserve+slack+1);next_.reserve(2*(reserve+slack));
            lits_.reserve(3*reserve+4*slack);
            if(cfg_.omega_compact_watch_cache)watch_cache_.reserve(2*(reserve+slack));
        }
        if(cfg_.seed!=1)for(int v=1;v<=n_;++v)phase_[static_cast<std::size_t>(v)]=static_cast<std::int8_t>(mix(cfg_.seed^static_cast<std::uint64_t>(v))&1U);
    }
    static bool space(char c) noexcept {return c==' '||c=='\t'||c=='\r'||c=='\n';}
    static bool normalize(std::vector<int>& row){
        if(row.size()==2){
            if(row[0]==-row[1])return false;
            if(row[0]==row[1])row.pop_back();
            else if(row[0]>row[1])std::swap(row[0],row[1]);
            return true;
        }
        if(row.size()<=1)return true;
        if(row.size()==3){
            if(row[0]>row[1])std::swap(row[0],row[1]);
            if(row[1]>row[2])std::swap(row[1],row[2]);
            if(row[0]>row[1])std::swap(row[0],row[1]);
        }else std::sort(row.begin(),row.end());
        row.erase(std::unique(row.begin(),row.end()),row.end());
        for(int x:row)if(x<0&&std::binary_search(row.begin(),row.end(),-x))return false;
        return true;
    }
    bool parse(const std::filesystem::path& path){
        std::ifstream in(path);if(!in)throw ParseError("cannot open CNF");
        std::string line;std::vector<int> row;bool header=false;
        int declared=0;std::size_t count=0;
        while(std::getline(in,line)){
            if(poll())return false;
            const auto first=line.find_first_not_of(" \t\r\n");
            if(first==std::string::npos||line[first]=='c')continue;
            if(line[first]=='p'){
                if(header)throw ParseError("duplicate DIMACS header");
                std::istringstream h(line.substr(first));std::string p,k,extra;long long v=-1,c=-1;
                if(!(h>>p>>k>>v>>c)||p!="p"||k!="cnf"||(h>>extra)||v<0||v>std::numeric_limits<int>::max()/2||c<0||c>std::numeric_limits<int>::max()/2)
                    throw ParseError("invalid compact DIMACS header");
                declared=static_cast<int>(c);init(static_cast<int>(v),declared);header=true;continue;
            }
            if(!header)throw ParseError("clause before header");
            const char* i=line.data()+first;const char* end=line.data()+line.size();
            while(i<end){
                int l=0;const auto [p,ec]=std::from_chars(i,end,l);
                if(ec!=std::errc{}||p==i||(p<end&&!space(*p)))throw ParseError("invalid compact DIMACS integer");
                if(l){
                    if(l==std::numeric_limits<int>::min()||var(l)>n_)throw ParseError("literal outside header");
                    row.push_back(l);
                }else{
                    if(++count>static_cast<std::size_t>(declared))throw ParseError("too many clauses");
                    if(normalize(row)){
                        const auto c=append(row);
                        if(row.empty())root_bad_=true;
                        else if(row.size()==1&&!enqueue(row[0],static_cast<int>(c)))root_bad_=true;
                    }
                    row.clear();
                }
                i=p;while(i<end&&space(*i))++i;
                if(poll())return false;
            }
        }
        if(in.bad()||!header||!row.empty()||count!=static_cast<std::size_t>(declared))
            throw ParseError("invalid compact DIMACS clause count or terminator");
        original_end_=static_cast<U>(off_.size()-1);original_literals_=lits_.size();
        stats_.compact_input_clauses=original_end_;stats_.compact_input_literals=original_literals_;
        return !expired();
    }
    // Conflict id; -1 is fixed point, -2 is a deadline.
    int propagate(){
        if(cfg_.omega_compact_watch_cache)
            return cfg_.profile_core?propagate_impl<true,true>():propagate_impl<false,true>();
        return cfg_.profile_core?propagate_impl<true,false>():propagate_impl<false,false>();
    }
    template<bool Profile,bool Cache> int propagate_impl(){
        PhaseScope scope(*this,ProfilePhase::Propagation);
        while(q_<trail_.size()){
            if(poll())return -2;
            const int false_lit=-trail_[q_++];++stats_.propagations;
            U* link=&heads_[idx(false_lit)];
            while(*link!=nil){
                if(poll())return -2;
                const U node=*link,c=node/2,slot=node&1U;
                int b=0;
                if constexpr(Cache){
                    const U word=watch_cache_[node];
                    b=cache_literal(word);
                    const bool binary=(word&binary_tag)!=0;
                    if constexpr(Profile){
                        ++stats_.watch_visits;
                        if(binary)++stats_.binary_edges_scanned;
                    }
                    if(val(b)==1){
                        if constexpr(Profile){++stats_.blocker_hits;++stats_.compact_cached_hits;}
                        link=&next_[node];continue;
                    }
                    if(binary){
                        if constexpr(Profile)++stats_.compact_cached_binary;
                        if(!enqueue(b,static_cast<int>(c)))return static_cast<int>(c);
                        link=&next_[node];continue;
                    }
                }
                const U begin=off_[c],end=off_[c+1],watched=begin+slot;
                if constexpr(!Cache){
                    if constexpr(Profile){
                        ++stats_.watch_visits;
                        if(end-begin==2)++stats_.binary_edges_scanned;
                    }
                    b=lits_[begin+(slot^1U)];
                    if(val(b)==1){if constexpr(Profile)++stats_.blocker_hits;link=&next_[node];continue;}
                }
                U k=begin+2;
                while(k<end&&val(lits_[k])==0){++k;if(poll())return -2;}
                if(k<end){
                    std::swap(lits_[watched],lits_[k]);
                    if constexpr(Cache)watch_cache_[node^1U]=cache_word(lits_[watched],false);
                    *link=next_[node];const auto i=idx(lits_[watched]);
                    next_[node]=heads_[i];heads_[i]=node;
                }else{
                    if(!enqueue(b,static_cast<int>(c)))return static_cast<int>(c);
                    link=&next_[node];
                }
            }
        }
        return -1;
    }
    void cancel(int target){
        PhaseScope scope(*this,ProfilePhase::Backtrack);
        if(depth()<=target)return;
        const auto keep=static_cast<std::size_t>(cuts_[static_cast<std::size_t>(target)]);
        for(std::size_t i=trail_.size();i>keep;--i){
            const int v=var(trail_[i-1]);value_[static_cast<std::size_t>(v)]=-1;
            reason_[static_cast<std::size_t>(v)]=-1;level_[static_cast<std::size_t>(v)]=0;
            if(heap_ready_)heap_.update(v,true);
        }
        trail_.resize(keep);cuts_.resize(static_cast<std::size_t>(target));q_=keep;
    }
    void decide(int l){
        PhaseScope scope(*this,ProfilePhase::Branch);
        cuts_.push_back(static_cast<U>(trail_.size()));++stats_.decisions;
        if(!enqueue(l,-1))throw std::logic_error("compact decision assigned");
    }
    bool check_model(){
        for(U c=0;c<original_end_;++c){
            if(poll())return false;
            bool sat=false;
            for(U i=off_[c];i<off_[c+1];++i)if(val(lits_[i])==1){sat=true;break;}
            if(!sat)throw std::logic_error("compact internal model check failed");
        }
        return !expired();
    }
    // Four deterministic phase/order probes. No proof additions; on
    // conflict restore the root trail before entering regular CDCL.
    int lucky(){
        PhaseScope scope(*this,ProfilePhase::Heuristics);
        for(int mode=0;mode<4;++mode){
            ++stats_.compact_lucky_attempts;bool conflict=false;
            for(int step=1;step<=n_;++step){
                if(poll())return -2;
                const int v=mode>=2?n_-step+1:step;
                if(value_[static_cast<std::size_t>(v)]>=0)continue;
                decide((mode&1)?-v:v);
                const int c=propagate();
                if(c==-2)return -2;
                if(c>=0){conflict=true;break;}
            }
            if(!conflict){++stats_.compact_lucky_success;return 1;}
            cancel(0);if(expired())return -2;
        }
        return 0;
    }
    bool init_heap(){
        PhaseScope scope(*this,ProfilePhase::Setup);
        const auto count=static_cast<std::size_t>(n_)+1;
        score_.assign(count,0.0);rank_.resize(count);
        for(int l:lits_){++score_[vi(l)];if(poll())return false;}
        for(int v=1;v<=n_;++v){
            rank_[static_cast<std::size_t>(v)]=cfg_.seed==1?static_cast<std::uint64_t>(v):mix(cfg_.seed^static_cast<std::uint64_t>(v));
            if(poll())return false;
        }
        heap_.reset(score_,rank_);
        for(int v=1;v<=n_;++v){
            if(value_[static_cast<std::size_t>(v)]<0)heap_.update(v,true);
            if(poll())return false;
        }
        heap_ready_=true;return !expired();
    }
    void bump(int v){
        const auto i=static_cast<std::size_t>(v);score_[i]+=inc_;
        if(score_[i]>1e100){for(auto& x:score_)x*=1e-100;inc_*=1e-100;heap_.rebuild();}
        // Assigned variables can still be in the lazy heap. Update their
        // existing key too, preserving the heap order.
        heap_.update(v,true);
    }
    // One-step implication minimization. A literal can be resolved out
    // only if all non-root antecedents remain in the current learned clause.
    // Clear its membership immediately, so later removals cannot rely on it.
    void omega_minimize(std::vector<int>& learned){
        if(learned.size()<=2)return;
        std::uint64_t budget=ReasonClosure::limit;
        std::size_t out=1;
        auto reason=[this](int q){return reason_[vi(q)];};
        auto size=[this](int cid){return static_cast<std::size_t>(off_[static_cast<U>(cid)+1]-off_[static_cast<U>(cid)]);};
        auto literal=[this](int cid,std::size_t k){return lits_[off_[static_cast<U>(cid)]+k];};
        auto value=[this](int q){return val(q);};
        auto level=[this](int q){return level_[vi(q)];};
        auto member=[this](int q){return seen_[vi(q)]!=0;};
        for(std::size_t i=1;i<learned.size();++i){
            const int q=learned[i];bool removed=false;
            if(budget&&reason(q)>=0){
                ++stats_.omega_reason_attempts;
                removed=omega_closure_.prove(q,budget,stats_.omega_reason_work,stats_.omega_reason_hits,
                                             reason,size,literal,value,level,member);
                if(!budget&&!removed)++stats_.omega_reason_budget_stops;
            }
            if(removed){seen_[vi(q)]=0;++stats_.omega_reason_removed;++stats_.compact_minimized_literals;}
            else learned[out++]=q;
        }
        learned.resize(out);omega_closure_.clear();
    }
    void minimize(std::vector<int>& learned){
        for(int l:learned)seen_[vi(l)]=1;
        std::size_t out=1;std::uint64_t budget=65536;
        for(std::size_t i=1;i<learned.size();++i){
            const int l=learned[i],why=reason_[vi(l)];bool remove=why>=0&&budget>0;
            if(remove){
                const auto c=static_cast<U>(why);
                for(U k=off_[c];k<off_[c+1];++k){
                    if(!budget){remove=false;break;}--budget;
                    const auto v=vi(lits_[k]);
                    if(v!=vi(l)&&level_[v]>0&&!seen_[v]){remove=false;break;}
                }
            }
            if(remove){seen_[vi(l)]=0;++stats_.compact_minimized_literals;}
            else learned[out++]=l;
        }
        learned.resize(out);
        if(cfg_.omega_reason_closure)omega_minimize(learned);
        for(int l:learned)seen_[vi(l)]=0;
    }
    U lbd(const std::vector<int>& learned){
        if(lbd_marks_.size()<=cuts_.size())lbd_marks_.resize(cuts_.size()+1,0);
        if(++lbd_epoch_==0){std::fill(lbd_marks_.begin(),lbd_marks_.end(),0);++lbd_epoch_;}
        U distinct=0;
        for(int l:learned){auto& mark=lbd_marks_[static_cast<std::size_t>(level_[vi(l)])];if(mark!=lbd_epoch_){mark=lbd_epoch_;++distinct;}}
        return distinct;
    }
#ifndef NDEBUG
    // Diagnostic-only independent reconstruction of packed database identities.
    void check_collected_database() const {
        const auto count=off_.size()-1;
        if(off_.front()!=0||off_.back()!=lits_.size()||
           count<original_end_||off_[original_end_]!=original_literals_||
           quality_.size()!=count-original_end_||next_.size()!=2*count||
           (cfg_.omega_compact_watch_cache&&watch_cache_.size()!=next_.size())||q_>trail_.size())
            throw std::logic_error("compact GC database shape");
        std::vector<std::uint8_t> visited(next_.size(),0);
        for(std::size_t c=0;c<count;++c)
            if(off_[c]>off_[c+1])throw std::logic_error("compact GC offsets");
        for(std::size_t h=0;h<heads_.size();++h){
            for(U node=heads_[h];node!=nil;node=next_[node]){
                if(node>=next_.size()||visited[node])
                    throw std::logic_error("compact GC watch range/cycle");
                visited[node]=1;
                const U c=node/2,slot=node&1U;
                if(off_[c+1]-off_[c]<2||idx(lits_[off_[c]+slot])!=h)
                    throw std::logic_error("compact GC watch identity");
                if(cfg_.omega_compact_watch_cache&&watch_cache_[node]!=cache_word(lits_[off_[c]+(slot^1U)],off_[c+1]-off_[c]==2))
                    throw std::logic_error("compact GC cache identity");
            }
        }
        for(std::size_t c=0;c<count;++c){
            const bool watched=off_[c+1]-off_[c]>=2;
            if(static_cast<bool>(visited[2*c])!=watched||
               static_cast<bool>(visited[2*c+1])!=watched)
                throw std::logic_error("compact GC watch coverage");
        }
        for(int l:trail_){
            const int r=reason_[vi(l)];
            if(val(l)!=1)throw std::logic_error("compact GC trail assignment");
            if(r<0)continue;
            const auto c=static_cast<std::size_t>(r);
            if(c>=count)throw std::logic_error("compact GC reason range");
            bool contains=false;
            for(U k=off_[c];k<off_[c+1];++k){
                if(lits_[k]==l)contains=true;
                else if(val(lits_[k])!=0)
                    throw std::logic_error("compact GC reason antecedent");
            }
            if(!contains)throw std::logic_error("compact GC reason literal");
        }
    }
#endif
    // Delete only unlocked learned clauses. Original offsets remain identical.
    // Compact the learned suffix in place, remap every live reason, rebuild
    // both watch slots from the retained clauses, and preserve the trail.
    void collect(){
        PhaseScope scope(*this,ProfilePhase::Reduction);
        const auto count=off_.size()-1-original_end_;
        if(!count)return;
        if(quality_.size()!=count)throw std::logic_error("compact quality identity");
        std::vector<U> map(count,nil),candidates;
        std::vector<std::uint8_t> locked(count,0);
        for(int l:trail_){
            const int r=reason_[vi(l)];
            if(r>=0&&static_cast<U>(r)>=original_end_)locked[static_cast<std::size_t>(r)-original_end_]=1;
        }
        for(std::size_t j=0;j<count;++j){
            const auto c=static_cast<U>(original_end_+j);
            if(!locked[j]&&off_[c+1]-off_[c]>2)candidates.push_back(static_cast<U>(j));
        }
        // Worst first: LBD, then length, then oldest. Keep low-glue clauses
        // preferentially, but do not protect arbitrary long glue-2 clauses
        // forever when memory is under pressure.
        auto worse=[&](U a,U b){
            if(quality_[a]!=quality_[b])return quality_[a]>quality_[b];
            const U x=original_end_+a,y=original_end_+b;
            const U sa=off_[x+1]-off_[x],sb=off_[y+1]-off_[y];
            return sa!=sb?sa>sb:a<b;
        };
        std::sort(candidates.begin(),candidates.end(),worse);
        std::vector<std::uint8_t> drop(count,0);
        const auto remove=(candidates.size()+1)/2;
        for(std::size_t j=0;j<remove;++j)drop[candidates[j]]=1;
        PhaseScope compaction_scope(*this,ProfilePhase::Compaction);
        U write=original_end_,pos=static_cast<U>(original_literals_);
        std::size_t saved=0;
        std::vector<int> deleted;
        for(std::size_t j=0;j<count;++j){
            const U c=original_end_+static_cast<U>(j),begin=off_[c],end=off_[c+1];
            if(drop[j]){
                if(proving_){deleted.assign(lits_.begin()+begin,lits_.begin()+end);log(deleted,true);}
                saved+=end-begin;continue;
            }
            map[j]=write;
            for(U k=begin;k<end;++k)lits_[pos++]=lits_[k];
            off_[write]=pos-(end-begin);quality_[write-original_end_]=quality_[j];++write;
        }
        off_[write]=pos;off_.resize(static_cast<std::size_t>(write)+1);lits_.resize(pos);
        quality_.resize(write-original_end_);
        for(int l:trail_){
            auto& r=reason_[vi(l)];
            if(r>=0&&static_cast<U>(r)>=original_end_){
                const auto id=map[static_cast<std::size_t>(r)-original_end_];
                if(id==nil)throw std::logic_error("compact removed locked reason");
                r=static_cast<int>(id);
            }
        }
        if(remove){
            std::fill(heads_.begin(),heads_.end(),nil);
            next_.resize(2*static_cast<std::size_t>(write));
            std::fill(next_.begin(),next_.end(),nil);
            if(cfg_.omega_compact_watch_cache)watch_cache_.assign(next_.size(),nil);
            for(U c=0;c<write;++c)if(off_[c+1]-off_[c]>=2)for(U slot=0;slot<2;++slot){
                const U node=2*c+slot;const auto i=idx(lits_[off_[c]+slot]);
                if(cfg_.omega_compact_watch_cache)
                    watch_cache_[node]=cache_word(lits_[off_[c]+(slot^1U)],off_[c+1]-off_[c]==2);
                next_[node]=heads_[i];heads_[i]=node;
            }
            ++stats_.compact_gc_cycles;stats_.deleted_learnt_clauses+=remove;stats_.compact_gc_literals+=saved;
        }
#ifndef NDEBUG
        check_collected_database();
#endif
        const auto live=off_.size()-1-original_end_,literal_live=lits_.size()-original_literals_;
        const auto base=static_cast<std::size_t>(cfg_.compact_gc_clauses);
        next_gc_clauses_=std::min(clause_cap_,std::max(base,live+std::max(base/2,live/2)));
        next_gc_literals_=std::min(literal_cap_,std::max<std::size_t>(262144,literal_live+std::max<std::size_t>(131072,literal_live/2)));
    }
    int analyze(int conflict,std::vector<int>& learned){
        if(cfg_.omega_analysis)return analyze_impl<true>(conflict,learned);
        return analyze_impl<false>(conflict,learned);
    }
    template<bool Omega> int analyze_impl(int conflict,std::vector<int>& learned){
        PhaseScope scope(*this,ProfilePhase::Analysis);
        learned.clear();learned.push_back(0);
        int p=0,path=0;std::size_t cursor=trail_.size();
        const int current_level=depth();
        do {
            if(conflict<0)throw std::logic_error("compact invalid implication reason");
            const auto c=static_cast<U>(conflict);
            if constexpr(Omega){
                const auto pivot=vi(p);
                const U end=off_[c+1];
                for(U i=off_[c];i<end;++i){
                    const int l=lits_[i];const auto v=vi(l);
                    if(v==pivot||seen_[v])continue;
                    const int level=level_[v];if(!level)continue;
                    seen_[v]=1;bump(static_cast<int>(v));
                    if(level==current_level)++path;else learned.push_back(l);
                }
                std::size_t v=0;
                do {
                    if(!cursor)throw std::logic_error("compact UIP trail exhausted");
                    p=trail_[--cursor];v=vi(p);
                }while(!seen_[v]);
                seen_[v]=0;--path;conflict=reason_[v];
            }else{
                for(U i=off_[c];i<off_[c+1];++i){
                    const int l=lits_[i];const auto v=vi(l);
                    if((p&&var(l)==var(p))||seen_[v]||level_[v]==0)continue;
                    seen_[v]=1;bump(var(l));
                    if(level_[v]==depth())++path;else learned.push_back(l);
                }
                do {
                    if(!cursor)throw std::logic_error("compact UIP trail exhausted");
                    p=trail_[--cursor];
                }while(!seen_[vi(p)]);
                seen_[vi(p)]=0;--path;conflict=reason_[vi(p)];
            }
        }while(path>0);
        if(path!=0)throw std::logic_error("compact UIP counter");
        learned[0]=-p;minimize(learned);int back=0;
        for(std::size_t i=1;i<learned.size();++i){
            const int l=level_[vi(learned[i])];
            if(l>back){back=l;std::swap(learned[1],learned[i]);}
        }
        for(int l:learned)seen_[vi(l)]=0;
        return back;
    }
    int branch(){
        PhaseScope scope(*this,ProfilePhase::Branch);
        while(!heap_.empty()){
            const int v=heap_.pop();if(value_[static_cast<std::size_t>(v)]<0)return phase_[static_cast<std::size_t>(v)]?v:-v;
        }
        return 0;
    }
    SolveOutput finish(SolveResult r){
        switch_phase(ProfilePhase::Finalization);
        if(r==SolveResult::Unsat)log({});
        if(proving_){
            PhaseScope proof_scope(*this,ProfilePhase::Proof);
            proof_.flush();if(!proof_)throw std::runtime_error("compact proof flush failed");
            proof_.close();if(proof_.fail())throw std::runtime_error("compact proof close failed");
        }
        SolveOutput out;out.result=r;
        if(r==SolveResult::Sat){
            if(!check_model())out.result=SolveResult::Unknown;
            else{
                out.model.reserve(static_cast<std::size_t>(n_));
                for(int v=1;v<=n_;++v)out.model.push_back(value_[static_cast<std::size_t>(v)]==1?v:-v);
            }
        }
        stats_.compact_cache_bytes=sizeof(U)*watch_cache_.capacity();
        stats_.compact_storage_bytes=stats_.compact_cache_bytes+stats_.omega_reason_workspace_bytes+
            sizeof(U)*(off_.capacity()+heads_.capacity()+next_.capacity()+cuts_.capacity())+
            sizeof(int)*(lits_.capacity()+reason_.capacity()+level_.capacity()+trail_.capacity())+
            value_.capacity()+phase_.capacity()+seen_.capacity()+
            sizeof(double)*score_.capacity()+sizeof(std::uint64_t)*rank_.capacity()+
            sizeof(U)*(quality_.capacity()+lbd_marks_.capacity())+
            (heap_ready_?2*sizeof(int)*score_.size():0);
        stats_.clause_descriptors=off_.size()-1;stats_.live_clauses=stats_.clause_descriptors;
        const auto end=Clock::now();
        if(cfg_.profile_core){
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(end-phase_start_).count();
            stats_.profile_ns[static_cast<std::size_t>(profile_phase_)]+=static_cast<std::uint64_t>(std::max<std::int64_t>(0,elapsed));
        }
        stats_.solve_seconds=std::chrono::duration<double>(end-start_).count();
        out.stats=stats_;return out;
    }
public:
    explicit PackedSolver(const SolverConfig& cfg):cfg_(cfg){
        stats_.omega_analysis=cfg.omega_analysis?1U:0U;stats_.omega_reason_closure=cfg.omega_reason_closure?1U:0U;
        stats_.compact_path=1;stats_.compact_watch_cache=cfg.omega_compact_watch_cache?1U:0U;next_gc_clauses_=cfg.compact_gc_clauses;
        if(!next_gc_clauses_||next_gc_clauses_>clause_cap_)throw std::invalid_argument("invalid compact GC interval");
    }
    SolveOutput solve(const std::filesystem::path& input,const std::optional<std::filesystem::path>& proof) try {
        if(proof){proof_.open(*proof,std::ios::binary|std::ios::trunc);if(!proof_)throw std::runtime_error("cannot open compact proof");proving_=true;}
        const auto parse_start=Clock::now();
        const bool parsed=parse(input);
        stats_.compact_parse_ns=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-parse_start).count());
        switch_phase(ProfilePhase::Other);
        if(!parsed)return finish(SolveResult::Unknown);
        if(root_bad_)return finish(SolveResult::Unsat);
        int conflict=propagate();
        if(conflict==-2)return finish(SolveResult::Unknown);
        if(conflict>=0)return finish(SolveResult::Unsat);
        const auto probe_start=Clock::now();
        const int probe=lucky();
        stats_.compact_probe_ns=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-probe_start).count());
        if(probe==-2)return finish(SolveResult::Unknown);
        if(probe==1)return finish(SolveResult::Sat);
        if(!init_heap())return finish(SolveResult::Unknown);
        std::vector<int> learned;std::uint64_t restart=128,since=0;
        while(!expired()){
            conflict=propagate();
            if(conflict==-2)break;
            if(conflict>=0){
                ++stats_.conflicts;++since;
                if(!depth())return finish(SolveResult::Unsat);
                const int back=analyze(conflict,learned);
                const U glue=lbd(learned);
                // The proof addition must precede every possible deletion of
                // its antecedents. Analysis/minimization used the pre-GC
                // database; the checker must see that same database for RUP.
                // If collection or a later budget check stops search, the
                // already logged consequence is harmless in an UNKNOWN trace.
                log(learned);
                cancel(back);
                const auto live=off_.size()-1-original_end_,literal_live=lits_.size()-original_literals_;
                if(live>=next_gc_clauses_||literal_live>=next_gc_literals_||
                   learned.size()>literal_cap_-std::min(literal_cap_,literal_live))collect();
                if(expired())break;
                if(off_.size()-1-original_end_>=clause_cap_||
                   learned.size()>literal_cap_-(lits_.size()-original_literals_)){
                    stats_.compact_storage_stop=1;break;
                }
                const auto id=append(learned);quality_.push_back(glue);
                ++stats_.learnt_clauses;inc_/=0.95;
                if(!enqueue(learned[0],static_cast<int>(id)))throw std::logic_error("compact asserting clause failure");
                continue;
            }
            if(since>=restart&&depth()>0){cancel(0);++stats_.restarts;since=0;restart=std::min<std::uint64_t>(8192,restart+restart/2);continue;}
            const int l=branch();
            if(!l)return finish(SolveResult::Sat);
            decide(l);
        }
        return finish(SolveResult::Unknown);
    } catch(const ProofBudgetExceeded&){
        stats_.proof_budget_stop=1;return finish(SolveResult::Unknown);
    }
};
}
SolveOutput solve_compact(const std::filesystem::path& input,const SolverConfig& config,const std::optional<std::filesystem::path>& proof){
    return PackedSolver(config).solve(input,proof);
}
}
