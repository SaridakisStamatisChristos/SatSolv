#include "satsolv/solver.hpp"
#include "satsolv/input.hpp"
#include <algorithm>
#include <atomic>
#include <exception>
#include <memory>
#include <stdexcept>
#include <thread>
namespace satsolv {
SolveOutput solve_portfolio(const Formula& formula,const SolverConfig& config,unsigned requested,
    const std::optional<std::filesystem::path>& proof_path){
    if(requested<1||requested>8)throw std::invalid_argument("threads must be in 1..8");
    if(requested==1){auto r=Solver(config).solve(formula,proof_path);r.stats.portfolio_threads=1;return r;}
    // Reserve room for the original formula and transient allocations.
    // The external process cap, not this estimate, remains authoritative.
    constexpr std::uint64_t budget=1536ULL*1024*1024;
    std::uint64_t estimate=64ULL*1024*1024;
    const auto charge=[&](std::uint64_t n,std::uint64_t width){estimate=n>(budget-estimate)/width?budget:estimate+n*width;};
    if(formula.variables<0)throw std::invalid_argument("negative variable count");
    charge(static_cast<std::uint64_t>(formula.variables),160);
    charge(formula.clauses.size(),128);
    for(const auto& c:formula.clauses)charge(c.size(),24);
    if(config.modern_preprocess||config.modern_inprocess)charge(std::min(config.preprocessing_workspace,budget),1);
    const auto count=static_cast<unsigned>(std::min<std::uint64_t>(requested,std::max<std::uint64_t>(1,budget/estimate)));
    if(count>1&&(config.stop_requested||config.learned_callback))throw std::invalid_argument("portfolio does not share API callbacks");
    if(count==1){auto r=Solver(config).solve(formula,proof_path);r.stats.portfolio_threads=1;return r;}
    std::unique_ptr<TemporaryDirectory> temporary;
    if(proof_path)temporary=std::make_unique<TemporaryDirectory>();
    struct Worker{SolveOutput result;std::exception_ptr error;std::optional<std::filesystem::path> proof;};
    std::vector<Worker> workers(count);
    if(temporary)for(unsigned i=0;i<count;++i)workers[i].proof=temporary->path()/("worker-"+std::to_string(i)+".proof");
    std::atomic<int> winner{-1};std::atomic<bool> stop{false};
    std::vector<std::jthread> threads;threads.reserve(count);
    try{
        for(unsigned i=0;i<count;++i)threads.emplace_back([&,i]{
            try{
                auto local=config;local.seed=config.seed+0x9e3779b97f4a7c15ULL*i;
                if(i&&local.modern_reduction!=ReductionSchedule::Fixed){
                    local.modern_reduction=i%3==1?ReductionSchedule::Sqrt:i%3==2?ReductionSchedule::Linear3000:ReductionSchedule::Linear;
                }
                // API callbacks may not be thread-safe: serialize portfolio
                // usage by rejecting them, rather than invoke concurrently.
                local.stop_requested=[&](){return stop.load(std::memory_order_relaxed);};
                workers[i].result=Solver(local).solve(formula,workers[i].proof);
                if(workers[i].result.result!=SolveResult::Unknown){
                    int expected=-1;winner.compare_exchange_strong(expected,static_cast<int>(i));
                    stop.store(true,std::memory_order_relaxed);
                }
            }catch(...){workers[i].error=std::current_exception();}
        });
    }catch(...){stop.store(true);for(auto& t:threads)if(t.joinable())t.join();throw;}
    for(auto& t:threads)if(t.joinable())t.join();
    int selected=winner.load();std::uint64_t errors=0;
    for(const auto& w:workers)if(w.error)++errors;
    if(selected<0){
        if(errors)for(const auto& w:workers)if(w.error)std::rethrow_exception(w.error);
        selected=0;
    }
    const auto index=static_cast<std::size_t>(selected);
    const auto result=workers[index].result.result;
    for(const auto& w:workers)
        if(!w.error&&w.result.result!=SolveResult::Unknown&&result!=SolveResult::Unknown&&w.result.result!=result)
            throw std::logic_error("portfolio contradiction");
    if(proof_path){
        std::error_code ec;
        if(workers[index].proof&&std::filesystem::exists(*workers[index].proof))
            std::filesystem::copy_file(*workers[index].proof,*proof_path,std::filesystem::copy_options::overwrite_existing,ec);
        else{std::ofstream out(*proof_path,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("portfolio proof creation failed");}
        if(ec)throw std::runtime_error("portfolio proof copy failed: "+ec.message());
    }
    auto output=std::move(workers[index].result);
    output.stats.portfolio_threads=count;output.stats.portfolio_worker_errors=errors;
    return output;
}
} // namespace satsolv
