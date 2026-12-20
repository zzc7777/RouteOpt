/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Resource propagation, exact dominance and predecessor recovery adapted from
 * pricing_functors.hpp, dominance.hpp, write_columns_from_pricing.hpp.
 * DVRP: start-specific resources, independent sink, optional ng/RCC/lm-SRC, stable indices.
 * Stage validation mirrors the independent production RMP boundary. */
#include "pricing_internal.hpp"
#include "bidirectional_internal.hpp"
#include "safe_arc_filter.hpp"
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include <iterator>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace RouteOpt::Application::DVRP {
    using namespace PricingDetail;
    // RouteOpt exact.hpp::adjustResourceMeetPointInPricing. The factor is
    // relative to the CURRENT split and decays only on direction changes.
    void BidirectionalWorkspace::adjustMeeting(double fraction,bool reuse) {
        if(!reuse){adjustment=.2;lastDirection=0;}
        const double f=double(liveForward),b=double(liveBackward);
        if(std::abs(f-b)>.2*std::min(f,b)) {
            const int step=f>b?-1:1;
            if(lastDirection==-step)adjustment*=.5;
            lastDirection=step;
            fraction*=1+step*adjustment;
        }
        balancedFraction=std::clamp(fraction,0.,1.);
    }
    PricingDirection effectivePricingDirection(RmpPhase phase,const PricingOptions& options) {
        return options.level==PricingLevel::Exact ||
            (phase==RmpPhase::Cost && options.bidirectionalHeuristics)
            ?options.direction:PricingDirection::Forward;
    }
    void accumulatePricingStatistics(PricingStatistics& a,const PricingStatistics& b) {
        auto add=[](std::size_t& x,std::size_t y) {
            if(y>std::numeric_limits<std::size_t>::max()-x)throw std::overflow_error("pricing statistics overflow");x+=y;
        };
#define DVRP_ADD_PRICING(name) add(a.name,b.name)
        DVRP_ADD_PRICING(generatedLabels);DVRP_ADD_PRICING(extendedLabels);DVRP_ADD_PRICING(dominanceChecks);DVRP_ADD_PRICING(boundSkips);
        a.peakRetainedLabels=std::max(a.peakRetainedLabels,b.peakRetainedLabels);
        DVRP_ADD_PRICING(bucketNodes);DVRP_ADD_PRICING(bucketArcs);DVRP_ADD_PRICING(dependencyArcs);
        DVRP_ADD_PRICING(sccPasses);DVRP_ADD_PRICING(crossBinExtensions);DVRP_ADD_PRICING(crossBinDominated);
        DVRP_ADD_PRICING(graphBuilds);DVRP_ADD_PRICING(graphCacheHits);DVRP_ADD_PRICING(heuristicBatchStops);
        DVRP_ADD_PRICING(heuristicBackwardSoftStops);DVRP_ADD_PRICING(heuristicForwardSoftStops);DVRP_ADD_PRICING(heuristicJoinSoftStops);
        DVRP_ADD_PRICING(heuristicPartialBackwardGroups);DVRP_ADD_PRICING(heuristicJoinedNegativeCandidates);
        DVRP_ADD_PRICING(forwardLabels);DVRP_ADD_PRICING(backwardLabels);DVRP_ADD_PRICING(backwardGroups);DVRP_ADD_PRICING(backwardReuseStarts);
        DVRP_ADD_PRICING(joinChecks);DVRP_ADD_PRICING(feasibleJoins);
        DVRP_ADD_PRICING(frontierConnections);DVRP_ADD_PRICING(candidateThresholdQueries);DVRP_ADD_PRICING(candidateTupleUpdates);
        DVRP_ADD_PRICING(joinDuplicateCandidates);
        DVRP_ADD_PRICING(heuristicRcDuplicateCandidates);
        DVRP_ADD_PRICING(joinBucketBoundChecks);DVRP_ADD_PRICING(joinBucketBoundSkips);
        DVRP_ADD_PRICING(joinSuffixBoundSkips);DVRP_ADD_PRICING(backwardIndexReuses);
        DVRP_ADD_PRICING(backwardCacheHits);DVRP_ADD_PRICING(backwardCacheSkippedArcs);DVRP_ADD_PRICING(backwardCacheFallbacks);
        DVRP_ADD_PRICING(capacitySplitStarts);DVRP_ADD_PRICING(capacityFrontierStops);
        DVRP_ADD_PRICING(certifiedVisitStarts);DVRP_ADD_PRICING(certifiedVisitBackwardGroups);
        DVRP_ADD_PRICING(visitComparisonsSkipped);DVRP_ADD_PRICING(forwardReverseVisitDominations);
        DVRP_ADD_PRICING(backwardReverseVisitDominations);
        DVRP_ADD_PRICING(safeArcBuilds);DVRP_ADD_PRICING(safeArcWork);DVRP_ADD_PRICING(safeArcsRemoved);DVRP_ADD_PRICING(safeArcJumps);
        DVRP_ADD_PRICING(safeArcFallbacks);DVRP_ADD_PRICING(safeArcCertificates);DVRP_ADD_PRICING(safeArcSoftStops);
#undef DVRP_ADD_PRICING
        a.graphBuildSeconds+=b.graphBuildSeconds;a.searchSeconds+=b.searchSeconds;
        a.forwardSeconds+=b.forwardSeconds;a.backwardSeconds+=b.backwardSeconds;a.joinSeconds+=b.joinSeconds;
        a.safeArcSeconds+=b.safeArcSeconds;a.meetingPoint=b.meetingPoint;
    }
    struct DVRP_PricingController::Impl {
        PreparedStage data;
        SearchWorkspace workspace;
        std::optional<BucketGraph> graph;
        std::size_t graphBucketCount{};
        BidirectionalWorkspace bidirectional;
        std::optional<RmpDuals> donor;
        double donorSplit{};
        Impl(std::shared_ptr<const StageData> s,const BranchContext& c):data(std::move(s),c){}
    };
    bool PricingDetail::ClosedHalves::take(DVRP_PricingController& price,const PreparedStage& stage,
                                           const RmpDuals& d,std::size_t cap,SearchWorkspace& front,
                                           SearchWorkspace& back,double& split) {
        auto& state=*price.impl_;
        auto loan=std::exchange(state.donor,std::nullopt);
        if(!loan || state.data.shared!=stage.shared || state.data.ng!=stage.ng ||
           state.data.cuts!=stage.cuts || state.data.context!=stage.context)return false;
        const auto& old=*loan;
        if(old.stageId!=d.stageId || old.modelRevision!=d.modelRevision || old.stamp!=d.stamp ||
           old.phase!=d.phase || old.heuristicOnly!=d.heuristicOnly || old.context!=d.context ||
           old.ng!=d.ng || old.cuts!=d.cuts || old.relaxCapacity!=d.relaxCapacity ||
           old.customers!=d.customers || old.externalStarts!=d.externalStarts ||
           old.capacityDuals!=d.capacityDuals || old.branches!=d.branches || old.cutDuals!=d.cutDuals)return false;
        auto& a=state.workspace;auto& b=state.bidirectional.backward;
        if(a.labels.empty() || b.labels.empty() || a.labels.size()>cap ||
           b.labels.size()>cap-a.labels.size())return false;
        auto transfer=[](SearchWorkspace& lhs,SearchWorkspace& rhs) {
            lhs.labels.swap(rhs.labels);lhs.lmStates.swap(rhs.lmStates);lhs.lmActive.swap(rhs.lmActive);
        };
        transfer(front,a);transfer(back,b);split=state.donorSplit;
        return true;
    }
    void PricingDetail::ReplayAccess::restoreSlots(DVRP_PricingController& controller,
                                                    std::map<int,std::size_t> slots) {
        auto& state=*controller.impl_;
        const auto dim=state.data.stage.customers.size()+1;
        const auto limit=std::max<std::size_t>(16,8*dim*dim);
        for(const auto& [key,n]:slots) {
            if(!state.data.shared->sourceDistances.count(key)||!n||n>limit)
                throw std::invalid_argument("invalid replay frontier slots");
        }
        state.bidirectional.frontierSlots=std::move(slots);
    }
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s):DVRP_PricingController(s,BranchContext{}){}
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s,const BranchContext& c)
        :DVRP_PricingController(std::make_shared<const StageData>(s),c){}
    DVRP_PricingController::DVRP_PricingController(std::shared_ptr<const StageData> s,const BranchContext& c)
        :impl_(std::make_unique<Impl>(std::move(s),c)){}
    void DVRP_PricingController::bindNg(std::shared_ptr<const NgState> state) {
        impl_->donor.reset();
        if(state)validateNgState(*state,*impl_->data.shared);
        impl_->data.ng=std::move(state);
    }
    void DVRP_PricingController::bindCuts(std::shared_ptr<const CutState> state) {
        impl_->donor.reset();
        if(state)validateCutState(*state,*impl_->data.shared);
        impl_->data.cuts=std::move(state);
    }
    void DVRP_PricingController::bindContext(const BranchContext& c) {
        impl_->donor.reset();
        impl_->data.context=normalizeBranches(impl_->data.stage,c);
    }
    void DVRP_PricingController::copyProbeTraversal(const DVRP_PricingController& parent) {
        impl_->donor.reset();
        if(this==&parent || impl_->data.shared!=parent.impl_->data.shared)
            throw std::invalid_argument("branch probe requires another controller for the same stage");
        const auto& current=parent.impl_->bidirectional;
        auto& probe=impl_->bidirectional;
        probe.frontierSlots=current.frontierSlots;
        probe.opposingSeedsReady=current.opposingSeedsReady;
        probe.hasBalance=current.hasBalance;
        probe.balancedFraction=current.balancedFraction;
        probe.configuredFraction=current.configuredFraction;
        probe.configuredSplitResource=current.configuredSplitResource;
        probe.alignedBalance=current.alignedBalance;
        probe.adjustment=current.adjustment;
        probe.lastDirection=current.lastDirection;
    }
    DVRP_PricingController::~DVRP_PricingController()=default;
    PricingResult DVRP_PricingController::price(const RmpDuals& d,const PricingOptions& o) const {
        impl_->donor.reset();
        const auto began=Clock::now();
        PricingResult r;r.stageId=impl_->data.stage.stageId;r.modelRevision=d.modelRevision;r.phase=d.phase;r.backend=o.backend;
        r.context=impl_->data.context;r.level=o.level;r.stamp=d.stamp;r.cuts=impl_->data.cuts;
        r.direction=effectivePricingDirection(d.phase,o);
        r.heuristicOnly=d.heuristicOnly;
        try {
            auto require=[](bool ok,const char* why){if(!ok)throw std::invalid_argument(why);};
            require(!d.heuristicOnly || (o.level!=PricingLevel::Exact && d.phase==RmpPhase::Cost),
                    "search-only duals cannot supply exact or Phase-I pricing");
            require(o.backend==PricingBackend::PlainLabeling || o.backend==PricingBackend::BucketGraph,"unknown pricing backend");
            require(o.direction==PricingDirection::Forward || o.direction==PricingDirection::Bidirectional,"unknown pricing direction");
            require(o.splitResource==BidirectionalSplitResource::Time || o.splitResource==BidirectionalSplitResource::Capacity,"unknown bidirectional split resource");
            require(!o.bidirectionalHeuristics ||
                (o.direction==PricingDirection::Bidirectional && impl_->data.context.strategy!=BranchStrategy::RyanFoster),
                "bidirectional heuristics require bidirectional pricing without RF");
            if(o.direction==PricingDirection::Bidirectional) {
                require(impl_->data.context.strategy!=BranchStrategy::RyanFoster,"RF + bidirectional pricing is not supported");
                require(std::isfinite(o.meetingFraction)&&o.meetingFraction>=0&&o.meetingFraction<=1,"invalid bidirectional meeting fraction");
            }
            require(std::isfinite(o.timeLimitSeconds) && o.timeLimitSeconds>=0,"invalid time limit");
            require(!o.cutDirectionSeconds || (std::isfinite(*o.cutDirectionSeconds) && *o.cutDirectionSeconds>=0 &&
                o.level==PricingLevel::Exact && o.direction==PricingDirection::Bidirectional &&
                o.backend==PricingBackend::BucketGraph),"invalid directional cut trial");
            if(!o.cutDirectionByStart.empty()) {
                require(!o.cutDirectionSeconds && o.level==PricingLevel::Exact &&
                        r.direction==PricingDirection::Bidirectional && o.backend==PricingBackend::BucketGraph,
                        "invalid per-start cut trial");
                for(const auto& [key,seconds]:o.cutDirectionByStart)
                    require(impl_->data.shared->sourceDistances.contains(key) && std::isfinite(seconds) && seconds>=0,
                            "invalid cut trial key or duration");
            }
            require(o.backend!=PricingBackend::BucketGraph || o.bucketCount>0,"bucketCount must be positive");
            require(o.maxNegativeRoutesPerStart>0,"negative route batch size must be positive");
            require(!o.incumbentRouteCost || (std::isfinite(*o.incumbentRouteCost)&&*o.incumbentRouteCost>=0),"invalid arc-filter upper bound");
            require(o.level==PricingLevel::Exact || o.level==PricingLevel::Light || o.level==PricingLevel::Heavy,"unknown pricing level");
            if(o.level!=PricingLevel::Exact)
                require(std::isfinite(o.heuristicTimeLimitSeconds)&&o.heuristicTimeLimitSeconds>=0,"invalid heuristic time quota");
            require(d.phase==RmpPhase::Feasibility || d.phase==RmpPhase::Cost,"invalid RMP phase");
            require(!d.relaxCapacity || (!o.safeArcs.enabled && o.splitResource==BidirectionalSplitResource::Time &&
                impl_->data.context.strategy!=BranchStrategy::RyanFoster),"capacity relaxation requires Time pricing without RF/safe-arcs");
            const auto& data=impl_->data;const auto& s=data.stage;
            require(d.stageId==s.stageId,"dual stage mismatch");
            validateCutDuals(data.cuts,d);
            require(!data.cuts || data.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            require(data.ng==d.ng && d.stamp.ngRevision==(data.ng?data.ng->revision:0),"dual ng domain mismatch");
            if(data.ng) {
                const auto rows=ngBranchRows(data.context);
                require(rows.size()==d.branches.size(),"branch dual count mismatch");
                for(const auto& a:rows)require(d.branches.contains(a)&&std::isfinite(d.branches.at(a)),"missing branch dual");
            } else require(d.branches.empty(),"branch dual without ng mode");
            require(d.context==data.context,"dual node/branch context mismatch");
            require(d.customers.size()==s.customers.size() && d.externalStarts.size()==s.externalStarts.size(),"dual key count mismatch");
            for(const auto& c:s.customers)require(d.customers.contains(c.id)&&std::isfinite(d.customers.at(c.id)),"missing/nonfinite customer dual");
            for(const auto& k:s.externalStarts)require(d.externalStarts.contains(k.startKey)&&std::isfinite(d.externalStarts.at(k.startKey)),"missing/nonfinite external dual");
            require(d.capacityDuals.size()==(d.relaxCapacity?s.externalStarts.size():0),"capacity dual domain mismatch");
            for(const auto& k:s.externalStarts)if(d.relaxCapacity)
                require(d.capacityDuals.contains(k.startKey)&&std::isfinite(d.capacityDuals.at(k.startKey))&&d.capacityDuals.at(k.startKey)<=0,"invalid external capacity dual");
            Budget budget{began,o};budget.check();
            const RoundCosts costs(data,d,budget);
            std::optional<SafeArcFilters> filters;
            bool filterAttempted=false;
            auto prepareFilter=[&](const BucketGraph& graph) {
                if(filterAttempted || !o.safeArcs.enabled || o.level!=PricingLevel::Exact || d.phase!=RmpPhase::Cost
                    || !o.incumbentRouteCost || data.context.strategy==BranchStrategy::RyanFoster)return;
                filterAttempted=true;++r.statistics.safeArcBuilds;
                filters=buildSafeArcFilters(data,d,costs,budget,r.statistics,graph,*o.incumbentRouteCost,o.safeArcs.maxWork);
            };
            std::optional<double> nextMeeting;
            bool reuseMeeting=false;
            bool quotaReached=false;
            auto solveStart=[&](const StartSpec& start) {
                Work w(data,start,d,budget,r.statistics,&impl_->workspace,&costs);
                const double previousSearchSeconds=r.statistics.searchSeconds;
                try {
                if(o.backend==PricingBackend::PlainLabeling)runPlain(w);
                else {
                    const BucketGraph* graph=nullptr;std::optional<BucketGraph> fresh;
                    if(o.cacheBucketGraph && impl_->graph && impl_->graph->axis==BucketAxis::Completion && impl_->graphBucketCount==o.bucketCount) {
                        const auto& g=*impl_->graph;
                        if(g.buckets.size()>o.maxGraphNodes || g.adjacencyEntries>o.maxGraphArcs)
                            throw Interrupted{PricingStatus::ResourceLimit,"cached graph exceeds current budget"};
                        ++r.statistics.graphCacheHits;
                        r.statistics.bucketNodes+=g.buckets.size();r.statistics.bucketArcs+=g.successorEntries;
                        r.statistics.dependencyArcs+=g.dependencyEntries;graph=&g;
                    } else {
                        fresh=buildBucketGraph(w);++r.statistics.graphBuilds;
                        if(o.cacheBucketGraph) {
                            impl_->graph=std::move(fresh);impl_->graphBucketCount=o.bucketCount;graph=&*impl_->graph;
                        } else graph=&*fresh;
                    }
                    budget.check();prepareFilter(*graph);
                    w.safeFilter=filters?filters->find(start.startKey):nullptr;w.filterGraph=graph;
                    if(w.safeFilter && !w.safeFilter->removed)w.safeFilter=nullptr;
                    runBucket(w,*graph);
                }
                } catch(const HeuristicQuotaReached&) { quotaReached=true; }
                  catch(const HeuristicBatchReady&) { ++r.statistics.heuristicBatchStops; }
                r.statistics.forwardLabels+=w.labels.size();
                r.statistics.forwardSeconds+=r.statistics.searchSeconds-previousSearchSeconds;
                // Recovery obeys the hard deadline, NOT an exhausted soft search quota
                // or a completed early-supply batch. Neither supplies exact evidence.
                auto answer=w.result();
                auto candidates=w.candidates(answer);
                r.candidates.insert(r.candidates.end(),std::make_move_iterator(candidates.begin()),std::make_move_iterator(candidates.end()));
                if(o.level==PricingLevel::Exact)r.starts.push_back(std::move(answer));
            };
            if(r.direction==PricingDirection::Bidirectional) {
                auto& bi=impl_->bidirectional;
                Work rules(data,s.originStart,d,budget,r.statistics,nullptr,&costs,false);
                std::optional<BucketGraph> freshForward,freshBackward;
                const BucketGraph* forward=nullptr;const BucketGraph* backward=nullptr;
                if(o.backend==PricingBackend::BucketGraph) {
                    // Safe-arc filters consume the original completion-time bins.
                    const auto axis=!o.routeoptSupply || o.safeArcs.enabled?BucketAxis::Completion:
                        o.splitResource==BidirectionalSplitResource::Capacity?BucketAxis::Capacity:BucketAxis::ServiceStart;
                    // Order is part of the topology even if the arcs are unchanged.
                    const auto topology=axis!=BucketAxis::Completion && o.orderByBucketArcs
                        ?BucketOrder::RetainedArcs:BucketOrder::Current;
                    const bool forwardHit=o.cacheBucketGraph && impl_->graph && impl_->graphBucketCount==o.bucketCount &&
                        impl_->graph->axis==axis && impl_->graph->topology==topology;
                    const bool backwardHit=o.cacheBucketGraph && bi.graph && bi.bucketCount==o.bucketCount &&
                        bi.graph->axis==axis && bi.graph->topology==topology;
                    if(forwardHit)forward=&*impl_->graph;
                    else {freshForward=buildBucketGraph(rules,false,0,0,axis,topology);forward=&*freshForward;++r.statistics.graphBuilds;}
                    if(forward->buckets.size()>o.maxGraphNodes || forward->adjacencyEntries>o.maxGraphArcs)
                        throw Interrupted{PricingStatus::ResourceLimit,"bidirectional cached forward graph exceeds budget"};
                    if(backwardHit)backward=&*bi.graph;
                    else {freshBackward=buildBucketGraph(rules,true,forward->buckets.size(),forward->adjacencyEntries,axis,topology);backward=&*freshBackward;++r.statistics.graphBuilds;}
                    if(backward->buckets.size()>o.maxGraphNodes-forward->buckets.size()
                        || backward->adjacencyEntries>o.maxGraphArcs-forward->adjacencyEntries)
                        throw Interrupted{PricingStatus::ResourceLimit,"bidirectional cached graphs exceed combined budget"};
                    auto accountHit=[&](const BucketGraph& g){++r.statistics.graphCacheHits;r.statistics.bucketNodes+=g.buckets.size();
                        r.statistics.bucketArcs+=g.successorEntries;r.statistics.dependencyArcs+=g.dependencyEntries;};
                    if(forwardHit)accountHit(*forward);if(backwardHit)accountHit(*backward);
                    // Only publish fresh topologies after the combined budget/build succeeds.
                    if(o.cacheBucketGraph) {
                        if(freshForward){impl_->graph=std::move(freshForward);impl_->graphBucketCount=o.bucketCount;}
                        if(freshBackward){bi.graph=std::move(freshBackward);bi.bucketCount=o.bucketCount;}
                        forward=&*impl_->graph;backward=&*bi.graph;
                    }
                }
                const bool exact=o.level==PricingLevel::Exact;
                const bool sameFraction=bi.hasBalance && bi.configuredFraction==o.meetingFraction &&
                    bi.configuredSplitResource==o.splitResource && bi.alignedBalance==o.routeoptSupply;
                reuseMeeting=sameFraction && o.balanceBidirectional && (exact || o.routeoptSupply);
                const double fraction=reuseMeeting?bi.balancedFraction:o.meetingFraction;
                const double first=std::min(s.originStart.startTime,s.returnDepot.deadline);
                const double meeting=first+(s.returnDepot.deadline-first)*fraction;
                r.statistics.meetingPoint=o.splitResource==BidirectionalSplitResource::Capacity?fraction*s.originStart.remainingCapacity:meeting;
                if(forward)prepareFilter(*forward);
                runBidirectional(data,d,costs,budget,r,impl_->workspace,bi,forward,backward,meeting,fraction,filters?&*filters:nullptr);
                quotaReached=r.statistics.heuristicBackwardSoftStops || r.statistics.heuristicForwardSoftStops || r.statistics.heuristicJoinSoftStops;
                budget.check();
                if(exact && o.balanceBidirectional && (!o.routeoptSupply || data.context.decisions.empty()))
                    nextMeeting=fraction;
            } else {
                solveStart(s.originStart);
                for(const auto& start:s.externalStarts)solveStart(start);
            }
            budget.check();
            if(o.level==PricingLevel::Exact){r.status=PricingStatus::Complete;r.message="all starts completely priced";}
            else {r.status=quotaReached?PricingStatus::HeuristicLimit:PricingStatus::HeuristicFinished;r.message="heuristic candidates only; no pricing certificate";}
            if(filters && filters->removed) {
                bool certified=true;
                for(const auto& start:r.starts) {
                    const auto* f=filters->find(start.startKey);
                    if(!f || !f->removed)continue;
                    // Integer-improvement filtering alone is NOT a full-domain LP proof.
                    // All discarded routes must be strictly worse than an actual kept witness.
                    if(!start.bestRoute || !start.minimumReducedCost
                        || !(f->deletedMinimum>*start.minimumReducedCost+filters->roundingGuard)) {
                        certified=false;break;
                    }
                }
                if(certified)++r.statistics.safeArcCertificates;
                else {
                    ++r.statistics.safeArcFallbacks;
                    nextMeeting.reset(); // the retry owns the only successful feedback
                    auto retryOptions=o;retryOptions.safeArcs.enabled=false;
                    budget.check();retryOptions.timeLimitSeconds=o.timeLimitSeconds-std::chrono::duration<double>(Clock::now()-began).count();
                    if(retryOptions.timeLimitSeconds<=0)throw Interrupted{PricingStatus::TimeLimit,"no time for full-graph arc-filter verification"};
                    auto retry=price(d,retryOptions);
                    accumulatePricingStatistics(retry.statistics,r.statistics);
                    r=std::move(retry);budget.check();
                    if(r.status==PricingStatus::Complete)r.message="full graph repriced after conservative arc-filter proof fallback";
                }
            }
            if(nextMeeting) {
                auto& bi=impl_->bidirectional;
                if(o.routeoptSupply)bi.adjustMeeting(*nextMeeting,reuseMeeting);
                else {
                    double next=*nextMeeting;
                    if(r.statistics.forwardLabels>2*r.statistics.backwardLabels)next-=0.05;
                    else if(r.statistics.backwardLabels>2*r.statistics.forwardLabels)next+=0.05;
                    bi.balancedFraction=std::clamp(next,0.05,0.95);
                }
                bi.configuredFraction=o.meetingFraction;
                bi.configuredSplitResource=o.splitResource;
                bi.alignedBalance=o.routeoptSupply;
                bi.hasBalance=true;
            }
            if(r.status==PricingStatus::Complete && r.candidates.empty() &&
               r.direction==PricingDirection::Bidirectional && ClosedHalves::eligible(data,d,o)) {
                impl_->donor=d;impl_->donorSplit=r.statistics.meetingPoint;
            }
        }catch(const HeuristicQuotaReached&){r.status=PricingStatus::HeuristicLimit;r.message="heuristic search quota; no pricing certificate";}
        catch(const Interrupted& e){r.status=e.status;r.message=e.message;r.cutTimedOutStart=e.cutStart;}
        catch(const std::bad_alloc&){r.status=PricingStatus::ResourceLimit;r.message="pricing allocation failed";}
        catch(const std::exception& e){r.status=PricingStatus::Error;r.message=e.what();}
        if(r.status!=PricingStatus::Complete || o.safeArcs.enabled)impl_->donor.reset();
        if(r.status!=PricingStatus::Complete && r.status!=PricingStatus::HeuristicFinished && r.status!=PricingStatus::HeuristicLimit){r.starts.clear();r.candidates.clear();}
        r.seconds=std::chrono::duration<double>(Clock::now()-began).count();
        return r;
    }
}
