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
    std::ofstream proof_;
    bool proving_=false,root_bad_=false,heap_ready_=false;
    int n_=0;
    // Clause c occupies [off[c],off[c+1]); the two watch nodes
    // are 2*c and 2*c+1. No per-clause/per-literal allocations.
    std::vector<U> off_{0},heads_,next_,cuts_;
    std::vector<int> lits_,reason_,level_,trail_;
    std::vector<std::int8_t> value_,phase_;
    std::vector<std::uint8_t> seen_;
    std::vector<double> score_;
    std::vector<std::uint64_t> rank_;
    IndexedHeap heap_;
    std::size_t q_=0,original_literals_=0;
    U original_end_=0;
    double inc_=1.0;
    std::uint64_t ticks_=0;
    static int var(int l) noexcept {return l<0?-l:l;}
    static std::size_t vi(int l) noexcept {return static_cast<std::size_t>(var(l));}
    static std::size_t idx(int l) noexcept {return 2*(vi(l)-1)+static_cast<std::size_t>(l<0);}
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
    void log(const std::vector<int>& row){
        if(!proving_)return;
        byte('a');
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
    template<class T> static void reserve_more(std::vector<T>& a,std::size_t extra){
        const auto need=a.size()+extra;
        if(need>a.capacity()){
            const auto slack=std::max<std::size_t>(1024,a.capacity()/4);
            a.reserve(std::max(need,a.capacity()+slack));
        }
    }
    U append(const std::vector<int>& row){
        if(off_.size()-1>=static_cast<std::size_t>(std::numeric_limits<int>::max()/2)||
           row.size()>static_cast<std::size_t>(nil)-lits_.size())
            throw std::length_error("compact clause/index limit");
        const auto c=static_cast<U>(off_.size()-1);
        reserve_more(off_,1);reserve_more(next_,2);reserve_more(lits_,row.size());
        lits_.insert(lits_.end(),row.begin(),row.end());
        off_.push_back(static_cast<U>(lits_.size()));
        next_.push_back(nil);next_.push_back(nil);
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
        trail_.reserve(count);cuts_.reserve(count);
        const auto reserve=std::min<std::size_t>(static_cast<std::size_t>(clauses),50000000);
        const auto slack=std::min<std::size_t>(2000000,std::max<std::size_t>(1024,reserve/16));
        off_.reserve(reserve+slack+1);next_.reserve(2*(reserve+slack));
        lits_.reserve(3*reserve+4*slack);
        if(cfg_.seed!=1)for(int v=1;v<=n_;++v)phase_[static_cast<std::size_t>(v)]=static_cast<std::int8_t>(mix(cfg_.seed^static_cast<std::uint64_t>(v))&1U);
    }
    static int integer(std::string_view s){
        int v=0;const auto [p,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
        if(ec!=std::errc{}||p!=s.data()+s.size())throw ParseError("invalid compact DIMACS integer");
        return v;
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
            const std::string_view rest(line);std::size_t i=first;
            while(i<rest.size()){
                const auto e=rest.find_first_of(" \t\r\n",i),end=e==std::string_view::npos?rest.size():e;
                const int l=integer(rest.substr(i,end-i));
                if(l){
                    if(l==std::numeric_limits<int>::min()||var(l)>n_)throw ParseError("literal outside header");
                    row.push_back(l);
                }else{
                    if(++count>static_cast<std::size_t>(declared))throw ParseError("too many clauses");
                    std::sort(row.begin(),row.end());
                    row.erase(std::unique(row.begin(),row.end()),row.end());
                    bool taut=false;
                    for(int x:row)if(x<0&&std::binary_search(row.begin(),row.end(),-x)){taut=true;break;}
                    if(!taut){
                        const auto c=append(row);
                        if(row.empty())root_bad_=true;
                        else if(row.size()==1&&!enqueue(row[0],static_cast<int>(c)))root_bad_=true;
                    }
                    row.clear();
                }
                i=rest.find_first_not_of(" \t\r\n",end);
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
        while(q_<trail_.size()){
            if(poll())return -2;
            const int false_lit=-trail_[q_++];++stats_.propagations;
            U* link=&heads_[idx(false_lit)];
            while(*link!=nil){
                if(poll())return -2;
                const U node=*link,c=node/2,slot=node&1U,begin=off_[c],end=off_[c+1];
                const U watched=begin+slot,other=begin+(slot^1U);
                const int b=lits_[other];
                if(val(b)==1){link=&next_[node];continue;}
                U k=begin+2;
                while(k<end&&val(lits_[k])==0){++k;if(poll())return -2;}
                if(k<end){
                    std::swap(lits_[watched],lits_[k]);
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
    int analyze(int conflict,std::vector<int>& learned){
        learned.clear();learned.push_back(0);
        int p=0,path=0;std::size_t cursor=trail_.size();
        do {
            if(conflict<0)throw std::logic_error("compact invalid implication reason");
            const auto c=static_cast<U>(conflict);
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
        }while(path>0);
        if(path!=0)throw std::logic_error("compact UIP counter");
        learned[0]=-p;int back=0;
        for(std::size_t i=1;i<learned.size();++i){
            const int l=level_[vi(learned[i])];
            if(l>back){back=l;std::swap(learned[1],learned[i]);}
        }
        for(int l:learned)seen_[vi(l)]=0;
        return back;
    }
    int branch(){
        while(!heap_.empty()){
            const int v=heap_.pop();if(value_[static_cast<std::size_t>(v)]<0)return phase_[static_cast<std::size_t>(v)]?v:-v;
        }
        return 0;
    }
    SolveOutput finish(SolveResult r){
        if(r==SolveResult::Unsat)log({});
        if(proving_){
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
        stats_.compact_storage_bytes=
            sizeof(U)*(off_.capacity()+heads_.capacity()+next_.capacity()+cuts_.capacity())+
            sizeof(int)*(lits_.capacity()+reason_.capacity()+level_.capacity()+trail_.capacity())+
            value_.capacity()+phase_.capacity()+seen_.capacity()+
            sizeof(double)*score_.capacity()+sizeof(std::uint64_t)*rank_.capacity()+
            (heap_ready_?2*sizeof(int)*score_.size():0);
        stats_.clause_descriptors=off_.size()-1;stats_.live_clauses=stats_.clause_descriptors;
        stats_.solve_seconds=std::chrono::duration<double>(Clock::now()-start_).count();
        out.stats=stats_;return out;
    }
public:
    explicit PackedSolver(const SolverConfig& cfg):cfg_(cfg){stats_.compact_path=1;}
    SolveOutput solve(const std::filesystem::path& input,const std::optional<std::filesystem::path>& proof){
        if(proof){proof_.open(*proof,std::ios::binary|std::ios::trunc);if(!proof_)throw std::runtime_error("cannot open compact proof");proving_=true;}
        if(!parse(input))return finish(SolveResult::Unknown);
        if(root_bad_)return finish(SolveResult::Unsat);
        int conflict=propagate();
        if(conflict==-2)return finish(SolveResult::Unknown);
        if(conflict>=0)return finish(SolveResult::Unsat);
        const int probe=lucky();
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
                if(off_.size()-1-original_end_>=2000000||lits_.size()-original_literals_>=8000000)break;
                const int back=analyze(conflict,learned);
                if(learned.size()>8000000-(lits_.size()-original_literals_))break;
                cancel(back);log(learned);const auto id=append(learned);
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
    }
};
}
SolveOutput solve_compact(const std::filesystem::path& input,const SolverConfig& config,const std::optional<std::filesystem::path>& proof){
    return PackedSolver(config).solve(input,proof);
}
}
