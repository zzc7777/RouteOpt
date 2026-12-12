/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of packages/rank1_cuts/separation/src/rank1_cuts_generator.cpp
 * (getHighDimCuts) and common/src/rank1cuts.cpp (generateOptimalMultiplier).
 * Discovery only: the caller deduplicates against existing/small cuts, caps each
 * size group, builds memory and rechecks violations against the signed LP.
 */
#ifndef ROUTEOPT_DVRP_RANK1_CANDIDATES_HPP
#define ROUTEOPT_DVRP_RANK1_CANDIDATES_HPP
#include "lm_src_controller.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace RouteOpt::Rank1Cuts {
namespace HighDimensional {
// Stage-local indices are positive: zero padding is unambiguous and imposes
// no bitset-size restriction on the number of customers in the stage.
using Base = std::array<int,6>;
struct Plan {
    int denominator{}, rhs{};
    std::vector<Base> permutations;
    // A route with no repeated base customer has at most 64 hit patterns.
    std::array<std::vector<unsigned char>,64> coefficients;
};

inline const auto& plans() {
    // The size-six table is for seed scoring ONLY. A six-row seed must lose
    // a row to produce an admissible cut for the application's size-five limit.
    static const auto table=[] {
        std::array<std::array<Plan,7>,7> result;
        auto fill=[&](std::size_t id,MultiplierPlan input) {
            auto& weights=input.multipliers;
            auto& plan=result.at(weights.size()).at(id);
            plan.denominator=input.denominator;
            plan.rhs=std::accumulate(weights.begin(),weights.end(),0)/input.denominator;
            // Keep generatePermutations' iteration order: for equal violations
            // the first permutation wins, including on a swapped base.
            std::unordered_map<int,int> count;
            for(int w:weights)++count[w];
            Base perm{};
            auto generate=[&](auto&& self,std::size_t i)->void {
                if(i==weights.size()){plan.permutations.push_back(perm);return;}
                for(auto& [w,left]:count)if(left) {
                    --left;perm[i]=w;self(self,i+1);++left;
                }
            };
            generate(generate,0);
            for(std::size_t mask=0;mask<(std::size_t(1)<<weights.size());++mask) {
                auto& row=plan.coefficients[mask];
                row.reserve(plan.permutations.size());
                for(const auto& p:plan.permutations) {
                    int sum=0;
                    for(std::size_t i=0;i<weights.size();++i)if(mask&(std::size_t(1)<<i))sum+=p[i];
                    row.push_back(static_cast<unsigned char>(sum/plan.denominator));
                }
            }
        };
        for(int size=3;size<=5;++size) {
            std::size_t id=size==4?5:0; // 4-row (2,1,1,1)/3 is RouteOpt plan 5.
            for(auto& plan:defaultPlans(size))fill(id++,std::move(plan));
        }
        fill(2,{{3,3,2,1,1,1},4});
        fill(3,{{4,4,2,2,1,1},5});
        fill(4,{{3,2,1,1,1,1},5});
        fill(5,{{4,1,1,1,1,1},5});
        fill(6,{{4,2,2,1,1,1},6});
        return result;
    }();
    return table;
}

using Index=std::vector<std::unordered_map<int,int>>;
struct SeedHash {
    std::size_t operator()(const std::vector<int>& seed) const noexcept {
        // Reproduce the upstream routeOptLong hash (MAX_NUM_CUSTOMERS=1002)
        // for seed traversal on the same STL, without imposing its size limit.
        std::bitset<1002> mask;
        std::size_t extra=0;
        for(int j:seed) {
            if(std::size_t(j)<mask.size())mask[j]=true;
            else extra=extra*1009u+j;
        }
        return std::hash<decltype(mask)>{}(mask)^extra;
    }
};
using Seeds=std::unordered_map<std::vector<int>,std::set<int>,SeedHash>;

inline Seeds buildSeeds(int n,const Index& postings,std::size_t routeCount,
                        const std::vector<std::vector<double>>& distances,Cuts::SeparationWork& work) {
    Seeds seeds;
    seeds.reserve(4096);
    if(distances.size()<=std::size_t(n))throw std::invalid_argument("missing Rank-1 customer distances");
    std::vector<int> nearest(n),containsAnchor(routeCount);
    std::vector<std::vector<int>> intersections(routeCount);
    std::vector<std::size_t> touched;
    for(int i=1;i<=n;++i) {
        work.check();
        if(postings[i].empty())continue;
        const auto& row=distances[i];
        if(row.size()<=std::size_t(n))throw std::invalid_argument("incomplete Rank-1 customer distances");
        for(int j=1;j<=n;++j) {
            if((j&255)==0)work.check();
            if(!std::isfinite(row[j]))throw std::invalid_argument("nonfinite Rank-1 customer distance");
            nearest[j-1]=j;
        }
        const auto end=nearest.begin()+std::min(n,16);
        std::partial_sort(nearest.begin(),end,nearest.end(),[&](int a,int b) {
            work.check();
            return row[a]!=row[b]?row[a]<row[b]:a<b;
        });
        // W_i = nearest customers co-occurring with i on a support route.
        // Use mark i instead of clearing a support-size array at each anchor.
        for(const auto& p:postings[i]){work.check();containsAnchor[p.first]=i;}
        std::vector<int> neighbors;
        for(auto it=nearest.begin();it!=end;++it) {
            const int j=*it;
            if(i==j)continue;
            for(const auto& p:postings[j]) {
                work.check();
                if(containsAnchor[p.first]==i){neighbors.push_back(j);break;}
            }
        }
        std::sort(neighbors.begin(),neighbors.end());
        // For each route r not visiting i form C = {i} U (r intersect W_i).
        // A repeated customer enters a seed once, but counts again in scoring.
        touched.clear();
        for(int j:neighbors)for(const auto& p:postings[j]) {
            work.check();
            if(containsAnchor[p.first]==i)continue;
            auto& common=intersections[p.first];
            if(common.empty())touched.push_back(p.first);
            common.push_back(j);
        }
        std::sort(touched.begin(),touched.end(),[&](auto a,auto b){work.check();return a<b;});
        for(auto r:touched) {
            work.check();
            auto& common=intersections[r];
            if(common.size()>=2 && common.size()<=5) {
                common.insert(std::lower_bound(common.begin(),common.end(),i),i);
                auto& outside=seeds[common];
                for(int j:neighbors)if(!std::binary_search(common.begin(),common.end(),j))outside.insert(j);
            }
            common.clear();
        }
    }
    return seeds;
}

struct Query {
    Base customers{};
    int plan{};
    bool operator==(const Query&) const=default;
};
struct QueryHash {
    std::size_t operator()(const Query& q) const noexcept {
        std::size_t h=q.plan;
        for(int j:q.customers)h^=std::size_t(j)+0x9e3779b9u+(h<<6)+(h>>2);
        return h;
    }
};
inline Query query(const std::vector<int>& customers,int id) {
    Query q{{},id};
    std::copy(customers.begin(),customers.end(),q.customers.begin());
    std::sort(q.customers.begin(),q.customers.begin()+customers.size());
    return q;
}
struct Evaluation {double violation;Base weights;};
struct Hit {
    Base counts{};
    unsigned mask{};
    bool repeated{};
};
struct Winner {Query q;double score;};
struct Label {
    std::vector<int> c,outside;
    int id;
    double score;
    char dir;
};
struct Move {
    char kind;
    double score;
    std::size_t removeIndex{}, addIndex{};
};
} // namespace HighDimensional

inline std::vector<Cuts::LmSrcCandidate> generateHighDimensional(
        int n,std::span<const Cuts::CutColumnView> support,
        const std::vector<std::vector<double>>& distances,const Cuts::LmSrcSeparationOptions& o,
        Cuts::SeparationWork& work,Cuts::SeparationStatistics& stats) {
    using namespace HighDimensional;
    work.check();
    Index postings(std::size_t(n)+1);
    // Use the same ordered support as memory construction. Re-sorting an
    // equal-weight group can change local-search ties.
    if(support.empty())return {};
    if(support.size()>std::size_t(std::numeric_limits<int>::max()))
        throw Cuts::SeparationStop{Cuts::SeparationStatus::ResourceLimit};
    for(int r=0;r<static_cast<int>(support.size());++r)for(int i:support[r].customers) {
        work.check();
        if(postings[i].empty())postings[i].reserve(support.size());
        ++postings[i][r];
    }
    const auto seeds=buildSeeds(n,postings,support.size(),distances,work);
    stats.highSeeds+=seeds.size();
    const auto& catalogue=plans();
    // One cache per LP. The first query fixes the permutation for the whole
    // (set, plan) pair. Preserve the order of its customers during scoring.
    std::unordered_map<Query,Evaluation,QueryHash> cache;
    std::vector<double> scores;
    auto evaluate=[&](const std::vector<int>& c,int id) {
        work.check();
        const auto q=query(c,id);
        if(const auto it=cache.find(q);it!=cache.end())return it->second.violation;
        ++stats.highEvaluations;
        const auto& plan=catalogue[c.size()][id];
        std::unordered_map<int,Hit> hits;
        for(std::size_t i=0;i<c.size();++i)for(const auto& [r,count]:postings[c[i]]) {
            work.check();
            auto& hit=hits[r];
            hit.counts[i]=count;
            hit.mask|=1u<<i;
            hit.repeated|=count>1;
        }
        scores.assign(plan.permutations.size(),-plan.rhs);
        for(const auto& [r,hit]:hits) {
            work.check();
            const double x=support[r].weight;
            if(!hit.repeated) {
                if(!(hit.mask&(hit.mask-1)))continue; // single visit: all coefficients zero
                const auto& row=plan.coefficients[hit.mask];
                for(std::size_t k=0;k<scores.size();++k)scores[k]+=x*row[k];
            } else {
                for(std::size_t k=0;k<scores.size();++k) {
                    const auto& perm=plan.permutations[k];
                    std::int64_t count=0;
                    for(std::size_t i=0;i<c.size();++i)count+=std::int64_t(perm[i])*hit.counts[i];
                    scores[k]+=x*static_cast<double>(count/plan.denominator);
                }
            }
        }
        stats.highPermutations+=scores.size();
        const auto winner=std::max_element(scores.begin(),scores.end());
        if(!std::isfinite(*winner))throw std::invalid_argument("nonfinite Rank-1 support violation");
        Evaluation best{*winner,{}};
        const auto& perm=plan.permutations[winner-scores.begin()];
        for(std::size_t i=0;i<c.size();++i) {
            const auto j=std::find(q.customers.begin(),q.customers.end(),c[i])-q.customers.begin();
            best.weights[j]=perm[i];
        }
        cache.emplace(q,best);
        return best.violation;
    };

    // RouteOpt startSeed/operationsControl: the first improving move fixes
    // the search direction. A removal is favored over an equally good addition.
    constexpr double penalty=1e-6;
    std::array<std::vector<Winner>,6> groups;
    std::vector<Label> pending;
    auto search=[&](Label label) {
        auto& [c,outside,id,score,dir]=label;
        for(;;) {
            work.check();
            Move best{'o',score};
            auto trial=c;
            if(dir!='r' && c.size()<5 && catalogue[c.size()+1][id].denominator) {
                trial.push_back(0);
                for(std::size_t j=0;j<outside.size();++j) {
                    trial.back()=outside[j];
                    const double value=evaluate(trial,id)-penalty;
                    if(value>best.score)best={'a',value,0,j};
                }
                trial.pop_back();
            }
            if(dir!='a' && c.size()>3 && catalogue[c.size()-1][id].denominator) {
                for(std::size_t i=0;i<c.size();++i) {
                    trial=c;
                    trial.erase(trial.begin()+i);
                    const double value=evaluate(trial,id)+penalty;
                    if(value>best.score)best={'r',value,i};
                }
                trial=c;
            }
            if(dir!='s' && c.size()<=5) {
                for(std::size_t i=0;i<c.size();++i) {
                    for(std::size_t j=0;j<outside.size();++j) {
                        trial[i]=outside[j];
                        const double value=evaluate(trial,id);
                        if(value>best.score)best={'s',value,i,j};
                    }
                    trial[i]=c[i];
                }
            }
            if(best.kind=='o') {
                if(c.size()<=5)groups[c.size()].push_back({query(c,id),score});
                break;
            }
            ++stats.highMoves;
            if(best.kind=='r')c.erase(c.begin()+best.removeIndex);
            else {
                if(best.kind=='a')c.push_back(outside[best.addIndex]);
                else std::swap(c[best.removeIndex],outside[best.addIndex]);
                // Only the initial swap puts the displaced customer back.
                if(dir || best.kind=='a')outside.erase(outside.begin()+best.addIndex);
            }
            score=best.score;
            if(!dir) {
                dir=best.kind;
                pending.push_back(std::move(label));
                break;
            }
        }
    };
    // Complete startSeed for every plan before advancing any labels. This
    // preserves cache tie decisions and group ordering for equal scores.
    for(int id=0;id<7;++id)for(const auto& [initial,extensions]:seeds) {
        work.check();
        if(!catalogue[initial.size()][id].denominator)continue;
        const double score=evaluate(initial,id);
        if(score<o.violationTolerance)continue;
        search({initial,{extensions.begin(),extensions.end()},id,score,0});
    }
    for(auto& label:pending)search(std::move(label));

    std::vector<Cuts::LmSrcCandidate> result;
    std::set<std::vector<int>> seen;
    for(std::size_t size=3;size<=5;++size) {
        auto& group=groups[size];
        if(group.empty())continue;
        std::sort(group.begin(),group.end(),[&](const Winner& a,const Winner& b){
            work.check();
            return a.score>b.score;
        });
        const double threshold=.1*group.front().score;
        std::set<Base> seenBases;
        std::array<bool,7> seenPlans{};
        for(const auto& winner:group) {
            work.check();
            if(winner.score<threshold)break;
            const auto& q=winner.q;
            // constructCuts' diversity filter is not a test of row equality:
            // after a base has been selected it can only introduce a new plan.
            if(seenBases.contains(q.customers) && seenPlans[q.plan])continue;
            seenBases.insert(q.customers);
            seenPlans[q.plan]=true;
            const auto& evaluation=cache.at(q);
            if(evaluation.violation<=o.violationTolerance)continue;
            const auto& plan=catalogue[size][q.plan];
            const auto& perm=evaluation.weights;
            Cuts::CutDefinition cut;
            cut.family=Cuts::CutFamily::LmSrc;
            cut.customers.assign(q.customers.begin(),q.customers.begin()+size);
            if(!std::all_of(perm.begin(),perm.begin()+size,[](int w){return w==1;}))
                cut.multipliers.assign(perm.begin(),perm.begin()+size);
            cut.denominator=plan.denominator;
            cut.rhs=plan.rhs;
            // Final mathematical identity still includes every customer's weight.
            if(seen.insert(key(cut)).second)result.push_back({std::move(cut),evaluation.violation});
        }
    }
    work.check();
    return result;
}
} // namespace RouteOpt::Rank1Cuts
#endif
