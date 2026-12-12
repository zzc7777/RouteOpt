/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Adapted from packages/rank1_cuts/separation/src/helper_rank1_arc_based_memory.cpp.
 * The caller supplies updateInfo's sorted, filtered support. Only local customer
 * visits participate; no Eigen matrix, route split, solver or start identity.
 */
#ifndef ROUTEOPT_DVRP_RANK1_ARC_MEMORY_HPP
#define ROUTEOPT_DVRP_RANK1_ARC_MEMORY_HPP

#include "lm_src_controller.hpp"
#include <algorithm>
#include <bitset>
#include <map>
#include <numeric>
#include <optional>
#include <set>

namespace RouteOpt::Rank1Cuts {
namespace ArcMemoryDetail {
using Arc=std::pair<int,int>;
using ArcSet=std::set<Arc>;
using Alternatives=std::vector<ArcSet>;
using SegmentMask=std::bitset<16>;
using ArcMask=std::bitset<128>;
constexpr std::size_t maxLabels=1024;

// The last label replaces a discarded superset, as in both original DPs.
// Preserve this ordering because the first minimum wins on ties.
template<class Mask>
inline void insertMinimal(std::vector<Mask>& bin,const Mask& candidate,Cuts::SeparationWork& work) {
    for(std::size_t i=0;i<bin.size();) {
        work.check();
        const auto shared=bin[i]&candidate;
        if(shared==bin[i])return;
        if(shared==candidate) {
            bin[i]=bin.back();
            bin.pop_back();
        } else ++i;
    }
    bin.push_back(candidate);
}

// findLeastPlans2MakeCoeffRight. Bit i connects visits i and i+1 to C.
// A contiguous segment continues the previous residue; a gap resets it.
inline std::vector<SegmentMask> segmentPlans(const std::vector<int>& weights,int denominator,
                                              Cuts::SeparationWork& work) {
    const int target=std::accumulate(weights.begin(),weights.end(),0)/denominator;
    using Bin=std::vector<SegmentMask>;
    std::vector<std::vector<Bin>> states(target+1,std::vector<Bin>(denominator));
    for(std::size_t i=0;i+1<weights.size();++i) {
        work.check();
        const int sum=weights[i]+weights[i+1];
        // Unlike an extension, an initial two-visit plan keeps its remainder
        // even when it already achieves the target.
        states[sum/denominator][sum%denominator].emplace_back().set(i);
    }
    for(int coeff=0;coeff<target;++coeff)for(int residue=0;residue<denominator;++residue) {
        const auto& bin=states[coeff][residue];
        for(auto mask:bin) {
            std::size_t end=weights.size()-2;
            while(!mask.test(end))--end;
            for(std::size_t k=end+1;k+1<weights.size();++k) {
                work.check();
                const int sum=(k==end+1?residue:weights[k])+weights[k+1];
                const int next=coeff+sum/denominator;
                const int remainder=next==target?0:sum%denominator;
                if(next==coeff && remainder==residue)continue;
                auto extended=mask;
                extended.set(k);
                insertMinimal(states.at(next)[remainder],extended,work);
            }
        }
    }
    std::vector<SegmentMask> plans;
    for(const auto& bin:states[target])for(auto mask:bin){work.check();plans.push_back(mask);}
    return plans;
}

// reduceArcs uses pairwise erase (not swap/pop), preserving the order of the
// retained plans. The 128-arc limit applies AFTER stripping mandatory arcs
// but BEFORE discarding redundant plans.
inline bool reduce(std::vector<Alternatives>& rows,ArcSet& required,Cuts::SeparationWork& work) {
    for(;;) {
        work.check();
        const auto previous=required.size();
        for(const auto& row:rows)for(const auto& e:row.front()) {
            work.check();
            if(std::all_of(row.begin()+1,row.end(),[&](const auto& plan){
                work.check();return plan.contains(e);
            }))required.insert(e);
        }
        for(auto it=rows.begin();it!=rows.end();) {
            bool satisfied=false;
            for(auto& plan:*it) {
                for(auto p=plan.begin();p!=plan.end();) {
                    work.check();
                    if(required.contains(*p))p=plan.erase(p);else ++p;
                }
                if(plan.empty()){satisfied=true;break;}
            }
            if(satisfied)it=rows.erase(it);else ++it;
        }
        std::map<Arc,std::size_t> bits;
        for(auto& row:rows) {
            std::vector<ArcMask> masks(row.size());
            for(std::size_t j=0;j<row.size();++j)for(const auto& e:row[j]) {
                work.check();
                const auto pos=bits.try_emplace(e,bits.size()).first->second;
                if(pos>=ArcMask{}.size())return false;
                masks[j].set(pos);
            }
            for(std::size_t i=0;i<row.size();) {
                bool removed=false;
                for(std::size_t j=i+1;j<row.size();) {
                    work.check();
                    const auto shared=masks[i]&masks[j];
                    if(shared==masks[i]) {
                        masks.erase(masks.begin()+j);
                        row.erase(row.begin()+j);
                    } else if(shared==masks[j]) {
                        masks.erase(masks.begin()+i);
                        row.erase(row.begin()+i);
                        removed=true;
                        break;
                    } else ++j;
                }
                if(!removed)++i;
            }
        }
        for(auto it=rows.begin();it!=rows.end();) {
            work.check();
            if(it->size()!=1){++it;continue;}
            required.insert(it->front().begin(),it->front().end());
            it=rows.erase(it);
        }
        if(previous==required.size())return true;
    }
}

// getLeastMemory: minimize the union of one directed plan per support route.
// Retaining the current and next frontier suffices; masks are their own witness.
inline bool choose(const std::vector<Alternatives>& rows,ArcSet& required,Cuts::SeparationWork& work) {
    if(rows.empty())return true;
    std::map<Arc,std::size_t> bits;
    std::vector<ArcMask> frontier;
    for(const auto& row:rows) {
        work.check();
        std::vector<ArcMask> plans(row.size());
        for(std::size_t j=0;j<row.size();++j)for(const auto& e:row[j]) {
            work.check();
            const auto pos=bits.try_emplace(e,bits.size()).first->second;
            if(pos>=ArcMask{}.size())return false;
            plans[j].set(pos);
        }
        if(frontier.empty()){frontier=std::move(plans);continue;}
        std::vector<ArcMask> next;
        for(const auto& prefix:frontier)for(const auto& plan:plans) {
            work.check();
            insertMinimal(next,prefix|plan,work);
            if(next.size()>maxLabels)return false;
        }
        frontier.swap(next);
    }
    const auto best=std::min_element(frontier.begin(),frontier.end(),[&](const auto& a,const auto& b){
        work.check();return a.count()<b.count();
    });
    for(const auto& [e,i]:bits){work.check();if(best->test(i))required.insert(e);}
    return true;
}
} // namespace ArcMemoryDetail

// A local search limit rejects just this candidate. Deadline/work cancellation
// throws SeparationStop, so neither partial memory nor an unverified cut leaks.
inline std::optional<std::vector<std::pair<int,int>>> alignedArcMemory(
        const Cuts::CutDefinition& cut,const std::vector<std::pair<int,int>>& old,
        std::span<const Cuts::CutColumnView> support,Cuts::SeparationWork& work) {
    using namespace ArcMemoryDetail;
    work.check();
    ArcSet required;
    for(const auto& [a,b]:old) {
        work.check();
        required.emplace(a,b);
        required.emplace(b,a);
    }
    std::vector<Alternatives> rows;
    std::map<std::vector<int>,std::vector<SegmentMask>> cache;
    for(const auto& column:support) {
        work.check();
        const auto seq=column.customers;
        std::vector<int> weights;
        std::vector<std::size_t> positions;
        for(std::size_t p=0;p<seq.size();++p) {
            work.check();
            const int w=multiplier(cut,seq[p]);
            if(!w)continue;
            weights.push_back(w);
            positions.push_back(p);
            // Reject on the source's segment limit, rather than silently
            // omitting a positive-coefficient ng route from the joint search.
            if(weights.size()>=SegmentMask{}.size())return std::nullopt;
        }
        if(std::accumulate(weights.begin(),weights.end(),0)<cut.denominator)continue;
        auto [it,inserted]=cache.try_emplace(weights);
        if(inserted)it->second=segmentPlans(weights,cut.denominator,work);
        if(it->second.empty())return std::nullopt;
        auto& row=rows.emplace_back();
        for(auto mask:it->second) {
            work.check();
            auto& plan=row.emplace_back();
            // getVertexStates forces forward_pos_used=-1 for edge memory.
            // Record only the complete directed intervals between base hits.
            for(std::size_t j=0;j+1<positions.size();++j)if(mask.test(j))
                for(std::size_t p=positions[j];p<positions[j+1];++p) {
                    work.check();
                    plan.emplace(seq[p],seq[p+1]);
                }
        }
    }
    if(!reduce(rows,required,work) || !choose(rows,required,work))return std::nullopt;
    ArcSet canonical;
    for(const auto& [a,b]:required) {
        work.check();
        canonical.emplace(std::min(a,b),std::max(a,b));
    }
    work.check();
    return std::vector<Arc>(canonical.begin(),canonical.end());
}

} // namespace RouteOpt::Rank1Cuts
#endif
