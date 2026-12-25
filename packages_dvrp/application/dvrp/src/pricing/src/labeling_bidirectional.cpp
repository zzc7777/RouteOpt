/* RouteOpt GPL-3.0. DVRP multi-start bidirectional orchestration and edge joins.
 * Unlike a negative-columns-only search, preserve the minimum even when >= 0.
 * Node-memory Rank-1 join carries follow Pecin et al. (2017), section 4.1.2. */
#include "bidirectional_internal.hpp"
#include "safe_arc_filter.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace RouteOpt::Application::DVRP::PricingDetail {
    namespace {
        struct PhysicalKey {
            routeOptLong banned;
            std::vector<int> next,previous;
            std::vector<std::pair<int,int>> forbidden;
            std::vector<std::vector<int>> neighbors;
            std::vector<double> arcDuals;
            double capacityDual{};
            std::optional<double> directionLimit;
            bool operator==(const PhysicalKey&) const = default;
            // Without branch decisions there are no start-specific bans or
            // adjacency rules to compile. Never omit capacity, cut plan or limit.
            PhysicalKey(const RmpDuals& d,const Budget& b,int k)
                :capacityDual(d.capacityDuals.contains(k)?d.capacityDuals.at(k):0.),
                 directionLimit(b.options.startDirectionLimit(k)) {}
            explicit PhysicalKey(const Work& w):banned(w.bannedCustomers),next(w.forcedNext),previous(w.forcedPrevious),
                forbidden(w.forbiddenArcs),neighbors(w.requiredNeighbors),arcDuals(w.branchContributions),
                capacityDual(w.duals.capacityDuals.contains(w.start.startKey)?w.duals.capacityDuals.at(w.start.startKey):0.),
                directionLimit(w.budget.options.startDirectionLimit(w.start.startKey)) {}
        };
        struct RuleKey:PhysicalKey {
            const LmPlan* lm; // Interned by RoundCosts within this call only.
            RuleKey(const RoundCosts& c,const RmpDuals& d,const Budget& b,int k)
                :PhysicalKey(d,b,k),lm(&c.planFor(k)) {}
            explicit RuleKey(const Work& w):PhysicalKey(w),lm(&w.lm) {}
            bool operator==(const RuleKey&) const = default;
        };
        struct Group {
            RuleKey key;
            std::vector<std::size_t> starts;
            double capacity{},earliestStart{};
            std::uint32_t root{};
        };
        struct Joined {std::size_t forward{NO_LABEL},backward{NO_LABEL};double cost{},rc{INF};};
        bool less(const Joined& a,const Joined& b) {
            return std::tie(a.rc,a.forward,a.backward)<std::tie(b.rc,b.forward,b.backward);
        }
        double checked(double v) {
            if(!std::isfinite(v))throw std::runtime_error("nonfinite bidirectional join arithmetic");return v;
        }
        struct JoinCollector {
            Work& w;const BackwardSearch& b;
            Joined best;std::vector<Joined> negative;
            std::map<std::vector<int>,std::size_t> routeIndex;
            std::vector<std::vector<int>> sequences;
            std::size_t worstIndex{};
            double batchThreshold{RC_TOLERANCE};
            void updateWorst() {
                if(negative.empty())return;
                worstIndex=std::size_t(std::max_element(negative.begin(),negative.end(),less)-negative.begin());
                batchThreshold=negative.size()==w.budget.options.maxNegativeRoutesPerStart?negative[worstIndex].rc:RC_TOLERANCE;
            }
            std::vector<int> sequence(const Joined& q) const {
                std::vector<int> path;
                for(auto id=q.forward;w.labels.at(id).vertex!=0;id=w.labels.at(id).predecessor) {
                    w.budget.check();path.push_back(w.data.stage.customers[w.labels[id].vertex-1].id);
                }
                std::reverse(path.begin(),path.end());
                if(q.backward!=NO_LABEL)
                    for(auto id=q.backward;b.labels.at(id).vertex!=w.data.n()+1;id=b.labels.at(id).predecessor) {
                        w.budget.check();path.push_back(w.data.stage.customers[b.labels[id].vertex-1].id);
                    }
                return path;
            }
            void add(Joined q) {
                if(less(q,best))best=q;
                if(q.rc>=RC_TOLERANCE)return;
                if(w.budget.options.routeoptSupply) {
                    // RouteOpt::addPathByRC: collect lightweight tuples, no
                    // predecessor walk/map lookup in the join hot loop.
                    if(q.rc<batchThreshold) {
                        if(negative.size()>=w.budget.options.maxLabels)
                            throw Interrupted{PricingStatus::ResourceLimit,"candidate tuple budget exceeded"};
                        negative.push_back(q);++w.stats.candidateTupleUpdates;
                        if(negative.size()>=w.budget.options.maxNegativeRoutesPerStart)
                            batchThreshold=negative[negative.size()-w.budget.options.maxNegativeRoutesPerStart].rc;
                    }
                    return;
                }
                // RouteOpt cleanNegativeTuple also avoids near-equal rc supply.
                // Keep this diversity policy heuristic-only: distinct EXACT
                // witnesses and its minimum proof must not be merged by price.
                if(w.budget.options.level!=PricingLevel::Exact &&
                    std::any_of(negative.begin(),negative.end(),[&](const auto& r){return std::abs(r.rc-q.rc)<TOLERANCE;})) {
                    ++w.stats.heuristicRcDuplicateCandidates;return;
                }
                const bool full=negative.size()==w.budget.options.maxNegativeRoutesPerStart;
                const auto worst=full?worstIndex:negative.size();
                if(full && !less(q,negative[worst]))return;
                auto path=sequence(q);
                if(const auto found=routeIndex.find(path);found!=routeIndex.end()) {
                    ++w.stats.joinDuplicateCandidates;
                    if(less(q,negative[found->second])){negative[found->second]=q;updateWorst();}
                    return;
                }
                if(full) {
                    routeIndex.erase(sequences[worst]);negative[worst]=q;sequences[worst]=std::move(path);
                } else {negative.push_back(q);sequences.push_back(std::move(path));}
                routeIndex.emplace(sequences[worst],worst);
                updateWorst();
            }
            double cutoff() const {
                ++w.stats.candidateThresholdQueries;
                // Heuristics publish negative columns only (RouteOpt rc_std).
                // EXACT must also certify a positive minimum for every start.
                if(w.budget.options.routeoptSupply && w.budget.options.level!=PricingLevel::Exact)
                    return batchThreshold;
                return std::max(best.rc,batchThreshold);
            }
            PricedRoute recover(const Joined& q) const {
                StageRoute route;route.startKey=w.start.startKey;route.customerSequence=sequence(q);
                return w.validateSequence(std::move(route),q.cost,q.rc);
            }
            void join(const BucketGraph* graph,bool backwardFinished) {
                Timer timer(w.stats.joinSeconds),search(w.stats.searchSeconds);
                // pricing_functors.hpp also offers return paths immediately on
                // backward insertion. Suffix labels are shared across starts, so
                // replay their insertion order once per *actual* source. This
                // includes valid labels later displaced from a bucket. The
                // following f==0 joins are exactly this connection, not a new
                // opportunity to update the supply threshold.
                const bool directSuffix=w.budget.options.routeoptSupply;
                if(directSuffix) {
                    const auto& source=w.labels.front();
                    for(std::size_t id=1;id<b.labels.size();++id) {
                        w.budget.checkDominance();
                        const auto& tail=b.labels[id];
                        const int j=tail.vertex;
                        if(tail.pendingNext!=-1 || !w.arcAllowed(0,j) ||
                           (!w.duals.relaxCapacity && tail.load>w.start.remainingCapacity+TOLERANCE))continue;
                        const double distance=w.sourceDistances[j];
                        const auto& c=w.data.stage.customers[j-1];
                        if(std::max(checked(w.start.startTime+distance),c.readyTime)+c.serviceTime>tail.time)continue;
                        const double bridge=w.costs.arcPrices.empty()?w.weight*distance-w.branchDual(0,j)-w.cutDual(0,j):w.arcPrice(0,j,distance);
                        double rc=checked(source.rc+bridge+tail.rc);
                        const auto limit=cutoff();
                        if(rc>limit)continue;
                        // f==0 is skipped below. The selected start may complete
                        // the first suffix block even with no prefix customer.
                        if(source.lmCount && tail.lmCount &&
                           !w.lm.concatenate(rc,limit,w.workspace,source,b.memory,tail))continue;
                        add({0,id,checked(distance+tail.cost),rc});
                        if(w.budget.options.level!=PricingLevel::Exact && w.budget.options.heuristicEarlySupply &&
                           negative.size()>=w.budget.options.maxNegativeRoutesPerStart)
                            throw HeuristicBatchReady{};
                    }
                }
                // Gather only undominated labels; sorted bounds are round-local.
                const auto bins=graph?graph->lower.size():std::size_t(1);
                // Heuristic backward search may stop inside an SCC. Rebuild a
                // fresh active-label index, never consume unfinished bucket bounds.
                // run_labeling.hpp uses the sorted suffix bins for LIGHT and
                // HEAVY too. In a heuristic they bound *retained* suffixes
                // only. A quota exit can leave a bin unsorted or unsealed.
                const bool bounds=graph && backwardFinished && w.budget.options.bidirectionalBucketBounds &&
                    (w.budget.options.level==PricingLevel::Exact || w.budget.options.routeoptSupply);
                std::vector<std::vector<std::size_t>> byBin;
                if(bounds) {
                    if(b.memory.buckets.size()!=std::size_t(w.data.n())*bins)
                        throw std::runtime_error("completed backward bucket index mismatch");
                    ++w.stats.backwardIndexReuses;
                } else {
                    byBin.resize(std::size_t(w.data.n())*bins);
                    for(std::size_t id=1;id<b.labels.size();++id)if(b.labels[id].active) {
                        w.budget.checkHotLoop();const auto& l=b.labels[id];
                        byBin[(graph?graph->backwardBin(l):0)*w.data.n()+l.vertex-1].push_back(id);
                    }
                    for(auto& ids:byBin)std::sort(ids.begin(),ids.end(),[&](auto a,auto c){
                        w.budget.checkHotLoop();return b.labels[a].rc==b.labels[c].rc?a<c:b.labels[a].rc<b.labels[c].rc;});
                }
                auto price=[&](int i,int j,double distance) {
                    return checked(w.costs.arcPrices.empty()?w.weight*distance-w.branchDual(i,j)-w.cutDual(i,j):
                                   w.arcPrice(i,j,distance));
                };
                auto connection=[&](std::size_t f,int j,double distance=-1.,double bridge=0.,double earliest=0.) {
                    if(f==0 && directSuffix)return;
                    if(!w.labels[f].active)return;
                    const auto& front=w.labels[f];
                    w.budget.checkHotLoop();
                    // Only aligned crossings carry a validated extension from this Work.
                    // The prefix may since have been dominated; recheck activity above.
                    if(distance<0.) {
                        if((front.pendingNext!=-1 && front.pendingNext!=j) || !w.arcAllowed(front.vertex,j))return;
                        const auto departure=w.filteredDeparture(front.vertex,j,front.time);
                        if(!departure)return;
                        const auto& customer=w.data.stage.customers[j-1];
                        distance=w.arc(front.vertex,j);
                        earliest=checked(std::max(checked(*departure+distance),customer.readyTime)+customer.serviceTime);
                        if(earliest>w.data.stage.returnDepot.deadline+TOLERANCE)return;
                        bridge=price(front.vertex,j,distance);
                    }
                        const auto first=graph?graph->firstJoinBin(j,earliest,front.load):0;
                        auto scan=[&](std::size_t bin) {
                            const auto index=bin*w.data.n()+j-1;
                            const auto& ids=bounds?b.memory.buckets[index].labels:byBin[index];
                            for(auto id:ids) {
                                w.budget.checkDominance();++w.stats.joinChecks;const auto& back=b.labels[id];
                                if(!back.active)continue;
                                const double lower=checked(front.rc+bridge+back.rc);
                                // Carries are nonnegative. Keep positive minima, not just negative columns.
                                const double threshold=cutoff();
                                if(lower>threshold){++w.stats.boundSkips;break;}
                                if(earliest>back.time || (!w.duals.relaxCapacity && front.load+back.load>w.start.remainingCapacity+TOLERANCE)
                                    || (back.pendingNext!=-1 && back.pendingNext!=front.vertex)
                                    || (front.visited & back.visited).any()
                                    || (w.data.ng && front.visits+back.visits>std::size_t(w.data.n())))continue;
                                double rc=lower;
                                ++w.stats.feasibleJoins;
                                if(front.lmCount && back.lmCount &&
                                    !w.lm.concatenate(rc,threshold,w.workspace,front,b.memory,back)) {
                                    ++w.stats.boundSkips;continue; // Later labels can have different carries.
                                }
                                add({f,id,checked(front.cost+distance+back.cost),rc});
                                if(w.budget.options.level!=PricingLevel::Exact && w.budget.options.heuristicEarlySupply
                                    && negative.size()>=w.budget.options.maxNegativeRoutesPerStart)
                                    throw HeuristicBatchReady{};
                            }
                        };
                        if(bounds) {
                            // Later bins allow later completion or more residual capacity.
                            // Scan in that order so their cumulative minimum is
                            // a bound on ALL remaining candidate suffixes.
                            for(std::size_t bin=first;bin<bins;++bin) {
                                w.budget.checkHotLoop();++w.stats.joinBucketBoundChecks;
                                const auto& bucket=b.memory.buckets[bin*w.data.n()+j-1];
                                if(bucket.prefixMinimumRc==INF || checked(front.rc+bridge+bucket.prefixMinimumRc)>cutoff()) {
                                    ++w.stats.joinSuffixBoundSkips;++w.stats.boundSkips;break;
                                }
                                if(bucket.minimumRc==INF || checked(front.rc+bridge+bucket.minimumRc)>cutoff()) {
                                    ++w.stats.joinBucketBoundSkips;++w.stats.boundSkips;continue;
                                }
                                scan(bin);
                            }
                        } else {
                            // Preserve the legacy search/candidate order when disabled.
                            for(std::size_t bin=bins;bin>first;){--bin;scan(bin);}
                        }
                };
                if((w.budget.options.frontierJoins && std::isfinite(w.forwardLimit)) || w.collectCapacityCrossings()) {
                    if(w.budget.options.routeoptSupply) {
                        for(const auto& [edge,crossings]:w.crossingsByArc) {
                            const auto [i,j]=edge;
                            const double d=w.arc(i,j),bridge=price(i,j,d);
                            for(const auto& c:crossings)connection(c.parent,j,d,bridge,c.earliest);
                        }
                    } else for(const auto& crossing:w.frontier)connection(crossing.parent,crossing.next);
                } else {
                    // The forward load includes the endpoint i. As in the
                    // capacity-first RouteOpt split, join at i -> j only
                    // after i crosses the frontier. Before that the prefix
                    // can still extend; every prefix may return directly.
                    for(std::size_t f=0;f<w.labels.size();++f) {
                        const auto& a=w.labels[f];
                        if(!a.active || (w.budget.options.frontierJoins && a.load<=w.capacityFrontier))continue;
                        for(int j=1;j<=w.data.n();++j)connection(f,j);
                    }
                }
            }
            StartPricingResult result(std::vector<PricedRoute>& candidates) {
                StartPricingResult r;r.startKey=w.start.startKey;
                if(best.forward==NO_LABEL)return r;
                if(w.budget.options.routeoptSupply && !negative.empty()) {
                    // cleanNegativeTuple sorts solely by raw price, not by
                    // local label IDs. Keep an independently tracked minimum
                    // even when that path did not enter the tuple stream.
                    std::sort(negative.begin(),negative.end(),
                              [](const Joined& a,const Joined& b){return a.rc<b.rc;});
                    if(negative.front().rc==best.rc)best=negative.front();
                }
                r.hasFeasibleRoute=true;r.bestRoute=recover(best);r.minimumReducedCost=r.bestRoute->reducedCost;
                if(*r.minimumReducedCost>=RC_TOLERANCE)return r;
                candidates.push_back(*r.bestRoute);std::set<std::vector<int>> seen{r.bestRoute->route.customerSequence};
                if(w.budget.options.level!=PricingLevel::Exact && best.backward!=NO_LABEL)++w.stats.heuristicJoinedNegativeCandidates;
                // Final use of the tuple stream. cleanNegativeTuple compares
                // the last *kept* price, not all earlier reconstructed paths.
                // Use raw tuple prices throughout this sorted scan: replayed
                // witness sums can round differently across cut positions.
                if(!w.budget.options.routeoptSupply)std::sort(negative.begin(),negative.end(),less);
                double lastPrice=best.rc;
                for(const auto& q:negative) {
                    if(candidates.size()>=w.budget.options.maxNegativeRoutesPerStart)break;
                    if(w.budget.options.routeoptSupply) {
                        if(std::abs(lastPrice-q.rc)<TOLERANCE)continue;
                    } else if(w.budget.options.level!=PricingLevel::Exact &&
                        std::any_of(candidates.begin(),candidates.end(),[&](const auto& r){return std::abs(r.reducedCost-q.rc)<TOLERANCE;}))continue;
                    auto witness=recover(q);
                    if(seen.insert(witness.route.customerSequence).second) {
                        lastPrice=q.rc;
                        if(w.budget.options.level!=PricingLevel::Exact && q.backward!=NO_LABEL)++w.stats.heuristicJoinedNegativeCandidates;
                        candidates.push_back(std::move(witness));
                    }
                }
                std::sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& c){
                    return std::tie(a.reducedCost,a.route.customerSequence)<std::tie(c.reducedCost,c.route.customerSequence);});
                return r;
            }
        };
    }
    void runBidirectional(const PreparedStage& data,const RmpDuals& duals,const RoundCosts& costs,
        const Budget& budget,PricingResult& result,SearchWorkspace& forwardMemory,BidirectionalWorkspace& memory,
        const BucketGraph* forwardGraph,const BucketGraph* backwardGraph,double meeting,double fraction,const SafeArcFilters* filters) {
        std::vector<const StartSpec*> starts{&data.stage.originStart};
        for(const auto& start:data.stage.externalStarts)starts.push_back(&start);
        std::vector<Group> groups;
        for(std::size_t i=0;i<starts.size();++i) {
            budget.check();PricingStatistics ignored;
            RuleKey key(data.context.decisions.empty() && duals.branches.empty()
                ?RuleKey(costs,duals,budget,starts[i]->startKey)
                :RuleKey(Work(data,*starts[i],duals,budget,ignored,nullptr,&costs,false)));
            auto group=groups.end();
            if(budget.options.shareBackwardLabels)
                group=std::find_if(groups.begin(),groups.end(),[&](const auto& g){return g.key==key;});
            if(group==groups.end())groups.push_back({std::move(key),{i},starts[i]->remainingCapacity,starts[i]->startTime});
            else {
                group->starts.push_back(i);group->capacity=std::max(group->capacity,starts[i]->remainingCapacity);
                group->earliestStart=std::min(group->earliestStart,starts[i]->startTime);
            }
        }
        std::vector<StartPricingResult> answers(starts.size());
        std::vector<std::vector<PricedRoute>> candidates(starts.size());
        const bool capacitySplit=budget.options.splitResource==BidirectionalSplitResource::Capacity;
        // Keep the original groups and processing order. Only groups split
        // solely by lm transitions can share a physical expansion trie.
        std::optional<BackwardCache> cache;
        if(budget.options.backwardCacheBytes && budget.options.shareBackwardLabels &&
           backwardGraph && !filters && !capacitySplit && !costs.arcPrices.empty() && !costs.otherPlans.empty()) {
            for(std::size_t i=1;i<groups.size();++i) {
                auto& g=groups[i];
                for(std::size_t j=0;j<i;++j) {
                    budget.checkHotLoop();
                    auto& other=groups[j];
                    if(!duals.relaxCapacity && g.capacity!=other.capacity)continue;
                    if(!(static_cast<const PhysicalKey&>(g.key)==other.key))continue;
                    if(!cache)cache.emplace(budget.options.backwardCacheBytes);
                    if(!other.root) {
                        if(!cache->room(1)) {
                            ++result.statistics.backwardCacheFallbacks;
                            cache->disabled=true;
                            break;
                        }
                        other.root=cache->next++;
                    }
                    g.root=other.root;
                    break;
                }
                if(cache && cache->disabled)break;
            }
        }
        const bool heuristic=budget.options.level!=PricingLevel::Exact;
        // RouteOpt starts the first forward pass before initialising its
        // opposite depot seeds. In DVRP suffixes run first and are shared;
        // take the same snapshot for every start of this pricing call.
        const bool coldSupply=heuristic && budget.options.routeoptSupply &&
            budget.options.frontierJoins && !memory.opposingSeedsReady;
        const bool partitionHeuristic=heuristic && !budget.options.routeoptSupply;
        const bool measure=!heuristic && budget.options.routeoptSupply && budget.options.balanceBidirectional;
        memory.liveForward=memory.liveBackward=0;
        // exact.hpp::updateDominanceStatics counts surviving customer labels,
        // not the immutable predecessor pool (which also holds displaced labels).
        auto live=[](const SearchWorkspace& workspace,const BucketGraph* graph) {
            std::size_t count=0;
            if(graph)for(const auto& bin:workspace.buckets)count+=bin.labels.size();
            else for(const auto& list:workspace.vertexLabels)count+=list.size();
            return count;
        };
        auto elapsed=[&] {return std::chrono::duration<double>(Clock::now()-budget.began).count();};
        for(std::size_t gi=0;gi<groups.size();++gi) {
            const auto& group=groups[gi];
            forwardMemory.clearLabels();
            budget.check();const double groupBegan=elapsed();
            if(heuristic && groupBegan>=budget.options.heuristicTimeLimitSeconds) {
                ++result.statistics.heuristicBackwardSoftStops;break;
            }
            const double groupDeadline=heuristic?groupBegan+
                (budget.options.heuristicTimeLimitSeconds-groupBegan)/double(groups.size()-gi):INF;
            Budget backwardBudget{budget.began,budget.options};
            if(partitionHeuristic) {
                backwardBudget.softDeadlineSeconds=groupBegan+(groupDeadline-groupBegan)/3.;
                backwardBudget.softLabelLimit=budget.options.heuristicMaxLabels
                    ?std::max(std::size_t(1),budget.options.heuristicMaxLabels/3):0;
            }
            const bool trial=budget.options.cutDirectionSeconds || group.key.directionLimit;
            const Budget& backwardScope=(heuristic || trial)?backwardBudget:budget;
            Work rules(data,*starts[group.starts.front()],duals,backwardScope,result.statistics,nullptr,&costs,false);
            // For each start, a prefix crossing rho*R leaves at most (1-rho)*R
            // for its suffix. The shared group's maximum R is a safe superset.
            const double suffixCapacity=capacitySplit?checked((1-fraction)*group.capacity):group.capacity;
            // Never certify against a representative source or the split suffix
            // capacity: either could exclude continuations of another start.
            const bool certifiedVisits=resourceCertifiesVisitLimit(data,group.capacity,group.earliestStart,budget,duals.relaxCapacity);
            if(certifiedVisits)++result.statistics.certifiedVisitBackwardGroups;
            ++result.statistics.backwardGroups;result.statistics.backwardReuseStarts+=group.starts.size()-1;
            std::optional<BackwardSearch> backwardStorage;
            bool backwardFinished=false;
            try {
                backwardStorage.emplace(rules,memory.backward,suffixCapacity,capacitySplit?-INF:meeting,certifiedVisits);
                backwardStorage->seedCapacity=group.capacity;
                // A shared suffix trial belongs to the representative only. A
                // retry changing its memory must regroup before any labels run.
                if(trial)backwardBudget.beginCutDirection(elapsed(),result.statistics.backwardSeconds,rules.start.startKey);
                auto* table=cache && !cache->disabled && group.root?&*cache:nullptr;
                if(table)backwardStorage->labels.front().physicalSuffix=group.root;
                backwardStorage->run(backwardGraph,table);
                backwardFinished=true;
                if(budget.options.routeoptSupply)memory.opposingSeedsReady=true;
            }catch(const HeuristicQuotaReached&) {
                if(!heuristic)throw;
                ++result.statistics.heuristicBackwardSoftStops;
                if(backwardStorage)++result.statistics.heuristicPartialBackwardGroups;
            }
            if(!backwardStorage)continue;
            auto& backward=*backwardStorage;
            if(measure)memory.liveBackward+=live(memory.backward,backwardGraph);
            for(std::size_t si=0;si<group.starts.size();++si) {
                const auto at=group.starts[si];budget.check();
                const double startBegan=elapsed();
                const double startDeadline=heuristic?startBegan+
                    std::max(0.,groupDeadline-startBegan)/double(group.starts.size()-si):INF;
                Budget forwardBudget{budget.began,budget.options};
                if(partitionHeuristic) {
                    forwardBudget.softDeadlineSeconds=startBegan+(startDeadline-startBegan)*2./3.;
                    // Backward records (including dead predecessors) and this
                    // start's forward records use ONE soft label allocation.
                    forwardBudget.softLabelLimit=budget.options.heuristicMaxLabels;
                    if(backward.labels.size()>=forwardBudget.heuristicLabelLimit()) {
                        ++result.statistics.heuristicForwardSoftStops;continue;
                    }
                }
                const Budget& forwardScope=(heuristic || trial)?forwardBudget:budget;
                std::optional<Work> forwardStorage;
                try {forwardStorage.emplace(data,*starts[at],duals,forwardScope,result.statistics,&forwardMemory,&costs);}
                catch(const HeuristicQuotaReached&) {
                    if(!heuristic)throw;
                    ++result.statistics.heuristicForwardSoftStops;continue;
                }
                auto& w=*forwardStorage;
                w.deferExtendedReturns=coldSupply && backwardFinished;
                const bool reuseFrontier=budget.options.routeoptSupply && budget.options.frontierJoins;
                if(reuseFrontier) {
                    // RouteOpt clears concatenate_labels_in_forward_cg without
                    // destroying its buckets. Reproduce the next traversal
                    // order without retaining that map's predecessor indices.
                    auto prior=memory.frontierSlots.find(w.start.startKey);
                    if(prior!=memory.frontierSlots.end()&&prior->second>w.crossingsByArc.bucket_count())
                        w.crossingsByArc.rehash(prior->second);
                }
                w.safeFilter=filters?filters->find(w.start.startKey):nullptr;w.filterGraph=forwardGraph;
                if(w.safeFilter && !w.safeFilter->removed)w.safeFilter=nullptr;
                if(capacitySplit){w.capacityFrontier=checked(fraction*w.start.remainingCapacity);++result.statistics.capacitySplitStarts;}
                else w.forwardLimit=meeting;
                w.otherRetainedLabels=backward.labels.size();
                result.statistics.peakRetainedLabels=std::max(result.statistics.peakRetainedLabels,w.labels.size()+w.otherRetainedLabels);
                bool batchReady=false;
                if(trial)forwardBudget.beginCutDirection(elapsed(),result.statistics.forwardSeconds,w.start.startKey);
                try {Timer timer(result.statistics.forwardSeconds);
                     if(forwardGraph)runBucket(w,*forwardGraph);else runPlain(w);}
                catch(const HeuristicQuotaReached&) {
                    if(!heuristic)throw;
                    ++result.statistics.heuristicForwardSoftStops;
                }catch(const HeuristicBatchReady&) {
                    if(!heuristic)throw;
                    ++result.statistics.heuristicBatchStops;batchReady=true;
                }
                if(reuseFrontier)memory.frontierSlots[w.start.startKey]=w.crossingsByArc.bucket_count();
                result.statistics.forwardLabels+=w.labels.size();
                if(measure)memory.liveForward+=live(forwardMemory,forwardGraph);
                // A partial forward/backward search still owns valid paths.
                // Reserve the remaining start allowance for fresh-index joins.
                if(heuristic){forwardBudget.softDeadlineSeconds=startDeadline;forwardBudget.comparisonsUntilCheck=0;}
                JoinCollector collected{w,backward};
                if(budget.options.routeoptSupply && budget.options.maxNegativeRoutesPerStart>1) {
                    // Forward completions already passed addPathByRC. Continue
                    // that tuple stream; the independent minimum is not a new
                    // arrival, and must not move the threshold a second time.
                    if(w.bestLabel!=NO_LABEL)collected.best={w.bestLabel,NO_LABEL,w.bestCost,w.bestRc};
                    collected.negative.reserve(w.negativeLabels.size());
                    for(const auto& q:w.negativeLabels)collected.negative.push_back({q.id,NO_LABEL,q.cost,q.rc});
                    collected.batchThreshold=w.negativeThreshold;
                } else {
                    if(w.bestLabel!=NO_LABEL)collected.add({w.bestLabel,NO_LABEL,w.bestCost,w.bestRc});
                    for(const auto& q:w.negativeLabels)collected.add({q.id,NO_LABEL,q.cost,q.rc});
                }
                if(!batchReady)try {collected.join(backwardGraph,backwardFinished);}
                catch(const HeuristicQuotaReached&) {
                    if(!heuristic)throw;
                    ++result.statistics.heuristicJoinSoftStops;
                }catch(const HeuristicBatchReady&) {
                    if(!heuristic)throw;
                    ++result.statistics.heuristicBatchStops;
                }
                answers[at]=collected.result(candidates[at]);
            }
            // There is only one group for an eligible handoff. Any other
            // backward run must initialize its own records as before.
            if(!ClosedHalves::eligible(data,duals,budget.options))memory.backward.clearLabels();
        }
        if(!heuristic)result.starts=std::move(answers);
        for(auto& batch:candidates)for(auto& candidate:batch)result.candidates.push_back(std::move(candidate));
    }
}
