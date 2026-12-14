#include "satsolv/simplifier.hpp"
#include "satsolv/indexed_heap.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <limits>
#include <stdexcept>

namespace satsolv {
namespace {
int variable(int lit) { return lit < 0 ? -lit : lit; }
std::size_t index(int lit) { return 2U*static_cast<std::size_t>(variable(lit)-1)+(lit < 0 ? 1U : 0U); }
bool order(int a, int b) { return variable(a) != variable(b) ? variable(a) < variable(b) : a < b; }
bool normalize(std::vector<int>& clause) {
    std::sort(clause.begin(),clause.end(),order);
    clause.erase(std::unique(clause.begin(),clause.end()),clause.end());
    for (std::size_t i = 1; i < clause.size(); ++i) if (clause[i] == -clause[i-1]) return false;
    return true;
}
}

SimplifyResult eliminate_bounded(const Formula& input, std::uint64_t budget,
    const std::function<void(const std::vector<int>&)>& emit,
    const std::function<bool()>& interrupted,bool scaled,std::uint64_t workspace_bytes) {
    SimplifyResult result;
    if(input.variables<0||input.variables>std::numeric_limits<int>::max()/2||budget==0||interrupted())return result;
    if(!scaled&&(input.variables>200000||input.clauses.size()>1000000))return result;
    if(input.clauses.size()>static_cast<std::size_t>(std::numeric_limits<int>::max()/2))return result;
    std::uint64_t estimate=65536;
    const auto charge_space=[&](std::uint64_t n,std::uint64_t width){
        if(estimate>workspace_bytes||n>(workspace_bytes-estimate)/width)return false;
        estimate+=n*width;return true;
    };
    if(scaled&&(!charge_space(static_cast<std::uint64_t>(input.variables)+1,160)||
        !charge_space(input.clauses.size(),192)))return result;
    std::uint64_t literals = 0;
    for (const auto& clause : input.clauses) {
        if (clause.empty()) return result;
        if(scaled&&(!charge_space(clause.size(),80)||interrupted()))return result;
        literals += clause.size();
        for (int lit : clause) {
            const auto v = lit < 0 ? -static_cast<std::int64_t>(lit) : static_cast<std::int64_t>(lit);
            if (v == 0 || v > input.variables) throw std::invalid_argument("invalid elimination literal");
        }
        if (!scaled && literals > 2000000) return result;
    }
    result.applied = true;
    result.workspace_estimate=scaled?estimate:0;
    result.formula.variables = input.variables;
    auto& clauses = result.formula.clauses;
    if(scaled)clauses.reserve(input.clauses.size());
    for(auto c:input.clauses){if(scaled&&interrupted())return {};if(normalize(c))clauses.push_back(std::move(c));}
    std::vector<std::uint8_t> live(clauses.size(),1);
    std::vector<std::vector<int>> occurrences(static_cast<std::size_t>(2*input.variables));
    std::vector<std::size_t> counts(occurrences.size(),0);
    std::vector<std::uint8_t> eliminated(static_cast<std::size_t>(input.variables+1),0);
    std::vector<double> costs(eliminated.size(),0);
    std::vector<std::uint64_t> ranks(eliminated.size(),0);
    std::uint64_t live_literals = 0;
    const auto literal_limit = scaled?literals:std::min<std::uint64_t>(2000000,4*literals+1024);
    const auto initial_descriptors=clauses.size();
    std::uint64_t added_clauses=0,added_literals=0;
    IndexedHeap heap;
    heap.reset(costs,ranks);
    for(std::size_t i=0;i<clauses.size();++i){
        if(scaled&&(i%1024==0)&&interrupted())return {};
        for(int lit:clauses[i]){
            occurrences[index(lit)].push_back(static_cast<int>(i));++counts[index(lit)];++live_literals;
        }
    }
    std::uint64_t ticks=0;
    const auto take=[&](){
        if(!budget)return false;
        --budget;++result.elimination_work;
        return (++ticks&1023U)!=0U||!interrupted();
    };
    if(scaled){
        const auto limit=budget/3;
        const auto available=[&](){return result.elimination_work<limit&&!interrupted();};
        const auto pay=[&](std::size_t n){
            if(n>limit-result.elimination_work||n>budget)return false;
            for(std::size_t k=0;k<n;++k)if(!take())return false;
            return true;
        };
        const auto remove=[&](std::size_t id){
            live[id]=0;live_literals-=clauses[id].size();
            for(int lit:clauses[id])--counts[index(lit)];
        };
        for(std::size_t i=0;i<initial_descriptors&&available();++i){
            if(!live[i]||clauses[i].empty()||clauses[i].size()>16)continue;
            const auto c=clauses[i];
            int rare=c[0];
            for(int lit:c)if(counts[index(lit)]<counts[index(rare)])rare=lit;
            for(int id:occurrences[index(rare)]){
                if(!available()||!pay(1))break;
                const auto j=static_cast<std::size_t>(id);
                if(i==j||!live[j]||c.size()>clauses[j].size()||(c.size()==clauses[j].size()&&i>j))continue;
                if(!pay(c.size()+clauses[j].size()))break;
                if(std::includes(clauses[j].begin(),clauses[j].end(),c.begin(),c.end(),order)){
                    remove(j);++result.subsumed;
                }
            }
            // (A or p), (B or not p), A subset B => B (RUP).
            for(int pivot:c){
                if(!available())break;
                std::vector<int> antecedent;
                for(int lit:c)if(lit!=pivot)antecedent.push_back(lit);
                for(int id:occurrences[index(-pivot)]){
                    if(!available()||!pay(1))break;
                    const auto j=static_cast<std::size_t>(id);
                    if(!live[j]||i==j||c.size()>clauses[j].size())continue;
                    if(!pay(c.size()+clauses[j].size()))break;
                    if(!std::includes(clauses[j].begin(),clauses[j].end(),antecedent.begin(),antecedent.end(),order))continue;
                    if(added_clauses>=initial_descriptors||clauses[j].size()-1>literals-added_literals)break;
                    auto row=clauses[j];
                    const auto at=std::find(row.begin(),row.end(),-pivot);
                    if(at==row.end())throw std::logic_error("SSR occurrence drift");
                    row.erase(at);
                    emit(row);++result.ssr_removed;
                    if(row.empty()){clauses={{}};result.removed_literals=literals;return result;}
                    remove(j);
                    const int next=static_cast<int>(clauses.size());
                    added_literals+=row.size();++added_clauses;live_literals+=row.size();
                    clauses.push_back(std::move(row));live.push_back(1);
                    // New row cannot contain -pivot, hence no iterator
                    // invalidation in the occurrence list being traversed.
                    for(int lit:clauses.back()){occurrences[index(lit)].push_back(next);++counts[index(lit)];}
                }
            }
        }
    }
    const auto refresh = [&](int v) {
        if (eliminated[static_cast<std::size_t>(v)] != 0) return;
        const auto pos = counts[index(v)], neg = counts[index(-v)];
        costs[static_cast<std::size_t>(v)] = -static_cast<double>(pos)*static_cast<double>(neg);
        heap.update(v);
    };
    for(int v=1;v<=input.variables;++v){
        if(scaled&&(v%1024==0)&&interrupted())break;
        ranks[static_cast<std::size_t>(v)]=static_cast<std::uint64_t>(v);
        if(!scaled||counts[index(v)]||counts[index(-v)])refresh(v);
    }
    std::vector<int> pos,neg,changed;
    while (!heap.empty() && budget != 0 && !interrupted()) {
        const int v = heap.pop();
        const auto p = counts[index(v)], n = counts[index(-v)];
        if (p+n == 0 || p > 64 || n > 64 || p+n > 128) continue;
        ++result.elimination_attempts;
        pos.clear(); neg.clear();
        bool complete = true;
        std::size_t parent_literals = 0;
        for (int sign : {v,-v}) for (int id : occurrences[index(sign)]) {
            if (!take()) { complete = false; break; }
            if (live[static_cast<std::size_t>(id)] == 0) continue;
            (sign > 0 ? pos : neg).push_back(id);
            parent_literals += clauses[static_cast<std::size_t>(id)].size();
        }
        if (!complete) break;
        if (pos.size() != p || neg.size() != n) throw std::logic_error("elimination occurrence count drift");
        std::set<std::vector<int>> unique;
        std::size_t new_literals = 0;
        bool allowed = true;
        for (int a : pos) {
            for (int b : neg) {
                std::vector<int> resolvent;
                for (int id : {a,b}) {
                    for (int lit : clauses[static_cast<std::size_t>(id)]) {
                        if (!take()) { complete = false; break; }
                        if (variable(lit) != v) resolvent.push_back(lit);
                    }
                    if (!complete) break;
                }
                if (!complete) break;
                if (resolvent.size() > 64) { allowed = false; break; }
                if (!normalize(resolvent)) { ++result.tautological_resolvents; continue; }
                const auto [it, inserted] = unique.insert(std::move(resolvent));
                if (inserted) new_literals += it->size();
                if (unique.size() > p+n || live_literals-parent_literals+new_literals > literal_limit) { allowed = false; break; }
            }
            if (!complete || !allowed) break;
        }
        if (!complete) break;
        if (!allowed || interrupted()) continue;
        // Historical descriptors are bounded too; a non-growing live formula
        // alone does not bound stale occurrence storage across many eliminations.
        if(!scaled&&clauses.size()+unique.size()>1000000)break;
        if(scaled&&(unique.size()>initial_descriptors-added_clauses||new_literals>literals-added_literals))break;
        Elimination extension;
        extension.variable = v;
        for (int id : pos) extension.parents.push_back(clauses[static_cast<std::size_t>(id)]);
        for (int id : neg) extension.parents.push_back(clauses[static_cast<std::size_t>(id)]);
        for (const auto& c : unique) emit(c);
        if (unique.contains(std::vector<int>{})) {
            clauses = {{}};
            result.removed_literals = literals;
            return result;
        }
        changed.clear();
        eliminated[static_cast<std::size_t>(v)] = 1;
        for (int id : pos) live[static_cast<std::size_t>(id)] = 0;
        for (int id : neg) live[static_cast<std::size_t>(id)] = 0;
        for (const auto& c : extension.parents) for (int lit : c) {
            --counts[index(lit)]; changed.push_back(variable(lit));
        }
        result.eliminations.push_back(std::move(extension));
        live_literals = live_literals-parent_literals+new_literals;
        if(scaled){added_clauses+=unique.size();added_literals+=new_literals;}
        for (const auto& c : unique) {
            const int id = static_cast<int>(clauses.size());
            clauses.push_back(c); live.push_back(1);
            for (int lit : c) { occurrences[index(lit)].push_back(id); ++counts[index(lit)]; changed.push_back(variable(lit)); }
        }
        std::sort(changed.begin(),changed.end());
        changed.erase(std::unique(changed.begin(),changed.end()),changed.end());
        for (int neighbor : changed) refresh(neighbor);
    }
    std::uint64_t final_literals = 0;
    std::size_t out = 0;
    for (std::size_t i = 0; i < clauses.size(); ++i) if (live[i] != 0) {
        final_literals += clauses[i].size();
        if (out != i) clauses[out] = std::move(clauses[i]);
        ++out;
    }
    clauses.resize(out);
    result.removed_literals = literals > final_literals ? literals-final_literals : 0;
    return result;
}
} // namespace satsolv
