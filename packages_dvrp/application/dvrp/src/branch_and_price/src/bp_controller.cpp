/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Adapted from packages/branching/bbt/include/workflow.hpp: pricing, branch,
 * children, bounds. Optional A09 testing/BKF ranks candidates, never supplies tree proofs. */
#include "bp_controller.hpp"
#include "bbt_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
namespace {
using Clock=std::chrono::steady_clock;
using Tree=RouteOpt::Branching::DVRPBBT::BBTController<NodeState>;
struct Stop { BpStatus status; std::string why; };
void require(bool b,const char* why) { if(!b)throw std::invalid_argument(std::string("BP: ")+why); }
double finite(double x) { if(!std::isfinite(x))throw Stop{BpStatus::NumericalUnresolved,"nonfinite BP arithmetic"};return x; }
void nonnegative(double x) { require(std::isfinite(x)&&x>=0,"invalid budget or tolerance"); }
double tolerance(double u,const BpOptions& o) {
    return finite(o.nodeCg.absoluteGapTolerance+o.nodeCg.relativeGapTolerance*std::max(1.,std::abs(u)));
}
BpStatus cgStop(RootCgStatus s) {
    switch(s) {
        case RootCgStatus::TimeLimit:return BpStatus::TimeLimit;
        case RootCgStatus::ResourceLimit:return BpStatus::ResourceLimit;
        case RootCgStatus::IterationLimit:return BpStatus::IterationLimit;
        case RootCgStatus::NumericalUnresolved:return BpStatus::NumericalUnresolved;
        default:return BpStatus::Error;
    }
}
void add(std::size_t& a,std::size_t b) {
    if(b>std::numeric_limits<std::size_t>::max()-a)throw Stop{BpStatus::ResourceLimit,"statistics counter overflow"}; a+=b;
}
void accumulate(PricingStatistics& a,const PricingStatistics& b) {
    add(a.generatedLabels,b.generatedLabels); add(a.extendedLabels,b.extendedLabels);
    add(a.dominanceChecks,b.dominanceChecks); add(a.boundSkips,b.boundSkips);
    a.peakRetainedLabels=std::max(a.peakRetainedLabels,b.peakRetainedLabels);
    add(a.bucketNodes,b.bucketNodes); add(a.bucketArcs,b.bucketArcs); add(a.dependencyArcs,b.dependencyArcs);
    add(a.sccPasses,b.sccPasses); add(a.crossBinExtensions,b.crossBinExtensions); add(a.crossBinDominated,b.crossBinDominated);
    add(a.graphBuilds,b.graphBuilds);add(a.graphCacheHits,b.graphCacheHits);
    add(a.heuristicBatchStops,b.heuristicBatchStops);
    add(a.heuristicBackwardSoftStops,b.heuristicBackwardSoftStops);
    add(a.heuristicForwardSoftStops,b.heuristicForwardSoftStops);
    add(a.heuristicJoinSoftStops,b.heuristicJoinSoftStops);
    add(a.heuristicPartialBackwardGroups,b.heuristicPartialBackwardGroups);
    add(a.heuristicJoinedNegativeCandidates,b.heuristicJoinedNegativeCandidates);
    add(a.forwardLabels,b.forwardLabels);add(a.backwardLabels,b.backwardLabels);
    add(a.backwardGroups,b.backwardGroups);add(a.backwardReuseStarts,b.backwardReuseStarts);
    add(a.joinChecks,b.joinChecks);add(a.feasibleJoins,b.feasibleJoins);
    add(a.frontierConnections,b.frontierConnections);add(a.candidateThresholdQueries,b.candidateThresholdQueries);add(a.candidateTupleUpdates,b.candidateTupleUpdates);
    add(a.joinDuplicateCandidates,b.joinDuplicateCandidates);
    add(a.heuristicRcDuplicateCandidates,b.heuristicRcDuplicateCandidates);
    add(a.joinBucketBoundChecks,b.joinBucketBoundChecks);add(a.joinBucketBoundSkips,b.joinBucketBoundSkips);
    add(a.joinSuffixBoundSkips,b.joinSuffixBoundSkips);add(a.backwardIndexReuses,b.backwardIndexReuses);
    add(a.capacitySplitStarts,b.capacitySplitStarts);add(a.capacityFrontierStops,b.capacityFrontierStops);
    add(a.certifiedVisitStarts,b.certifiedVisitStarts);add(a.certifiedVisitBackwardGroups,b.certifiedVisitBackwardGroups);
    add(a.visitComparisonsSkipped,b.visitComparisonsSkipped);
    add(a.forwardReverseVisitDominations,b.forwardReverseVisitDominations);
    add(a.backwardReverseVisitDominations,b.backwardReverseVisitDominations);
    add(a.safeArcBuilds,b.safeArcBuilds);add(a.safeArcWork,b.safeArcWork);add(a.safeArcsRemoved,b.safeArcsRemoved);
    add(a.safeArcJumps,b.safeArcJumps);add(a.safeArcFallbacks,b.safeArcFallbacks);
    add(a.safeArcCertificates,b.safeArcCertificates);add(a.safeArcSoftStops,b.safeArcSoftStops);
    a.safeArcSeconds=finite(a.safeArcSeconds+b.safeArcSeconds);
    a.forwardSeconds=finite(a.forwardSeconds+b.forwardSeconds);a.backwardSeconds=finite(a.backwardSeconds+b.backwardSeconds);
    a.joinSeconds=finite(a.joinSeconds+b.joinSeconds);a.meetingPoint=b.meetingPoint;
    a.graphBuildSeconds=finite(a.graphBuildSeconds+b.graphBuildSeconds); a.searchSeconds=finite(a.searchSeconds+b.searchSeconds);
}
bool sameVariable(BranchDecision a,BranchDecision b) {
    auto zero=[](auto& d){if constexpr(requires{d.together;})d.together=false;else d.use=false;};
    std::visit(zero,a); std::visit(zero,b); return a==b;
}
void infeasibilityCertificate(const StageProblem& s,const RootCgResult& r) {
    require(r.stageId==s.stageId&&r.snapshot&&r.snapshot->bound,"missing infeasibility snapshot");
    const auto& p=r.snapshot->lp; const auto& b=*r.snapshot->bound;
    require(p.stageId==s.stageId&&b.stageId==s.stageId&&p.context==r.context&&b.context==r.context
        &&p.stamp==b.stamp&&p.modelRevision==b.modelRevision&&p.phase==RmpPhase::Feasibility&&b.phase==p.phase
        &&p.status==RmpLpStatus::OptimalRmp&&p.artificialSum&&std::isfinite(*p.artificialSum)
        &&*p.artificialSum>TOLERANCE&&std::isfinite(b.lowerBound)&&b.lowerBound>TOLERANCE,"invalid Phase-I proof");
}
}
BpResult DVRP_BpController::solve(const StageProblem& s,const BpOptions& o) const {
    const auto began=Clock::now(); BpResult result;
    result.stageId=s.stageId; result.strategy=o.strategy; result.backend=o.nodeCg.pricing.backend;
    result.direction=o.nodeCg.pricing.direction;
    result.searchCutoff=o.searchCutoff;
    result.absoluteGapTolerance=o.nodeCg.absoluteGapTolerance; result.relativeGapTolerance=o.nodeCg.relativeGapTolerance;
    std::optional<Tree> tree;
    std::unique_ptr<StageSolveSession> session;
    std::shared_ptr<const SolverResourceStatistics> resources;
    BranchTestingState branchHistory(s.stageId,BranchStrategy::None);
    struct BranchOrigin { BranchCandidate candidate;double objective;bool side;std::size_t k;double alpha; };
    std::map<std::size_t,BranchOrigin> branchOrigins; // Stage-local; no probe identities enter this map.
    auto elapsed=[&]{return std::chrono::duration<double>(Clock::now()-began).count();};
    auto recordUpper=[&](const char* source) {
        result.nodes.back().upperChanges.push_back({elapsed(),result.incumbent->routeCost,source});
    };
    auto remaining=[&] {
        double left=o.timeLimitSeconds-elapsed();
        if(left<=0)throw Stop{BpStatus::TimeLimit,"stage BP time budget exhausted"}; return left;
    };
    auto updateBounds=[&] {
        if(session && result.incumbent && (!session->upperBound() || result.incumbent->routeCost<*session->upperBound()))
            session->publishIncumbent(*result.incumbent,session->data().get());
        result.upperBound=result.incumbent?std::optional<double>(result.incumbent->routeCost):std::nullopt;
        result.lowerBound=tree?tree->globalLowerBound(result.upperBound):std::nullopt;
        result.totalLowerBound=result.lowerBound?std::optional<double>(finite(*result.lowerBound+s.fixedCostAfterTau)):std::nullopt;
        result.totalUpperBound=result.upperBound?std::optional<double>(finite(*result.upperBound+s.fixedCostAfterTau)):std::nullopt;
        result.absoluteGap.reset(); result.relativeGap.reset();
        if(result.lowerBound&&result.upperBound) {
            double gap=finite(*result.upperBound-*result.lowerBound);
            if(gap<0)throw Stop{BpStatus::NumericalUnresolved,"global bounds reversed"};
            result.absoluteGap=gap; result.relativeGap=gap/std::max(1.,std::abs(*result.upperBound));
        }
    };
    try {
        BpDetail::validateStage(s); nonnegative(o.timeLimitSeconds); nonnegative(o.nodeCg.timeLimitSeconds);
        if(o.searchCutoff)nonnegative(*o.searchCutoff);
        validateBranchTestingOptions(o.branchTesting);
        nonnegative(o.enumeration.timeLimitSeconds);nonnegative(o.enumeration.maxRelativeGap);
        nonnegative(o.nodeCg.rmp.timeLimitSeconds); nonnegative(o.nodeCg.pricing.timeLimitSeconds);
        nonnegative(o.nodeCg.absoluteGapTolerance); nonnegative(o.nodeCg.relativeGapTolerance);
        require(o.strategy==BranchStrategy::RyanFoster||isArcStrategy(o.strategy),"choose RF or a supported arc strategy");
        branchHistory=BranchTestingState(s.stageId,o.strategy);
        require(!o.nodeCg.ng.enabled || isArcStrategy(o.strategy),"RF + ng is not supported");
        require(result.direction==PricingDirection::Forward || result.direction==PricingDirection::Bidirectional,"unknown pricing direction");
        if(result.direction==PricingDirection::Bidirectional) {
            require(isArcStrategy(o.strategy),"RF + bidirectional pricing is not supported");
            require(std::isfinite(o.nodeCg.pricing.meetingFraction)&&o.nodeCg.pricing.meetingFraction>=0&&o.nodeCg.pricing.meetingFraction<=1,"invalid meeting fraction");
        }
        require(o.nodeCg.manualRccSets.empty() && !o.nodeCg.rmp.cuts,"BP owns cut state; configure nodeCg.cuts instead of manual cuts");
        require(o.nodeCg.cuts.mode==CutMode::Off || isArcStrategy(o.strategy),"RF + cuts is not supported");
        require(result.backend==PricingBackend::PlainLabeling||result.backend==PricingBackend::BucketGraph,"unknown pricing backend");
        require(result.backend!=PricingBackend::BucketGraph||o.nodeCg.pricing.bucketCount>0,"bucketCount must be positive");
        tree.emplace(); tree->addRoot(NodeState{BranchContext{0,o.strategy,{}},{}},0); result.nodesCreated=1;
        remaining();session=std::make_unique<StageSolveSession>(s,o.maxCatalogRoutes);
        // RouteOpt updates the shared UB inside CG, not only after node return.
        // Session owns the live ledger; result keeps the deliverable snapshot.
        session->onIncumbent([&](const IntegerWitness& witness) {
            if(!result.incumbent || witness.routeCost<result.incumbent->routeCost) {
                result.incumbent=witness;
                if(!result.firstIncumbentSeconds)result.firstIncumbentSeconds=elapsed();
                recordUpper("cg_session"); // LP or mid-CG column-pool witness.
                updateBounds();
            }
        });
        resources=session->resources();result.stagePreparations=1;
        result.preparationSeconds=session->preparationSeconds();
        for(;;) {
            remaining();
            if(o.nodeCg.routeoptColumnLifecycle) {
                std::vector<RouteId> keep;
                tree->forEachOpenNode([&](const auto& open){
                    keep.insert(keep.end(),open.payload.seedRoutes.begin(),open.payload.seedRoutes.end());
                });
                session->collectRoutes(keep);remaining();
            }
            updateBounds();
            if(result.absoluteGap&&*result.absoluteGap<=tolerance(*result.upperBound,o)) {
                result.status=BpStatus::Optimal; result.message="integer witness and global numerical gap closed"; break;
            }
            if(tree->empty()) {
                if(result.cutoffPrunedNodes) {
                    result.status=BpStatus::CutoffReached;
                    result.message="all remaining partitions are infeasible or cannot improve the search cutoff; no global optimum claimed";
                } else {
                    result.status=result.incumbent?BpStatus::NumericalUnresolved:BpStatus::Infeasible;
                    result.message=result.incumbent?"tree exhausted, but certified global gap is not closed":"all integer partitions proved infeasible";
                }
                break;
            }
            const auto& node=tree->startNext();
            std::optional<BranchOrigin> origin;
            if(auto it=branchOrigins.find(node.id);it!=branchOrigins.end()) {origin=it->second;branchOrigins.erase(it);}
            require(node.id==node.payload.context.nodeId,"tree/context node identity mismatch");
            auto& log=result.nodes.emplace_back(); log.context=node.payload.context; log.parentId=node.parentId;
            if(node.parentId)log.incomingSide=node.payload.branchSide;
            log.depth=node.depth; log.inheritedLowerBound=node.lowerBound;
            log.entryGlobalLowerBound=result.lowerBound;log.entryUpperBound=result.upperBound;
            log.inheritedCuts=node.payload.cuts;
            const auto nodeBegan=Clock::now();
            auto logTime=[&]{log.seconds=std::chrono::duration<double>(Clock::now()-nodeBegan).count();};
            if(result.upperBound&&node.lowerBound>=*result.upperBound-tolerance(*result.upperBound,o)) {
                log.nodeLowerBound=node.lowerBound; log.incumbentCost=result.upperBound; log.action="prune inherited bound";
                tree->closeActive(false); ++result.nodesPruned; logTime(); continue;
            }
            // No feasibility assertion: the partition retains its certified LB
            // in the tree ledger, even when no real incumbent is available.
            // Do not subtract numerical gap tolerances from a search threshold.
            if(o.searchCutoff && node.lowerBound>=*o.searchCutoff) {
                log.nodeLowerBound=node.lowerBound; log.action="prune inherited bound at search cutoff (not infeasibility)";
                tree->closeActive(false); ++result.nodesPruned; ++result.cutoffPrunedNodes; logTime(); continue;
            }
            if(result.nodesSolved>=o.maxNodes)throw Stop{BpStatus::NodeLimit,"maximum node CG calls reached"};
            auto options=o.nodeCg; options.timeLimitSeconds=std::min(options.timeLimitSeconds,remaining());
            // Reserve the LAST existing per-node A05 opportunity for a mature
            // closed pool. Do not spend an extra call or reset the stage budget.
            const bool reserveClosurePool=o.enumeration.enabled && options.poolMip.enabled;
            if(reserveClosurePool && options.poolMip.maxCallsPerNode>0)--options.poolMip.maxCallsPerNode;
            // Do not let an externally supplied root witness silently bypass the
            // BP incumbent ledger. Only forward an already verified tree witness.
            options.stageIncumbent.reset();
            ++result.nodesSolved;
            const double cgStartSeconds=elapsed();
            auto cg=DVRP_NodeSolver{}.solve(*session,node.payload,options);
            log.rootNgPreprocessStarted=cg.rootNgPreprocessStarted;
            require(cg.stageId==s.stageId&&cg.context==node.payload.context&&cg.backend==result.backend&&cg.direction==result.direction,"node CG identity mismatch");
            // Consume owned feasible routes BEFORE budget/status handling or allocating
            // statistics. A later fractional LP, rebuild or stop cannot erase this UB.
            if(cg.incumbent) {
                auto verified=validateIntegerRoutes(s,node.payload.context,cg.incumbent->routes);
                require(verified.stageId==cg.incumbent->stageId && verified.context==cg.incumbent->context
                    && verified.routeCost==cg.incumbent->routeCost && verified.totalPlannedCost==cg.incumbent->totalPlannedCost,
                    "altered intermediate integer witness");
                require(cg.firstIntegerSeconds && std::isfinite(*cg.firstIntegerSeconds)
                    && *cg.firstIntegerSeconds>=0 && *cg.firstIntegerSeconds<=cg.seconds,"invalid integer discovery time");
                if(!result.incumbent || verified.routeCost<result.incumbent->routeCost) {
                    result.incumbent=std::move(verified);
                    if(!result.firstIncumbentSeconds)result.firstIncumbentSeconds=cgStartSeconds+*cg.firstIntegerSeconds;
                    recordUpper("cg_return");
                }
                log.incumbentCost=result.incumbent->routeCost;
                if(cg.incumbent->routeCost<node.lowerBound ||
                    (cg.retainedLowerBound && cg.incumbent->routeCost<*cg.retainedLowerBound))
                    throw Stop{BpStatus::NumericalUnresolved,"intermediate witness is below certified node bound"};
                if(cg.status==RootCgStatus::LpInfeasible)
                    throw Stop{BpStatus::NumericalUnresolved,"Phase-I infeasibility conflicts with verified node witness"};
            }
            add(result.inheritedColumns,cg.inheritedColumns);
            result.lpReuse+=cg.lpReuse;log.lpReuse=cg.lpReuse;
            if(cg.firstExactSeconds && !result.firstExactSeconds)result.firstExactSeconds=cgStartSeconds+*cg.firstExactSeconds;
            add(result.ngAugmentations,cg.ngAugmentations);add(result.ngMandatoryAugmentations,cg.ngMandatoryAugmentations);
            add(result.ngFullFallbacks,cg.ngFullFallbacks);add(result.ngFilteredColumns,cg.ngFilteredColumns);
            add(result.ngReductions,cg.ngReductions);add(result.ngMemoryEntriesRemoved,cg.ngMemoryEntriesRemoved);
            add(result.ngRollbacks,cg.ngRollbacks);add(result.ngRecoveryRounds,cg.ngRecoveryRounds);
            log.cuts=cg.cuts;log.cutStatistics=cg.cutStatistics;log.cutRounds=std::move(cg.cutRounds);
            auto& cs=result.cutStatistics;const auto& ns=cg.cutStatistics;
            add(cs.calls,ns.calls);add(cs.rounds,ns.rounds);add(cs.work,ns.work);add(cs.softStops,ns.softStops);add(cs.skipped,ns.skipped);
            add(cs.newRcc,ns.newRcc);add(cs.newLm,ns.newLm);add(cs.memoryUpdates,ns.memoryUpdates);add(cs.inherited,ns.inherited);
            add(cs.managementObservations,ns.managementObservations);add(cs.managementWork,ns.managementWork);
            add(cs.managementQuotaHits,ns.managementQuotaHits);add(cs.managementCandidates,ns.managementCandidates);
            add(cs.unionChecks,ns.unionChecks);add(cs.unionKept,ns.unionKept);
            add(cs.retirementPasses,ns.retirementPasses);add(cs.retiredRcc,ns.retiredRcc);add(cs.retiredLm,ns.retiredLm);
            add(cs.arcConversions,ns.arcConversions);add(cs.roundRollbacks,ns.roundRollbacks);
            cs.managementSeconds+=ns.managementSeconds;
            add(cs.memoryReductionAttempts,ns.memoryReductionAttempts);add(cs.memoryReductions,ns.memoryReductions);
            add(cs.memoryEntriesRemoved,ns.memoryEntriesRemoved);add(cs.memoryReductionWork,ns.memoryReductionWork);
            cs.memoryReductionSeconds+=ns.memoryReductionSeconds;cs.maxArcMemory=std::max(cs.maxArcMemory,ns.maxArcMemory);
            cs.active=std::max(cs.active,ns.active);cs.maxMemory=std::max(cs.maxMemory,ns.maxMemory);cs.seconds+=ns.seconds;
            log.cgStatus=cg.status; log.iterations=std::move(cg.iterations); logTime();
            std::size_t nodePoolCalls=0;
            for(const auto& it:log.iterations) {
                if(it.poolMip) {
                    ++nodePoolCalls;
                    add(result.poolMipCalls,1);
                    result.poolMipSeconds+=it.poolMip->seconds;
                    result.poolMipMipSeconds+=it.poolMip->mipSeconds;
                    if(it.poolMipWitnessFound) {
                        add(result.poolMipWitnesses,1);
                        if(!result.firstPoolMipSeconds && it.poolMipFoundSeconds)
                            result.firstPoolMipSeconds=cgStartSeconds+*it.poolMipFoundSeconds;
                    }
                    if(it.poolMipImproved)add(result.poolMipImprovements,1);
                }
                if(it.stabilizedPricing && it.pricingStatus){add(result.stabilizedPricingCalls,1);add(result.stabilizedColumns,it.addedColumns);}
                if(it.stabilizationRawRetry)add(result.stabilizationRawRetries,1);
                add(result.stabilizationRejectedCandidates,it.stabilizationRejectedCandidates);
                result.stabilizationSeconds+=it.stabilizationSeconds;
                result.integerCheckSeconds+=it.integerCheckSeconds;
                if(it.integerImproved)add(result.cgIntegerImprovements,1);
                if(!it.heuristicEscalationReason.empty())add(result.heuristicEscalations,1);
                if(it.pricingStatus==PricingStatus::HeuristicLimit && it.addedColumns)
                    add(result.heuristicProductiveSoftLimitCalls,1);
                add(result.cgIterations,1);add(result.addedColumns,it.addedColumns);result.lpSeconds+=it.lpSeconds;
                add(result.simplexIterations,it.rmpData.simplexIterations);
                if(it.pricingStatistics) {
                    add(result.pricingCalls,1); accumulate(result.pricingStatistics,*it.pricingStatistics);
                    if(it.pricingLevel==PricingLevel::Light){++result.lightPricingCalls;result.lightPricingSeconds+=it.pricingSeconds;add(result.lightColumns,it.addedColumns);}
                    else if(it.pricingLevel==PricingLevel::Heavy){++result.heavyPricingCalls;result.heavyPricingSeconds+=it.pricingSeconds;add(result.heavyColumns,it.addedColumns);}
                    else {++result.exactPricingCalls;result.exactPricingSeconds+=it.pricingSeconds;}
                }
            }
            require(cg.stageId==s.stageId&&cg.context==node.payload.context&&cg.backend==result.backend&&cg.direction==result.direction,"node CG identity mismatch");
            if(cg.retainedLowerBound)tree->updateActiveBound(*cg.retainedLowerBound);
            remaining();
            if(cg.status==RootCgStatus::IntegerGapClosed) {
                require(result.incumbent && cg.pruningUpperBound && result.incumbent->routeCost<=*cg.pruningUpperBound &&
                    cg.retainedLowerBound && cg.snapshot && cg.snapshot->bound &&
                    !cg.snapshot->lp.softBoxActive && cg.snapshot->bound->phase==RmpPhase::Cost &&
                    cg.snapshot->bound->stamp==cg.snapshot->lp.stamp &&
                    *cg.retainedLowerBound>=*cg.pruningUpperBound-tolerance(*cg.pruningUpperBound,o),
                    "invalid pricing-based integer-gap certificate");
                log.nodeLowerBound=tree->active()->lowerBound;
                log.action="close integer gap using physical witness and full-pricing bound";
                tree->closeActive(false);++result.nodesPruned;logTime();continue;
            }
            if(cg.status==RootCgStatus::LpInfeasible) {
                infeasibilityCertificate(s,cg); log.action="prune proven Phase-I infeasibility";
                tree->closeActive(true); ++result.nodesInfeasible; logTime(); continue;
            }
            if(cg.status!=RootCgStatus::LpConverged)throw Stop{cgStop(cg.status),cg.message};
            BpDetail::validateConverged(s,cg);
            auto selection=cg.snapshot->branchSelection
                ?std::move(*cg.snapshot->branchSelection)
                :selectCandidate(s,cg.context,cg.snapshot->lp,cg.snapshot->columns);
            cg.snapshot->branchSelection.reset();
            if(selection.status==BranchSelectionStatus::NumericalUnresolved)throw Stop{BpStatus::NumericalUnresolved,selection.message};
            require(selection.status!=BranchSelectionStatus::Error,selection.message.c_str());
            const double lpObjective=*cg.snapshot->lp.objective;
            if(o.branchTesting.enabled && origin) {
                branchHistory.record(BranchProbeSample{ProbeLevel::Exact,origin->candidate,origin->side,
                    lpObjective,cg.seconds,true,"formal child Cost CG closed"},origin->objective);
                // Only empirical ranking information. A cut retirement may lower the LP;
                // never manufacture a positive observed improvement in that case.
                branchHistory.observeNode(lpObjective-origin->objective,
                    node.depth,origin->side,origin->k,origin->alpha,cg.seconds);
            }
            require(cg.snapshot->bound->gap<=tolerance(lpObjective,o),"node reported convergence outside gap tolerance");
            tree->updateActiveBound(cg.snapshot->bound->lowerBound);
            const double bound=tree->active()->lowerBound;
            log.nodeLowerBound=bound; log.lpObjective=lpObjective;
            auto recovered=recoverCurrent(s,cg,selection);
            if(recovered.status==IntegerRecoveryStatus::Error)throw Stop{BpStatus::Error,recovered.message};
            if(recovered.status==IntegerRecoveryStatus::NumericalUnresolved)throw Stop{BpStatus::NumericalUnresolved,recovered.message};
            if(recovered.witness) {
                if(recovered.witness->routeCost<bound)throw Stop{BpStatus::NumericalUnresolved,"node witness is below its certified bound"};
                if(!result.incumbent||recovered.witness->routeCost<result.incumbent->routeCost) {
                    result.incumbent=std::move(recovered.witness);
                    recordUpper("recovery");
                }
                if(!result.firstIncumbentSeconds)result.firstIncumbentSeconds=elapsed();
            }
            updateBounds(); log.incumbentCost=result.upperBound;
            logTime(); remaining(); // Retain a fully verified witness even if verification used the last time slice.
            if(result.upperBound&&bound>=*result.upperBound-tolerance(*result.upperBound,o)) {
                log.action="close node by validated incumbent and bound";
                tree->closeActive(false); ++result.nodesPruned; logTime(); continue;
            }
            if(o.searchCutoff && bound>=*o.searchCutoff) {
                log.action="close certified node at search cutoff (not infeasibility)";
                tree->closeActive(false); ++result.nodesPruned; ++result.cutoffPrunedNodes; logTime(); continue;
            }
            const auto& poolOptions=o.nodeCg.poolMip;
            auto& poolUsage=session->poolMipUsage();
            if(reserveClosurePool && nodePoolCalls<poolOptions.maxCallsPerNode &&
               poolUsage.calls<poolOptions.maxCallsPerStage && poolOptions.timeLimitSeconds>0 &&
               poolUsage.seconds<poolOptions.maxSecondsPerStage && !cg.snapshot->columns.empty()) {
                const double allowance=std::min({poolOptions.timeLimitSeconds,
                    poolOptions.maxSecondsPerStage-poolUsage.seconds,remaining()});
                ++poolUsage.calls;
                log.postCgPoolMip=solvePoolMip(s,cg.context,cg.snapshot->columns,poolOptions,allowance);
                auto& proposal=*log.postCgPoolMip;
                poolUsage.seconds+=proposal.seconds;
                // Preserve a physically verified witness before checking the
                // hard deadline. Pool status/bound never closes this node.
                if(proposal.witness) {
                    auto verified=validateIntegerRoutes(s,cg.context,proposal.witness->routes);
                    require(verified.stageId==proposal.witness->stageId && verified.context==proposal.witness->context
                        && verified.routeCost==proposal.witness->routeCost && verified.totalPlannedCost==proposal.witness->totalPlannedCost,
                        "altered closed-pool integer witness");
                    if(verified.routeCost<bound)
                        throw Stop{BpStatus::NumericalUnresolved,"closed-pool witness below certified node bound"};
                    log.postCgPoolMipWitnessFound=true;
                    if(!result.incumbent || verified.routeCost<result.incumbent->routeCost) {
                        result.incumbent=std::move(verified);log.postCgPoolMipImproved=true;
                        recordUpper("post_cg_pool");
                        if(!result.firstIncumbentSeconds)result.firstIncumbentSeconds=elapsed();
                    }
                    if(!result.firstPoolMipSeconds)result.firstPoolMipSeconds=elapsed();
                    proposal.witness.reset(); // Stage ledger is the sole retained witness owner.
                }
                add(result.poolMipCalls,1);add(result.poolMipClosureCalls,1);
                result.poolMipSeconds+=proposal.seconds;result.poolMipMipSeconds+=proposal.mipSeconds;
                if(log.postCgPoolMipWitnessFound)add(result.poolMipWitnesses,1);
                if(log.postCgPoolMipImproved)add(result.poolMipImprovements,1);
                // Error/infeasible/limited restricted-pool outcomes have the
                // same advisory meaning as A05 during CG. Only a checked
                // witness can affect UB; no pool lower bound enters the ledger.
                updateBounds();log.incumbentCost=result.upperBound;logTime();remaining();
                if(result.upperBound && bound>=*result.upperBound-tolerance(*result.upperBound,o)) {
                    log.action="close node by mature-pool witness and certified CG bound";
                    tree->closeActive(false);++result.nodesPruned;logTime();continue;
                }
            }
            if(o.enumeration.enabled && result.incumbent &&
               (*result.upperBound-bound)<=o.enumeration.maxRelativeGap*std::max(1.,std::abs(*result.upperBound))) {
                const double enumStart=elapsed(), certifiedUb=*result.upperBound;
                ++result.enumerationCalls;
                auto enumerated=enumerateImprovingRoutes(session->data(),cg,certifiedUb,o.enumeration,remaining(),
                                                         &session->pricing(),o.nodeCg.routeoptSchedule?&*result.incumbent:nullptr);
                log.enumerationStatus=enumerated.status;log.enumeratedRoutes=enumerated.columns.size();
                log.enumerationLabels=enumerated.generatedLabels;
                log.enumerationJoins=enumerated.joinChecks;
                log.enumerationCandidates=enumerated.candidateRoutes;
                log.completionLabels=enumerated.completionLabels;
                log.reusedLabels=enumerated.reusedLabels;
                log.completionChecks=enumerated.completionChecks;
                log.completionPrunes=enumerated.completionPrunes;
                log.enumerationStep=enumerated.enumerationStep;
                log.routeEnumerationSeconds=enumerated.seconds;
                log.enumerationThreshold=enumerated.reducedCostThreshold;
                add(result.enumerationRoutes,enumerated.columns.size());
                add(result.enumerationLabels,enumerated.generatedLabels);add(result.enumerationFixedArcs,enumerated.fixedArcs);
                add(result.enumerationJoinChecks,enumerated.joinChecks);add(result.enumerationBoundPrunes,enumerated.boundPrunes);
                if(enumerated.status==EnumerationStatus::Error)
                    throw Stop{BpStatus::Error,enumerated.message};
                // A partial route set has no completion authority. Keep the active
                // partition and continue ordinary BP if its hard time remains.
                if(enumerated.status==EnumerationStatus::Complete) {
                    ++result.enumerationCompletions;
                    PoolMipOptions mip;
                    mip.timeLimitSeconds=remaining();mip.maxColumns=o.enumeration.maxRoutes;
                    const auto maxInt=std::size_t(std::numeric_limits<int>::max());
                    const auto rows=s.customers.size()+s.externalStarts.size()+cg.context.decisions.size();
                    mip.maxNonzeros=rows && mip.maxColumns>maxInt/rows?maxInt:rows*mip.maxColumns;
                    const auto* rowsForMip=o.nodeCg.routeoptSchedule?cg.snapshot->lp.cuts.get():nullptr;
                    auto solved=solvePoolMip(session->data()->stage,cg.context,enumerated.columns,mip,remaining(),rowsForMip);
                    log.finalMipSeconds=solved.seconds;log.finalSolverSeconds=solved.mipSeconds;
                    log.recoveredRows=solved.recoveredRows;
                    if(solved.rejectedColumns)
                        throw Stop{BpStatus::Error,"complete enumeration supplied a rejected final-MIP column"};
                    if(solved.witness) {
                        auto verified=validateIntegerRoutes(s,cg.context,solved.witness->routes);
                        if(verified.routeCost<bound)throw Stop{BpStatus::NumericalUnresolved,"enumeration witness below node bound"};
                        if(verified.routeCost<result.incumbent->routeCost) {
                            result.incumbent=std::move(verified);
                            recordUpper("enumeration");
                        }
                    }
                    if(solved.status==PoolMipStatus::Error)throw Stop{BpStatus::Error,solved.message};
                    // Full improvement-domain certificate: every omitted integer
                    // solution costs at least certifiedUb. A restricted MIP bound
                    // is only promoted here, capped at that original threshold.
                    if(solved.status==PoolMipStatus::PoolInfeasible)
                        tree->updateActiveBound(certifiedUb);
                    else if(solved.poolLowerBound)
                        tree->updateActiveBound(std::min(certifiedUb,*solved.poolLowerBound));
                    updateBounds();log.incumbentCost=result.upperBound;
                    log.nodeLowerBound=tree->active()->lowerBound;
                }
                const double enumSeconds=elapsed()-enumStart;
                log.enumerationSeconds=enumSeconds;result.enumerationSeconds+=enumSeconds;
                logTime();remaining(); // Hard timeout still stops, even with an audited MIP solution.
                if(result.upperBound && tree->active()->lowerBound>=*result.upperBound-tolerance(*result.upperBound,o)) {
                    log.action="close by complete improvement enumeration and final MIP bound";
                    tree->closeActive(false);++result.nodesPruned;++result.enumerationClosedNodes;logTime();continue;
                }
            }
            if(selection.status==BranchSelectionStatus::NoFractionalCandidate)
                throw Stop{BpStatus::NumericalUnresolved,"no fractional candidate, but integer witness/bound does not close node"};
            require(selection.selected.has_value(),"missing selected branch");
            BranchKChoice chosenBudget;
            if(o.branchTesting.enabled) {
                const double probeStart=elapsed();
                auto tested=testBranchCandidates(session->data(),cg,selection,o.nodeCg,o.branchTesting,branchHistory,
                    node.depth,remaining(),result.branchTestingSeconds,result.upperBound,o.maxCatalogRoutes,
                    session.get());
                result.branchTestingSeconds+=tested.seconds;
                if(tested.incumbent) {
                    auto verified=validateIntegerRoutes(s,tested.incumbent->context,tested.incumbent->routes);
                    require(verified.routeCost>=bound,"probe integer witness is below certified parent bound");
                    if(!result.incumbent || verified.routeCost<result.incumbent->routeCost) {
                        result.incumbent=std::move(verified);
                        if(!result.firstIncumbentSeconds)result.firstIncumbentSeconds=probeStart+tested.firstIntegerSeconds.value_or(tested.seconds);
                        recordUpper("branch_probe");
                    }
                    tested.incumbent.reset(); // Sole witness owner is the stage ledger, not every node log.
                }
                if(tested.selected)selection.selected=tested.selected;
                chosenBudget=tested.choices[0];
                result.branchProbes.push_back(std::move(tested));
                log.probeIndex=result.branchProbes.size()-1;
                updateBounds();log.incumbentCost=result.upperBound;remaining();
                if(result.upperBound && bound>=*result.upperBound-tolerance(*result.upperBound,o)) {
                    log.action="close node by independently verified probe incumbent and parent bound";
                    tree->closeActive(false);++result.nodesPruned;logTime();continue;
                }
            }
            for(const auto& old:node.payload.context.decisions)
                require(!sameVariable(old,selection.selected->decision),"branching again on an already fixed variable");
            const auto [leftId,rightId]=tree->nextChildIds();
            // RouteOpt creates the forced-edge node first. Keep the restriction,
            // the history outcome and the queue ID attached to the same side.
            const bool positiveFirst=o.nodeCg.routeoptSchedule&&o.strategy==BranchStrategy::AggregatedUndirectedEdge;
            auto children=makeChildren(s,node.payload.context,selection,
                positiveFirst?rightId:leftId,positiveFirst?leftId:rightId);
            if(positiveFirst)std::swap(children.first,children.second);
            if(o.branchTesting.enabled) {
                branchOrigins.emplace(leftId,BranchOrigin{*selection.selected,lpObjective,positiveFirst,chosenBudget.count,chosenBudget.alpha});
                branchOrigins.emplace(rightId,BranchOrigin{*selection.selected,lpObjective,!positiveFirst,chosenBudget.count,chosenBudget.alpha});
            }
            log.candidate=selection.selected; remaining();
            if(o.inheritParentRoutes && o.nodeCg.routeoptSchedule && o.nodeCg.routeoptColumnLifecycle &&
               !o.nodeCg.lpReuse.enabled && o.strategy==BranchStrategy::AggregatedUndirectedEdge)
                thinBranchSeeds(*cg.snapshot,cg.inheritableRoutes);
            tree->replaceActive(NodeState{std::move(children.first),o.inheritParentRoutes?cg.inheritableRoutes:std::vector<RouteId>{},cg.ng,cg.cuts,node.depth+1,cg.cutActivity,
                                          o.inheritParentRoutes?cg.basis:nullptr,o.inheritParentRoutes?cg.modelToken:std::nullopt,lpObjective,positiveFirst},
                                NodeState{std::move(children.second),o.inheritParentRoutes?cg.inheritableRoutes:std::vector<RouteId>{},cg.ng,cg.cuts,node.depth+1,cg.cutActivity,
                                          o.inheritParentRoutes?cg.basis:nullptr,o.inheritParentRoutes?cg.modelToken:std::nullopt,lpObjective,!positiveFirst});
            add(result.nodesCreated,2); ++result.nodesSplit; log.action="branch into two restricted CG nodes"; logTime();
        }
    } catch(const Stop& e) { result.status=e.status; result.message=e.why; }
    catch(const std::bad_alloc&) { result.status=BpStatus::ResourceLimit; result.message="BP allocation failed"; }
    catch(const std::exception& e) { result.status=BpStatus::Error; result.message=e.what(); }
    try {
        if(tree) {
            result.remainingNodes=tree->pendingCount()+(tree->active()?1:0);
            if(tree->active()) {
                result.stoppedNode=tree->active()->payload.context;
                if(!result.nodes.empty())result.nodes.back().action=result.message;
            }
        }
        updateBounds();
    } catch(const Stop& e) { result.status=e.status; result.message=e.why; result.lowerBound.reset(); result.absoluteGap.reset(); result.relativeGap.reset(); result.totalLowerBound.reset(); }
    catch(const std::bad_alloc&) { result.status=BpStatus::ResourceLimit; }
    tree.reset(); // Include destruction of remaining queued payloads in the total budget.
    result.branchTesting=branchHistory.statistics();
    if(session) {
        result.catalogRoutes=session->routeCount();result.peakCatalogRoutes=session->peakRouteCount();
        result.retiredCatalogRoutes=session->retiredRouteCount();
    }
    session.reset();
    if(resources)result.solverResources=*resources;
    result.seconds=elapsed();
    if(std::isfinite(o.timeLimitSeconds)&&o.timeLimitSeconds>=0&&result.seconds>=o.timeLimitSeconds
        &&(result.status==BpStatus::Optimal||result.status==BpStatus::Infeasible||result.status==BpStatus::CutoffReached)) {
        result.status=BpStatus::TimeLimit; result.message="BP time exhausted during finalization";
    }
    return result;
}
}
