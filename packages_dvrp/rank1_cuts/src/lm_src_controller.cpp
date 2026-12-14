/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation: generateR1C1/generateR1C3 (rank1_cuts_generator.cpp),
 * helper_rank1_node_based_memory.cpp, and update_rc.cpp.
 * Default size<=5 multiplier catalogue, visit-count separation and limited memory.
 * Original seed/expand/permutation ideas are bounded by the DVRP call budget.
 * Arc semantics follow fill_data.cpp/update_rc.cpp: symmetric edge memory, NOT
 * directed entry memory. Aligned arc discovery/conversion use alternative
 * segment plans. The carry builder remains available; shrink is a coefficient-
 * preserving rebuild operation. No solver or fixed-vehicle-count assumptions. */
#include "lm_src_controller.hpp"
#include "rank1_candidates.hpp"
#include "rank1_arc_memory.hpp"
#include "rank1_node_memory.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
namespace RouteOpt::Rank1Cuts {
namespace {
struct Elapsed {
    double& seconds;
    std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
    ~Elapsed(){seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();}
};
bool contains(const std::vector<int>& v,int i){return std::binary_search(v.begin(),v.end(),i);}
void require(bool ok,const char* why){if(!ok)throw std::invalid_argument(why);}
std::pair<int,int> edge(int i,int j){return {std::min(i,j),std::max(i,j)};}
std::size_t memorySize(const Cuts::CutDefinition& c){
    return c.memoryMode==Cuts::LmMemoryMode::Arc?c.arcMemory.size():c.memory.size();
}
int checkedCoefficient(const Cuts::CutDefinition& c,std::span<const int> seq,Cuts::SeparationWork& work){
    int value=0,previous=0;unsigned char residue=0;
    for(int j:seq){work.check();if(advance(c,residue,previous,j)){
        require(value<std::numeric_limits<int>::max(),"lm coefficient overflow");++value;}previous=j;}
    return value;
}
}
std::vector<MultiplierPlan> defaultPlans(int size) {
    // Original generateOptimalMultiplier(), limited by application's MAX_ROW_RANK1=5.
    if(size==1)return {{{1},2}};
    if(size==3)return {{{1,1,1},2}};
    if(size==4)return {{{2,1,1,1},3}};
    if(size==5)return {{{1,1,1,1,1},2},{{1,1,1,1,1},3},{{2,2,2,1,1},3},
        {{3,3,2,2,1},4},{{2,2,1,1,1},4},{{3,1,1,1,1},4},{{3,2,2,1,1},5}};
    return {};
}
int multiplier(const Cuts::CutDefinition& c,int j) {
    const auto it=std::lower_bound(c.customers.begin(),c.customers.end(),j);
    if(it==c.customers.end() || *it!=j)return 0;
    return c.multipliers.empty()?1:c.multipliers.at(it-c.customers.begin());
}
std::vector<int> key(const Cuts::CutDefinition& c) {
    std::vector<int> out{c.denominator};
    for(std::size_t i=0;i<c.customers.size();++i){out.push_back(c.customers[i]);out.push_back(c.multipliers.empty()?1:c.multipliers.at(i));}
    return out;
}
void validate(const Cuts::CutDefinition& c,int n) {
    auto canonical=[&](const auto& s){return !s.empty() && s.front()>=1 && s.back()<=n &&
        std::is_sorted(s.begin(),s.end()) && std::adjacent_find(s.begin(),s.end())==s.end();};
    require(c.family==Cuts::CutFamily::LmSrc && c.customers.size()<=5,"lm Rank-1 default range is at most 5 customer rows");
    require(c.numerator==1 && (c.multipliers.empty() || c.multipliers.size()==c.customers.size()),"invalid lm multiplier vector");
    auto weights=c.multipliers.empty()?std::vector<int>(c.customers.size(),1):c.multipliers;
    std::sort(weights.begin(),weights.end());bool supported=false;
    for(auto plan:defaultPlans(int(c.customers.size()))){std::sort(plan.multipliers.begin(),plan.multipliers.end());
        supported|=weights==plan.multipliers && c.denominator==plan.denominator;}
    require(supported && c.rhs==std::accumulate(weights.begin(),weights.end(),0)/c.denominator,"unsupported lm-SRC multipliers/RHS");
    require(canonical(c.customers),"invalid lm-SRC base");
    if(c.memoryMode==Cuts::LmMemoryMode::Node){
        require(c.arcMemory.empty() && canonical(c.memory) && std::includes(c.memory.begin(),c.memory.end(),c.customers.begin(),c.customers.end()),"invalid lm-SRC C/M");
    }else{
        require(c.memoryMode==Cuts::LmMemoryMode::Arc && c.memory.empty(),"invalid lm-SRC memory mode");
        require(std::is_sorted(c.arcMemory.begin(),c.arcMemory.end()) &&
            std::adjacent_find(c.arcMemory.begin(),c.arcMemory.end())==c.arcMemory.end(),"noncanonical lm arc memory");
        for(const auto& [i,j]:c.arcMemory)require(i>=1 && i<=j && j<=n,"invalid lm arc-memory endpoint");
    }
}
bool advance(const Cuts::CutDefinition& c,unsigned char& residue,int j) {
    require(c.memoryMode==Cuts::LmMemoryMode::Node,"arc-memory transition requires both endpoints");
    if(!contains(c.memory,j)){residue=0;return false;}
    const int sum=int(residue)+multiplier(c,j);
    const bool carry=sum>=c.denominator;
    residue=static_cast<unsigned char>(sum-(carry?c.denominator:0));return carry;
}
bool advance(const Cuts::CutDefinition& c,unsigned char& residue,int from,int to) {
    if(c.memoryMode==Cuts::LmMemoryMode::Node)return advance(c,residue,to);
    require(c.memoryMode==Cuts::LmMemoryMode::Arc,"invalid lm-SRC memory mode");
    if(!std::binary_search(c.arcMemory.begin(),c.arcMemory.end(),edge(from,to)))residue=0;
    const int sum=int(residue)+multiplier(c,to);
    const bool carry=sum>=c.denominator;
    residue=static_cast<unsigned char>(sum-(carry?c.denominator:0));return carry;
}
int coefficient(const Cuts::CutDefinition& c,std::span<const int> seq) {
    unsigned char residue=0;int value=0,previous=0;
    for(int j:seq){if(advance(c,residue,previous,j)) {
        if(value==std::numeric_limits<int>::max())throw std::overflow_error("lm coefficient overflow");++value;
    }previous=j;}
    return value;
}
bool extendArcMemory(Cuts::CutDefinition& cut,std::span<const Cuts::CutColumnView> support,Cuts::SeparationWork& work) {
    require(cut.family==Cuts::CutFamily::LmSrc && cut.memoryMode==Cuts::LmMemoryMode::Arc,"expected arc cut");
    auto selected=alignedArcMemory(cut,cut.arcMemory,support,work);
    if(!selected || !std::includes(selected->begin(),selected->end(),cut.arcMemory.begin(),cut.arcMemory.end()))
        return false;
    // Adding undirected edges only joins segments. Their summed floors cannot
    // decrease, so earlier full coefficients remain full without rescanning.
    auto candidate=cut;
    candidate.arcMemory=std::move(*selected);
    for(const auto& col:support) {
        work.check();
        int weight=0,carry=0,from=0;
        unsigned char residue=0;
        for(int j:col.customers) {
            work.check();
            weight+=multiplier(candidate,j); // bounded by the arc search segment limit
            carry+=advance(candidate,residue,from,j);
            from=j;
        }
        if(carry!=weight/candidate.denominator)return false;
    }
    cut.arcMemory=std::move(candidate.arcMemory);
    return true;
}
std::vector<int> buildMemory(const std::vector<int>& base,const std::vector<int>& old,
    std::span<const Cuts::CutColumnView> columns,double tolerance,Cuts::SeparationWork& work) {
    Cuts::CutDefinition c;c.customers=base;return buildMemory(c,old,columns,tolerance,work);
}
std::vector<int> buildMemory(const Cuts::CutDefinition& cut,const std::vector<int>& old,
    std::span<const Cuts::CutColumnView> columns,double tolerance,Cuts::SeparationWork& work) {
    require(cut.memoryMode==Cuts::LmMemoryMode::Node,"node-memory builder received arc mode");
    std::set<int> memory(cut.customers.begin(),cut.customers.end());memory.insert(old.begin(),old.end());
    for(const auto& col:columns) {
        work.check();if(col.weight<=tolerance)continue;
        int residue=0;std::vector<int> between;
        for(int i:col.customers) {
            work.check();const int weight=multiplier(cut,i);
            if(weight) {
                const int sum=residue+weight;
                if(sum>=cut.denominator){memory.insert(between.begin(),between.end());between.clear();}
                residue=sum%cut.denominator;
            } else if(residue)between.push_back(i);
        }
    }
    return {memory.begin(),memory.end()};
}
std::vector<int> selectMemory(const Cuts::CutDefinition& cut,const std::vector<int>& old,
    std::span<const Cuts::CutColumnView> columns,double tolerance,Cuts::SeparationWork& work) {
    // Adapted from findPlan4R1CMulti + combinations/findMem: each support route
    // offers alternative segment sets preserving its full weighted coefficient.
    // Use a certified fallback and a bounded LOCAL heuristic allowance, never reset
    // the caller's work/deadline or claim that the memory minimization is exact.
    auto best=buildMemory(cut,old,columns,tolerance,work);
    const auto fallback=best;
    auto join=[](const auto& a,const auto& b){std::vector<int> out;
        std::set_union(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(out));return out;};
    const auto mandatory=join(cut.customers,old);
    Cuts::SeparationWork local{work.budget};
    local.budget.maxWork=std::min<std::size_t>(20000,(work.budget.maxWork-work.used)/4);
    struct Charge {Cuts::SeparationWork& parent;Cuts::SeparationWork& child;~Charge(){parent.used+=child.used;}} charge{work,local};
    try {
        using Memory=std::vector<int>;using Plans=std::vector<Memory>;
        std::vector<Plans> choices;
        for(const auto& col:columns){local.check();if(col.weight<=tolerance)continue;
            std::vector<int> weights;std::vector<Memory> gaps;Memory gap;int sum=0;
            for(int j:col.customers){local.check();const int value=multiplier(cut,j);
                if(value){if(!weights.empty()){std::sort(gap.begin(),gap.end());gap.erase(std::unique(gap.begin(),gap.end()),gap.end());gaps.push_back(gap);}
                    gap.clear();weights.push_back(value);require(sum<=std::numeric_limits<int>::max()-value,"memory weight sum overflow");sum+=value;
                }else if(!weights.empty())gap.push_back(j);}
            if(sum<cut.denominator)continue;
            // ng walks need not be elementary. Bound optional recursion depth;
            // an arbitrarily long valid walk still has the certified fallback.
            if(weights.size()>256)return fallback;
            Plans plans;std::size_t enumerated=0;
            std::function<void(std::size_t,int,int,const Memory&)> enumerate=[&](std::size_t position,int residue,int discard,const Memory& memory){
                local.check();if(enumerated>=128)return;
                residue=(residue+weights[position])%cut.denominator;
                if(position+1==weights.size()){
                    ++enumerated;
                    for(const auto& p:plans)if(std::includes(memory.begin(),memory.end(),p.begin(),p.end()))return;
                    std::erase_if(plans,[&](const auto& p){return std::includes(p.begin(),p.end(),memory.begin(),memory.end());});
                    plans.push_back(memory);return;
                }
                if(!residue){enumerate(position+1,0,discard,memory);return;}
                enumerate(position+1,residue,discard,join(memory,gaps[position]));
                if(residue<=discard)enumerate(position+1,0,discard-residue,memory);
            };
            enumerate(0,0,sum%cut.denominator,mandatory);
            if(plans.empty())continue; // Certified baseline remains available.
            std::sort(plans.begin(),plans.end(),[](const auto& a,const auto& b){return a.size()!=b.size()?a.size()<b.size():a<b;});
            choices.push_back(std::move(plans));
        }
        auto accept=[&](const Memory& candidate){local.check();
            if(candidate.size()<best.size() || (candidate.size()==best.size() && candidate<best))best=candidate;};
        std::size_t combinations=1;
        for(const auto& p:choices){local.check();if(combinations>4096/p.size()){combinations=4097;break;}combinations*=p.size();}
        if(combinations<=4096 && choices.size()<=256){
            std::function<void(std::size_t,const Memory&)> combine=[&](std::size_t route,const Memory& memory){
                local.check();if(memory.size()>best.size())return;
                if(route==choices.size()){accept(memory);return;}
                for(const auto& p:choices[route])combine(route+1,join(memory,p));
            };combine(0,mandatory);
        }else{
            // Two deterministic greedy orders account for nodes shared across routes.
            for(bool reverse:{false,true}){auto selected=mandatory;
                for(std::size_t i=0;i<choices.size();++i){const auto& plans=choices[reverse?choices.size()-1-i:i];
                    Memory chosen;bool first=true;for(const auto& p:plans){local.check();auto merged=join(selected,p);
                        if(first || merged.size()<chosen.size() || (merged.size()==chosen.size() && merged<chosen)){chosen=std::move(merged);first=false;}}
                    selected=std::move(chosen);
                }accept(selected);}
        }
        // Verify the selected plan at the actual node level. Unioning plans can only
        // increase coefficients, but none may exceed full memory; preserve equality.
        auto candidate=cut;candidate.memory=best;
        for(const auto& col:columns){local.check();if(col.weight<=tolerance)continue;int sum=0,actual=0;unsigned char state=0;
            for(int j:col.customers){local.check();const int value=multiplier(cut,j);require(sum<=std::numeric_limits<int>::max()-value,"memory verification overflow");sum+=value;actual+=advance(candidate,state,j);}
            require(actual==sum/cut.denominator,"memory plan lost a support coefficient");}
        return best;
    }catch(const Cuts::SeparationStop& e){
        if(e.status!=Cuts::SeparationStatus::SoftLimit)throw;
        // Any best union above is analytically feasible, but if final verification
        // was interrupted publish only the already constructed conservative memory.
        return fallback;
    }
}
std::vector<std::pair<int,int>> buildArcMemory(const Cuts::CutDefinition& cut,
    const std::vector<std::pair<int,int>>& old,std::span<const Cuts::CutColumnView> columns,
    double tolerance,Cuts::SeparationWork& work) {
    require(cut.memoryMode==Cuts::LmMemoryMode::Arc,"arc-memory builder received node mode");
    std::set<std::pair<int,int>> memory;
    for(const auto& [i,j]:old){work.check();memory.insert(edge(i,j));}
    for(const auto& col:columns){work.check();if(col.weight<=tolerance)continue;
        int residue=0,previous=0;std::vector<std::pair<int,int>> between;
        for(int j:col.customers){
            work.check();
            // Every edge since the previous carry is required if its residual
            // contributes to this carry, including base-to-base and self edges.
            // If a carry leaves a residue, its endpoint seeds the next segment.
            if(previous && residue)between.push_back(edge(previous,j));
            const int sum=residue+multiplier(cut,j);
            if(sum>=cut.denominator){memory.insert(between.begin(),between.end());between.clear();}
            residue=sum%cut.denominator;previous=j;
        }
    }
    return {memory.begin(),memory.end()};
}
std::vector<std::pair<int,int>> selectArcMemory(const Cuts::CutDefinition& cut,
    const std::vector<std::pair<int,int>>& old,std::span<const Cuts::CutColumnView> columns,
    double tolerance,Cuts::SeparationWork& work) {
    const auto fallback=buildArcMemory(cut,old,columns,tolerance,work);
    auto selected=cut;selected.arcMemory=fallback;
    std::set<std::pair<int,int>> mandatory;
    for(const auto& [i,j]:old)mandatory.insert(edge(i,j));
    Cuts::SeparationWork local{work.budget};
    local.budget.maxWork=std::min<std::size_t>(20000,(work.budget.maxWork-work.used)/4);
    struct Charge {Cuts::SeparationWork& parent;Cuts::SeparationWork& child;~Charge(){parent.used+=child.used;}} charge{work,local};
    try {
        std::vector<std::pair<std::span<const int>,int>> support;
        for(const auto& col:columns){local.check();if(col.weight<=tolerance)continue;int sum=0;
            for(int j:col.customers){local.check();const int w=multiplier(cut,j);
                require(sum<=std::numeric_limits<int>::max()-w,"arc memory weight sum overflow");sum+=w;}
            support.emplace_back(col.customers,sum/cut.denominator);
        }
        for(const auto& e:fallback){local.check();if(mandatory.contains(e))continue;
            auto trial=selected;
            trial.arcMemory.erase(std::lower_bound(trial.arcMemory.begin(),trial.arcMemory.end(),e));
            bool preserves=true;
            for(const auto& [seq,expected]:support){local.check();
                if(checkedCoefficient(trial,seq,local)!=expected){preserves=false;break;}}
            if(preserves)selected.arcMemory.swap(trial.arcMemory);
        }
        local.check();return selected.arcMemory;
    }catch(const Cuts::SeparationStop& e){
        if(e.status!=Cuts::SeparationStatus::SoftLimit)throw;
        return fallback; // No partially verified optimization escapes its allowance.
    }
}
Cuts::CutDefinition reduceMemory(const Cuts::CutDefinition& cut,
    std::span<const Cuts::CutColumnView> columns,Cuts::SeparationWork& work) {
    work.check();
    require(cut.memoryMode==Cuts::LmMemoryMode::Node || cut.memoryMode==Cuts::LmMemoryMode::Arc,"invalid lm-SRC memory mode");
    std::vector<std::pair<std::span<const int>,int>> nonzero;
    for(const auto& col:columns){work.check();require(std::isfinite(col.weight),"nonfinite shrink LP weight");
        if(col.weight!=0)nonzero.emplace_back(col.customers,checkedCoefficient(cut,col.customers,work));}
    auto selected=cut;
    auto preserves=[&](const auto& trial){
        for(const auto& [seq,expected]:nonzero){work.check();
            if(checkedCoefficient(trial,seq,work)!=expected)return false;}
        return true;
    };
    if(cut.memoryMode==Cuts::LmMemoryMode::Node){
        for(int j:cut.memory){work.check();if(contains(cut.customers,j))continue;
            auto trial=selected;trial.memory.erase(std::lower_bound(trial.memory.begin(),trial.memory.end(),j));
            if(preserves(trial))selected.memory.swap(trial.memory);
        }
    }else{
        for(const auto& e:cut.arcMemory){work.check();auto trial=selected;
            trial.arcMemory.erase(std::lower_bound(trial.arcMemory.begin(),trial.arcMemory.end(),e));
            if(preserves(trial))selected.arcMemory.swap(trial.arcMemory);
        }
    }
    work.check();return selected;
}
Cuts::LmSrcSeparationResult separate(int n,std::span<const Cuts::CutColumnView> columns,
    std::span<const Cuts::CutDefinition> existing,const Cuts::LmSrcSeparationOptions& o,Cuts::SeparationWork& work,
    const std::vector<std::vector<double>>* distances) {
    using namespace Cuts;LmSrcSeparationResult result;const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(n>=0 && std::isfinite(o.violationTolerance) && o.violationTolerance>0 &&
            std::isfinite(o.supportTolerance) && o.supportTolerance>=0 && o.maxBaseSize>=3 && o.maxBaseSize<=5 &&
            (o.memoryMode==LmMemoryMode::Node || o.memoryMode==LmMemoryMode::Arc),"invalid lm separator options");
        if(!o.maxCandidates || !o.maxUpdates)throw SeparationStop{SeparationStatus::SoftLimit};
        const bool aligned=o.routeOptCandidates && n>8 && o.maxBaseSize==5;
        if(aligned)require(distances && distances->size()>std::size_t(n),"missing Rank-1 customer distances");
        std::map<std::vector<int>,const CutDefinition*> old;
        for(const auto& c:existing){work.check();if(c.family==CutFamily::LmSrc){validate(c,n);require(old.emplace(key(c),&c).second,"duplicate lm weighted base");}}
        auto stateVertices=[&](const CutDefinition& c) {
            std::vector<int> vertices=c.customers;
            if(c.memoryMode==LmMemoryMode::Node)for(int j:c.memory){work.check();vertices.push_back(j);}
            else for(auto [i,j]:c.arcMemory){work.check();vertices.push_back(i);vertices.push_back(j);}
            std::sort(vertices.begin(),vertices.end());vertices.erase(std::unique(vertices.begin(),vertices.end()),vertices.end());
            return vertices;
        };
        std::vector<std::size_t> oldVertexStates;
        if(o.maxStatesPerCustomer) {
            oldVertexStates.resize(std::size_t(n)+1);
            for(const auto& [identity,c]:old)for(int j:stateVertices(*c)){work.check();++oldVertexStates[j];}
        }
        std::vector<std::set<int>> neighbors(static_cast<std::size_t>(n)+1);
        struct Posting {std::size_t column;int visits;};
        std::vector<std::vector<Posting>> postings(static_cast<std::size_t>(n)+1);
        std::vector<bool> positiveRepeat(static_cast<std::size_t>(n)+1,false);
        std::vector<CutColumnView> nonzero,support;
        std::vector<bool> inSearch(aligned?columns.size():0);
        // Validate ALL columns once, including zero weights. Keep tiny signed weights;
        // supportTolerance is only for the candidate graph and memory construction.
        for(std::size_t column=0;column<columns.size();++column) {
            const auto& col=columns[column];
            work.check();require(std::isfinite(col.weight) && col.weight>=-1e-6,"invalid lm LP weight");
            if(col.weight==0)++result.statistics.zeroColumns;
            else {nonzero.push_back(col);++result.statistics.nonzeroColumns;}
            // RouteOpt updateInfo drops nearly integral columns for ARC discovery
            // only. Never project lambda in the final limited-memory calculation.
            const bool search=col.weight>o.supportTolerance && (!aligned || o.memoryMode==LmMemoryMode::Node ||
                (col.weight>=1e-3 && col.weight<=1.-1e-3));
            if(aligned)inSearch[column]=search;
            if(aligned && col.weight>o.supportTolerance && !col.customers.empty())support.push_back(col);
            int previous=0;for(int i:col.customers){work.check();++result.statistics.inputVisits;
                require(i>=1 && i<=n,"non-customer in lm input");
                if(col.weight!=0) {
                    auto& list=postings[i];
                    if(list.empty() || list.back().column!=column)list.push_back({column,1});
                    else {require(list.back().visits<std::numeric_limits<int>::max(),"lm visit count overflow");++list.back().visits;
                        if(col.weight>0)positiveRepeat[i]=true;}
                }
                if(previous && previous!=i && search){neighbors[previous].insert(i);neighbors[i].insert(previous);}previous=i;}
        }
        if(aligned) {
            std::sort(support.begin(),support.end(),[&](const auto& a,const auto& b){work.check();return a.weight>b.weight;});
            if(o.memoryMode==LmMemoryMode::Arc)
                std::erase_if(support,[](const auto& v){return v.weight<1e-3 || v.weight>1.-1e-3;});
        }
        const auto& memoryColumns=aligned?support:nonzero;
        auto less=[](const auto& a,const auto& b){return a.violation!=b.violation?a.violation>b.violation:
            memorySize(a.definition)!=memorySize(b.definition)?memorySize(a.definition)<memorySize(b.definition):
            a.definition.customers!=b.definition.customers?a.definition.customers<b.definition.customers:key(a.definition)<key(b.definition);};
        std::vector<LmSrcCandidate> pool;
        // rank1_cuts_selector.cpp ranks full coefficients on the filtered,
        // sorted solution, not the signed violation of the actual lm row.
        // That violation remains the admission test and the reported value.
        std::vector<std::pair<double,std::size_t>> order;
        std::vector<int> weights(aligned?static_cast<std::size_t>(n)+1:0);
        std::vector<int> visits(columns.size(),0);
        std::vector<std::size_t> touched;
        const bool balanced=!aligned && o.balancedSelection && o.maxBaseSize>3;
        auto publish=[&]() {
            Elapsed timing{result.statistics.selectionSeconds};
            ++result.statistics.selections;
            if(aligned) {
                std::sort(order.begin(),order.end(),[&](const auto& a,const auto& b){work.check();return a.first>b.first;});
                if(order.size()>o.maxCandidates)order.resize(o.maxCandidates);
            }
            std::vector<LmSrcCandidate> chosen;std::size_t active=old.size();
            std::vector<bool> selected(pool.size(),false);
            auto vertexStates=oldVertexStates;
            auto take=[&](int family,std::size_t quota){std::size_t taken=0;
                const auto count=aligned?order.size():pool.size();
                for(std::size_t rank=0;rank<count && taken<quota && chosen.size()<o.maxUpdates;++rank){work.check();
                    const auto i=aligned?order[rank].second:rank;
                    const auto& c=pool[i];if(selected[i] || (family>=0 && int(c.definition.customers.size()>3)!=family))continue;
                    if(!c.definition.id && active>=o.maxActiveCuts){++result.statistics.activeQuotaRejected;continue;}
                    if(o.maxStatesPerCustomer) {
                        const auto vertices=stateVertices(c.definition);
                        std::vector<int> before;
                        if(c.definition.id)before=stateVertices(*old.at(key(c.definition)));
                        bool fits=true;
                        for(int j:vertices){work.check();if(!std::binary_search(before.begin(),before.end(),j) &&
                            vertexStates[j]>=o.maxStatesPerCustomer){fits=false;break;}}
                        if(!fits){++result.statistics.stateQuotaRejected;continue;}
                        for(int j:vertices){work.check();if(!std::binary_search(before.begin(),before.end(),j))++vertexStates[j];}
                    }
                    if(!c.definition.id)++active;
                    chosen.push_back(c);selected[i]=true;++taken;
                }};
            if(balanced) {
                std::size_t available=old.size()<o.maxActiveCuts?std::min(o.maxUpdates,o.maxActiveCuts-old.size()):0;
                for(const auto& c:pool){work.check();if(c.definition.id && available<o.maxUpdates)++available;}
                if(o.smallFamilyUpdates) {
                    take(0,std::min(o.smallFamilyUpdates,o.maxUpdates));
                    take(1,o.maxUpdates-std::min(o.smallFamilyUpdates,o.maxUpdates));
                } else {take(0,available/2+available%2);take(1,available/2);}
            }
            if(!balanced || !o.smallFamilyUpdates)take(-1,o.maxUpdates);
            if(!aligned)std::sort(chosen.begin(),chosen.end(),[&](const auto& a,const auto& b){work.check();return less(a,b);});
            work.check();result.candidates.swap(chosen);
        };
        auto checkpoint=[&](LmSrcCandidate candidate) {
            // The aligned search already limits each family BEFORE memory construction.
            // Publish the first safe checkpoint, then select the batch once at the end.
            if(aligned) {
                const auto& cut=candidate.definition;
                for(int j:cut.customers)weights[j]=multiplier(cut,j);
                double score=0.;
                for(const auto& col:support) {
                    work.check();
                    long long numerator=0;
                    for(int j:col.customers)numerator+=weights[j];
                    score+=static_cast<double>(numerator/cut.denominator)*col.weight;
                }
                for(int j:cut.customers)weights[j]=0;
                require(std::isfinite(score),"nonfinite rank-1 selection score");
                order.emplace_back(score-cut.rhs,pool.size());
                pool.push_back(std::move(candidate));
                if(pool.size()==1)publish();
                return;
            }
            // The previous checkpoint survives cancellation during insertion,
            // quota selection or copying. Only a complete selection is published.
            auto position=std::lower_bound(pool.begin(),pool.end(),candidate,
                [&](const auto& a,const auto& b){work.check();return less(a,b);});
            pool.insert(position,std::move(candidate));
            if(pool.size()>o.maxCandidates) {
                std::size_t erase=pool.size()-1;
                if(balanced) {
                    std::size_t small=0;for(const auto& c:pool){work.check();small+=c.definition.customers.size()<=3;}
                    const auto smallQuota=o.smallFamilyUpdates?std::min(o.smallFamilyUpdates,o.maxCandidates):o.maxCandidates/2+o.maxCandidates%2;
                    const auto highQuota=o.maxCandidates-smallQuota;
                    for(std::size_t i=pool.size();i-->0;){work.check();
                        if(pool[i].definition.customers.size()<=3 ? small>smallQuota : pool.size()-small>highQuota){erase=i;break;}}
                }
                pool.erase(pool.begin()+erase);
            }
            publish();
        };
        std::set<std::pair<double,std::vector<int>>> seeds;
        auto unit=[](std::vector<int> base){CutDefinition c;c.family=CutFamily::LmSrc;c.customers=std::move(base);c.rhs=int(c.customers.size()/2);return c;};
        std::array<std::vector<LmSrcCandidate>,4> small;
        auto consider=[&](CutDefinition cut,bool shortlist=false) {
            work.check();++result.statistics.generated;
            const auto& base=cut.customers;
            const auto it=old.find(key(cut));const CutDefinition* prior=it==old.end()?nullptr:it->second;
            if(!prior && old.size()>=o.maxActiveCuts){++result.statistics.activeQuotaRejected;return;}
            // With no positive repeated visit, a 1SRC has LHS <= 0 even when
            // tiny negative weights are present. Its RHS is zero.
            if(base.size()==1 && !positiveRepeat[base[0]]){++result.statistics.skippedSingletons;return;}
            long double full=0;
            touched.clear();
            for(int i:base)for(const auto& p:postings[i]) {
                work.check();++result.statistics.coefficientEntries;
                if(visits[p.column]==0)touched.push_back(p.column);
                const long long count=static_cast<long long>(p.visits)*multiplier(cut,i)+visits[p.column];
                require(count<=std::numeric_limits<int>::max(),"lm weighted count overflow");
                visits[p.column]=int(count);
            }
            // Rank small bases on the same support as the reference search.
            // Admission below always replays the limited coefficients on the signed LP.
            std::sort(touched.begin(),touched.end(),[&](auto a,auto b){work.check();return a<b;});
            for(auto j:touched) {
                work.check();
                if(!aligned || !shortlist || inSearch[j])
                    full+=static_cast<long double>(columns[j].weight)*(visits[j]/cut.denominator);
                visits[j]=0;
            }
            const int rhs=cut.rhs;
            if(!aligned && o.maxBaseSize>3 && base.size()==3){seeds.emplace(double(full-rhs),base);if(seeds.size()>o.maxCandidates)seeds.erase(seeds.begin());}
            if(full-rhs<=o.violationTolerance)return;
            if(aligned && shortlist) {
                small[base.size()].push_back({std::move(cut),double(full-rhs)});
                return;
            }
            ++result.statistics.fullViolated;
            cut.id=prior?prior->id:0;
            cut.memoryMode=prior?prior->memoryMode:o.memoryMode;
            {
                Elapsed timing{result.statistics.memorySeconds};
                ++result.statistics.memoryCalls;
                if(cut.memoryMode==LmMemoryMode::Node){
                    cut.arcMemory.clear();
                    if(aligned && o.optimizeMemory) {
                        auto selected=alignedNodeMemory(n,cut,prior?prior->memory:std::vector<int>{},memoryColumns,o.supportTolerance,work);
                        if(!selected){++result.statistics.rejected;++result.statistics.memoryRejected;return;}
                        cut.memory=std::move(*selected);
                    } else cut.memory=o.optimizeMemory?
                        selectMemory(cut,prior?prior->memory:std::vector<int>{},memoryColumns,o.supportTolerance,work):
                        buildMemory(cut,prior?prior->memory:std::vector<int>{},memoryColumns,o.supportTolerance,work);
                    if(cut.memory.size()>o.maxMemory){++result.statistics.rejected;++result.statistics.memoryRejected;return;}
                    if(prior && prior->memory==cut.memory){++result.statistics.rejected;++result.statistics.unchangedMemory;return;}
                }else{
                    cut.memory.clear();
                    const auto& previous=prior?prior->arcMemory:std::vector<std::pair<int,int>>{};
                    if(aligned && o.optimizeMemory) {
                        auto selected=alignedArcMemory(cut,previous,memoryColumns,work);
                        if(!selected){++result.statistics.rejected;++result.statistics.memoryRejected;return;}
                        cut.arcMemory=std::move(*selected);
                    } else cut.arcMemory=o.optimizeMemory?
                        selectArcMemory(cut,previous,memoryColumns,o.supportTolerance,work):
                        buildArcMemory(cut,previous,memoryColumns,o.supportTolerance,work);
                    if(cut.arcMemory.size()>o.maxArcMemory){++result.statistics.rejected;++result.statistics.memoryRejected;return;}
                    if(prior && prior->arcMemory==cut.arcMemory){++result.statistics.rejected;++result.statistics.unchangedMemory;return;}
                }
            }
            long double lhs=0;
            {
                Elapsed timing{result.statistics.verificationSeconds};
                for(const auto& col:nonzero) {
                    work.check();
                    unsigned char residue=0;
                    int previous=0,count=0;
                    for(int j:col.customers){work.check();count+=advance(cut,residue,previous,j);previous=j;}
                    lhs+=static_cast<long double>(col.weight)*count;
                }
            }
            const double violation=static_cast<double>(lhs-rhs);
            require(std::isfinite(violation),"nonfinite lm violation");
            if(violation<=o.violationTolerance){++result.statistics.rejected;return;}
            checkpoint({std::move(cut),violation});
        };
        // Always revisit active bases: their memory may need strengthening even
        // if the current support graph no longer proposes that triple.
        for(const auto& [identity,c]:old)consider(*c);
        for(int i=1;i<=n;++i) {work.check();auto c=unit({i});if(!old.contains(key(c)))consider(std::move(c),true);}
        for(int i=1;i<=n;++i)for(int j=i+1;j<=n;++j) {
            work.check();
            auto triple=[&](int k){work.check();auto c=unit({i,j,k});if(!old.contains(key(c)))consider(std::move(c),true);};
            if(n<=5){for(int k=j+1;k<=n;++k)triple(k);continue;}
            // The original >=2-edge test, without visiting every disconnected triple:
            // if i-j exists, k is in the union; otherwise k is in the intersection.
            auto a=neighbors[i].upper_bound(j),b=neighbors[j].upper_bound(j);
            const auto ae=neighbors[i].end(),be=neighbors[j].end();
            if(neighbors[i].contains(j)) {
                while(a!=ae || b!=be){work.check();int k;
                    if(b==be || (a!=ae && *a<*b))k=*a++;
                    else if(a==ae || *b<*a)k=*b++;
                    else {k=*a++;++b;}triple(k);}
            } else {
                while(a!=ae && b!=be){work.check();
                    if(*a<*b)++a;else if(*b<*a)++b;else {const int k=*a++;++b;triple(k);}}
            }
        }
        if(aligned && old.size()<o.maxActiveCuts) {
            // generateR1C1/3 and getHighDimCuts each have their own shortlist.
            // A plan is a weighted row; customer set alone is not its identity.
            std::set<std::vector<int>> proposed;
            for(auto& group:small) {
                if(group.empty())continue;
                const std::size_t limit=group.front().definition.customers.size()==1?100:150;
                std::sort(group.begin(),group.end(),[&](const auto& a,const auto& b){work.check();return a.violation>b.violation;});
                if(group.size()>limit)group.resize(limit);
                for(auto& entry:group) {
                    proposed.insert(key(entry.definition));
                    consider(std::move(entry.definition));
                }
            }
            std::vector<LmSrcCandidate> winners;
            {
                Elapsed timing{result.statistics.highSeconds};
                winners=generateHighDimensional(n,support,*distances,o,work,result.statistics);
            }
            std::array<std::size_t,6> kept{};
            for(auto& winner:winners) {
                work.check();
                auto& count=kept.at(winner.definition.customers.size());
                if(count>=100)continue;
                auto identity=key(winner.definition);
                if(old.contains(identity) || !proposed.insert(std::move(identity)).second)continue;
                ++count;
                consider(std::move(winner.definition));
            }
        } else if(o.maxBaseSize>3 && n>=4 && old.size()<o.maxActiveCuts) {
            std::set<std::vector<int>> searched;
            auto high=[&](const std::vector<int>& base) {
                work.check();if(!searched.insert(base).second)return;
                for(auto plan:defaultPlans(int(base.size()))) {
                    std::sort(plan.multipliers.begin(),plan.multipliers.end());
                    do {work.check();CutDefinition c;c.family=CutFamily::LmSrc;c.customers=base;
                        c.multipliers=plan.multipliers;c.denominator=plan.denominator;
                        c.rhs=std::accumulate(c.multipliers.begin(),c.multipliers.end(),0)/c.denominator;
                        if(!old.contains(key(c)))consider(std::move(c));
                    }while(std::next_permutation(plan.multipliers.begin(),plan.multipliers.end()));
                }
            };
            if(n<=8) {
                // Exhaustive small-domain separation is a testable reference for the heuristic.
                for(int a=1;a<=n;++a)for(int b=a+1;b<=n;++b)for(int c=b+1;c<=n;++c)for(int d=c+1;d<=n;++d){
                    high({a,b,c,d});if(o.maxBaseSize>=5)for(int e=d+1;e<=n;++e)high({a,b,c,d,e});}
            } else {
                // Grow promising three-row support seeds. Evaluate all multiplier assignments,
                // not just one uniform multiplier or one arbitrary customer ordering.
                for(auto seed=seeds.rbegin();seed!=seeds.rend();++seed) {
                    std::set<int> extension;for(int j:seed->second)for(int k:neighbors[j]){work.check();if(!contains(seed->second,k))extension.insert(k);}
                    for(int j:extension) {auto four=seed->second;four.push_back(j);std::sort(four.begin(),four.end());high(four);
                        if(o.maxBaseSize<5)continue;
                        auto more=extension;for(int k:neighbors[j]){work.check();more.insert(k);}
                        for(int k:more)if(!contains(four,k)){auto five=four;five.push_back(k);std::sort(five.begin(),five.end());high(five);}
                    }
                }
            }
        }
        if(aligned && pool.size()>1)publish();
        work.check();result.status=SeparationStatus::Complete;
        result.message="lm-SRC heuristic complete; not a proof of no other violated cuts";
    }catch(const SeparationStop& e){result.status=e.status;
        if(std::chrono::steady_clock::now()>=work.budget.deadline)result.status=SeparationStatus::TimeLimit;
        if(result.status==SeparationStatus::SoftLimit && !result.candidates.empty())result.status=SeparationStatus::Partial;
        result.message=result.status==SeparationStatus::Partial?"lm-SRC soft limit; verified checkpoint only, search incomplete":"lm-SRC work interrupted; batch discarded";}
     catch(const std::bad_alloc&){result.status=SeparationStatus::ResourceLimit;result.message="lm-SRC allocation failed";}
     catch(const std::exception& e){result.status=SeparationStatus::Error;result.message=e.what();}
    if(!usableLmBatch(result.status))result.candidates.clear();
    result.statistics.work=work.used;result.statistics.accepted=result.candidates.size();
    result.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return result;
}
}
