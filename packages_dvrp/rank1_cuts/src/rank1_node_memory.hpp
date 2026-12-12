/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of packages/rank1_cuts/separation/src/
 * helper_rank1_node_based_memory.cpp: vertex memory, EASY selection.
 */
#ifndef ROUTEOPT_DVRP_RANK1_NODE_MEMORY_HPP
#define ROUTEOPT_DVRP_RANK1_NODE_MEMORY_HPP
#include "lm_src_controller.hpp"
#include <algorithm>
#include <numeric>
#include <optional>
#include <stdexcept>

namespace RouteOpt::Rank1Cuts {
namespace EasyNodeMemory {
using List=std::vector<int>;
using Plans=std::vector<List>;

// Indices of the gaps to keep between successive visits to the base. For
// plan 0, pairing 2r visits is unique. With 2r+1 visits, skip one even
// position from right to left (the lexicographic order of combinationUtil).
inline bool gapPlans(const List& visits,int denominator,Plans& plans,Cuts::SeparationWork& work) {
    const int count=static_cast<int>(visits.size());
    if(denominator==2) {
        const int pairs=count/2;
        for(int split=pairs;split>=(count%2?0:pairs);--split) {
            work.check();
            auto& plan=plans.emplace_back();
            for(int i=0;i<pairs;++i)plan.push_back(2*i+(i>=split));
        }
        return true;
    }
    // findPlan4R1CMulti: breadth first, retain the no-reset plan first.
    // A reset can spend at most the remaining remainder of the full sum.
    struct State {int begin,remaining;List kept;};
    std::vector<State> queue{{0,std::accumulate(visits.begin(),visits.end(),0)%denominator,{}}};
    for(std::size_t pos=0;pos<queue.size();++pos) {
        auto state=std::move(queue[pos]);
        int residue=0;
        for(int j=state.begin;j+1<count;++j) {
            work.check();
            residue=(residue+visits[j])%denominator;
            if(!residue)continue;
            if(residue<=state.remaining) {
                if(queue.size()>=256)return false;
                queue.push_back({j+1,state.remaining-residue,state.kept});
            }
            state.kept.push_back(j);
        }
        plans.push_back(std::move(state.kept));
    }
    return true;
}
}

// Columns have already passed the separator's local-index validation. No
// origin or return vertex is carried between columns. Only support columns
// determine memory; the caller verifies the final signed LP violation.
inline std::optional<std::vector<int>> alignedNodeMemory(
    int n,const Cuts::CutDefinition& cut,const std::vector<int>& old,
    std::span<const Cuts::CutColumnView> columns,double tolerance,Cuts::SeparationWork& work) {
    using namespace EasyNodeMemory;
    if(n<0 || cut.memoryMode!=Cuts::LmMemoryMode::Node || cut.denominator<2)
        throw std::invalid_argument("invalid aligned node memory input");
    work.check();
    const auto dim=static_cast<std::size_t>(n)+1;
    const auto limit=dim*3/20;
    List weights(dim,0);
    for(int j:cut.customers)weights.at(j)=multiplier(cut,j);
    std::vector<bool> mandatory(dim),selected(dim);
    for(int j:old)selected.at(j)=true;
    for(int j:cut.customers)selected.at(j)=true;
    std::size_t required=0;
    // Avoid exponential plan construction on long ng walks. The exact
    // carry-chain fallback preserves every support coefficient. Reject a
    // conservative fallback if its extra vertices alone exceed the cap.
    auto fallback=[&]() -> std::optional<List> {
        auto memory=buildMemory(cut,old,columns,tolerance,work);
        std::size_t extra=0;
        for(int j:memory)if(!selected.at(j) && ++extra>limit)return std::nullopt;
        return memory;
    };
    std::vector<Plans> choices;
    std::size_t stored=0;
    constexpr std::size_t maxEntries=1u<<18;
    for(const auto& column:columns) {
        work.check();
        if(column.weight<=tolerance)continue;
        List visits,gap;
        Plans gaps;
        for(int j:column.customers) {
            work.check();
            const int w=weights.at(j);
            if(!w) {
                if(!visits.empty() && !mandatory[j])gap.push_back(j);
                continue;
            }
            if(visits.size()>=64)return fallback();
            if(!visits.empty()) {
                std::sort(gap.begin(),gap.end());
                gap.erase(std::unique(gap.begin(),gap.end()),gap.end());
                gaps.emplace_back(std::move(gap));gap.clear();
            }
            visits.push_back(w);
        }
        if(std::accumulate(visits.begin(),visits.end(),0)<cut.denominator)continue;
        Plans plans;
        if(!gapPlans(visits,cut.denominator,plans,work))return fallback();
        // Intersect the vertex unions of all feasible plans for this route.
        // The 15% test excludes the base and inherited memory as such; a
        // previously remembered vertex still counts if it is mandatory now.
        List hits(dim),last(dim,-1);
        int index=0;
        for(const auto& plan:plans) {
            for(int k:plan)for(int j:gaps[k]) {
                work.check();
                if(last[j]!=index){last[j]=index;++hits[j];}
            }
            ++index;
        }
        for(int j=1;j<=n;++j)if(hits[j]==index && !mandatory[j]) {
            mandatory[j]=true;
            if(++required>limit)return std::nullopt;
        }
        if(plans.size()==1)continue;
        Plans alternatives,sets;
        for(const auto& plan:plans) {
            // EASY scores sum of segment cardinalities, NOT union size:
            // retain duplicates across gaps but never within one gap.
            List nodes;
            for(int k:plan)for(int j:gaps[k])if(!mandatory[j]) {
                work.check();
                if(++stored>maxEntries)return fallback();
                nodes.push_back(j);
            }
            if(nodes.empty()){alternatives.clear();break;}
            if(cut.denominator!=2) {
                // Weighted plans replace the FIRST superset in place,
                // including ties. The uniform plan-0 path does not prune.
                List unique=nodes;
                std::sort(unique.begin(),unique.end());
                unique.erase(std::unique(unique.begin(),unique.end()),unique.end());
                std::size_t i=0;
                for(;i<sets.size();++i) {
                    work.check();
                    if(std::includes(sets[i].begin(),sets[i].end(),unique.begin(),unique.end()))break;
                }
                if(i<sets.size()){sets[i]=std::move(unique);alternatives[i]=std::move(nodes);continue;}
                sets.push_back(std::move(unique));
            }
            alternatives.push_back(std::move(nodes));
        }
        if(!alternatives.empty())choices.push_back(std::move(alternatives));
    }
    // All routes see the same mandatory set. Earlier optional choices must
    // not affect a later route's cost, even when their vertices overlap.
    for(const auto& alternatives:choices) {
        const List* best=nullptr;
        std::size_t minimum=0;
        for(const auto& plan:alternatives) {
            std::size_t length=0;
            for(int j:plan){work.check();length+=!mandatory[j];}
            if(!best || length<minimum){best=&plan;minimum=length;}
            if(!minimum)break;
        }
        for(int j:*best)selected[j]=true;
    }
    List memory;
    for(int j=1;j<=n;++j)if(mandatory[j] || selected[j])memory.push_back(j);
    return memory;
}
}
#endif
