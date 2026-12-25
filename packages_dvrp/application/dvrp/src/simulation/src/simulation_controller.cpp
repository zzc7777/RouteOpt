/* DVRP adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. Reuses DynamicController and the shared BP service. */
#include "simulation_controller.hpp"
#include "solver_profile.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace RouteOpt::Application::DVRP {
namespace {
using Clock = std::chrono::steady_clock;
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
bool near(double a, double b) {
    return std::isfinite(a) && std::isfinite(b)
        && std::abs(a-b) <= TOLERANCE * std::max({1.,std::abs(a),std::abs(b)});
}
std::ostringstream textStream() {
    std::ostringstream out; out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10); return out;
}
std::string quoted(const std::string& value) {
    auto out = textStream(); out << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << char(c);
        else if (c < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(c) << std::dec;
        else out << char(c);
    }
    out << '"'; return out.str();
}
std::string number(const std::optional<double>& value) {
    if (!value) return "NA";
    auto out = textStream(); out << *value; return out.str();
}
void ids(std::ostream& out, const std::vector<int>& values) {
    out << '['; bool first = true;
    for (int id : values) { if (!first) out << ','; out << id; first = false; }
    out << ']';
}
void emit(std::ostream* log, const std::ostringstream& out) {
    if (!log) return;
    *log << out.str(); log->flush();
    require(bool(*log), "simulation log write failed");
}
void runLog(std::ostream* log, const BpOptions& o) {
    auto out=textStream();
    writeSolverRunLog(out,o);
    emit(log,out);
}
// Apply the simulation policy to a fresh stage. No cuts or profile mutations
// cross disclosure events. A mixed row cannot exist without a vehicle row.
BpOptions stageOptions(const BpOptions& defaults,const StageProblem& stage,bool initialLm,std::ostream* log) {
    auto current=defaults;
    auto& cuts=current.nodeCg.cuts;
    if(initialLm && stage.currentTime==0) {
        cuts.mode=CutMode::LmSrc;
        cuts.lm.mixedCompact=cuts.lm.mixedOnly=cuts.lm.mixedR1c=false;
    } else if(cuts.lm.mixedOnly && stage.externalStarts.empty()) {
        cuts.mode=CutMode::Off;
        cuts.lm.mixedCompact=cuts.lm.mixedOnly=cuts.lm.mixedR1c=false;
        cuts.management.recheckLmUnion=false;
        current.nodeCg.pricing.backwardCacheBytes=0;
    }
    if(log) {
        const char* policy=cuts.mode==CutMode::Off?"off":cuts.lm.mixedOnly?"mixed_only":
                           cuts.lm.mixedR1c?"combined":"lm";
        auto out=textStream();
        out<<"STAGE_CUTS stage="<<stage.stageId<<" policy="<<policy<<" options_id="<<solverOptionsId(current)<<'\n';
        emit(log,out);
    }
    return current;
}
void stageLog(std::ostream* log, const StageProblem& s, std::optional<double> next) {
    auto out = textStream(); std::vector<int> customers;
    for (const auto& c : s.customers) customers.push_back(c.id);
    out << "STAGE id=" << s.stageId << " instance=" << quoted(s.instanceName) << " time=" << s.currentTime
        << " next_event=" << number(next) << " customers="; ids(out,customers);
    out << " external_starts=" << s.externalStarts.size() << " fixed_cost=" << s.fixedCostAfterTau
        << " return_x=" << s.returnDepot.location.x << " return_y=" << s.returnDepot.location.y
        << " return_deadline=" << s.returnDepot.deadline << '\n';
    auto start = [&](const StartSpec& k) {
        out << "START stage=" << s.stageId << " key=" << k.startKey << " kind="
            << (k.kind == StartKind::Origin ? "origin" : "external") << " customer=" << k.locationCustomerId
            << " x=" << k.location.x << " y=" << k.location.y << " time=" << k.startTime
            << " remaining_capacity=" << k.remainingCapacity << '\n';
    };
    start(s.originStart); for (const auto& k : s.externalStarts) start(k); emit(log,out);
}
StageBpSummary summarize(const BpResult& b) {
    StageBpSummary s; s.stageId=b.stageId; s.strategy=b.strategy; s.backend=b.backend; s.status=b.status;
    s.direction=b.direction;
    s.incumbent=b.incumbent; s.lowerBound=b.lowerBound; s.upperBound=b.upperBound;
    s.totalLowerBound=b.totalLowerBound; s.totalUpperBound=b.totalUpperBound;
    s.absoluteGap=b.absoluteGap; s.relativeGap=b.relativeGap;
    s.nodesCreated=b.nodesCreated; s.nodesSolved=b.nodesSolved; s.nodesSplit=b.nodesSplit;
    s.nodesPruned=b.nodesPruned; s.nodesInfeasible=b.nodesInfeasible; s.remainingNodes=b.remainingNodes;
    s.pricingCalls=b.pricingCalls; s.pricingStatistics=b.pricingStatistics; s.seconds=b.seconds; s.message=b.message;
    s.cutStatistics=b.cutStatistics;
    return s;
}
void solveLog(std::ostream* log, const BpResult& b, bool accepted) {
    auto out = textStream(); const auto& p = b.pricingStatistics;
    out << "SOLVE stage=" << b.stageId << " status=" << bpStatusName(b.status)
        << " executed=" << (accepted ? "true" : "false") << " lb=" << number(b.lowerBound)
        << " ub=" << number(b.upperBound) << " total_lb=" << number(b.totalLowerBound)
        << " total_ub=" << number(b.totalUpperBound) << " abs_gap=" << number(b.absoluteGap)
        << " rel_gap=" << number(b.relativeGap) << " candidate_route_cost="
        << number(b.incumbent ? std::optional<double>(b.incumbent->routeCost) : std::nullopt)
        << " candidate_total_cost=" << number(b.incumbent ? std::optional<double>(b.incumbent->totalPlannedCost) : std::nullopt)
        << " nodes_created=" << b.nodesCreated << " nodes_solved=" << b.nodesSolved << " nodes_split=" << b.nodesSplit
        << " nodes_pruned=" << b.nodesPruned << " nodes_infeasible=" << b.nodesInfeasible << " remaining_nodes=" << b.remainingNodes
        << " pricing_calls=" << b.pricingCalls << " labels=" << p.generatedLabels << " extended_labels=" << p.extendedLabels
        << " safe_arc_builds=" << p.safeArcBuilds << " safe_arc_work=" << p.safeArcWork
        << " safe_arcs_removed=" << p.safeArcsRemoved << " safe_arc_jumps=" << p.safeArcJumps
        << " safe_arc_fallbacks=" << p.safeArcFallbacks << " safe_arc_certificates=" << p.safeArcCertificates
        << " safe_arc_soft_stops=" << p.safeArcSoftStops << " safe_arc_seconds=" << p.safeArcSeconds
        << " light_calls=" << b.lightPricingCalls << " heavy_calls=" << b.heavyPricingCalls << " exact_calls=" << b.exactPricingCalls
        << " light_seconds=" << b.lightPricingSeconds << " heavy_seconds=" << b.heavyPricingSeconds << " exact_seconds=" << b.exactPricingSeconds
        << " light_columns=" << b.lightColumns << " heavy_columns=" << b.heavyColumns
        << " heuristic_batch_stops=" << p.heuristicBatchStops << " heuristic_escalations=" << b.heuristicEscalations
        << " heuristic_soft_limit_calls=" << b.heuristicProductiveSoftLimitCalls
        << " first_exact_seconds=" << number(b.firstExactSeconds)
        << " stabilized_calls=" << b.stabilizedPricingCalls << " stabilized_columns=" << b.stabilizedColumns
        << " stabilization_raw_retries=" << b.stabilizationRawRetries
        << " stabilization_rejected=" << b.stabilizationRejectedCandidates
        << " stabilization_seconds=" << b.stabilizationSeconds
        << " peak_labels=" << p.peakRetainedLabels << " dominance_checks=" << p.dominanceChecks
        << " bound_skips=" << p.boundSkips << " bucket_nodes=" << p.bucketNodes << " bucket_arcs=" << p.bucketArcs
        << " dependency_arcs=" << p.dependencyArcs << " scc_passes=" << p.sccPasses
        << " cross_bin_extensions=" << p.crossBinExtensions << " cross_bin_dominated=" << p.crossBinDominated
        << " graph_seconds=" << p.graphBuildSeconds << " search_seconds=" << p.searchSeconds
        << " pricing_direction=" << (b.direction==PricingDirection::Bidirectional?"bidirectional":"forward")
        << " forward_labels=" << p.forwardLabels << " backward_labels=" << p.backwardLabels
        << " backward_groups=" << p.backwardGroups << " backward_reuse_starts=" << p.backwardReuseStarts
        << " backward_cache_hits=" << p.backwardCacheHits << " backward_cache_skipped_arcs=" << p.backwardCacheSkippedArcs
        << " backward_cache_fallbacks=" << p.backwardCacheFallbacks
        << " join_checks=" << p.joinChecks << " feasible_joins=" << p.feasibleJoins
        << " join_duplicate_candidates=" << p.joinDuplicateCandidates
        << " heuristic_rc_duplicate_candidates=" << p.heuristicRcDuplicateCandidates
        << " forward_seconds=" << p.forwardSeconds << " backward_seconds=" << p.backwardSeconds << " join_seconds=" << p.joinSeconds
        << " graph_builds=" << p.graphBuilds << " cache_hits=" << p.graphCacheHits
        << " inherited_columns=" << b.inheritedColumns << " catalog_routes=" << b.catalogRoutes
        << " catalog_peak_routes=" << b.peakCatalogRoutes << " catalog_retired_routes=" << b.retiredCatalogRoutes
        << " cg_iterations=" << b.cgIterations << " added_columns=" << b.addedColumns
        << " lp_seconds=" << b.lpSeconds << " preparation_seconds=" << b.preparationSeconds
        << " first_incumbent_seconds=" << number(b.firstIncumbentSeconds)
        << " cg_integer_improvements=" << b.cgIntegerImprovements << " integer_check_seconds=" << b.integerCheckSeconds
        << " pool_calls=" << b.poolMipCalls << " pool_closure_calls=" << b.poolMipClosureCalls << " pool_witnesses=" << b.poolMipWitnesses
        << " pool_improvements=" << b.poolMipImprovements << " pool_seconds=" << b.poolMipSeconds
        << " pool_mip_seconds=" << b.poolMipMipSeconds << " first_pool_seconds=" << number(b.firstPoolMipSeconds)
        << " branch_probe_rounds=" << b.branchProbes.size() << " branch_probe_seconds=" << b.branchTestingSeconds
        << " lp_cold_builds=" << b.lpReuse.coldBuilds << " lp_clones=" << b.lpReuse.clonedModels
        << " lp_clone_fallbacks=" << b.lpReuse.cloneFallbacks << " lp_basis_restored=" << b.lpReuse.basisRestored
        << " lp_basis_rejected=" << b.lpReuse.basisRejected << " lp_columns_removed=" << b.lpReuse.removedColumns
        << " lp_model_seconds=" << b.lpReuse.modelSeconds << " lp_basis_seconds=" << b.lpReuse.basisSeconds
        << " lp_cleanup_seconds=" << b.lpReuse.cleanupSeconds << " lp_add_seconds=" << b.lpReuse.addColumnsSeconds
        << " lp_simplex_iterations=" << b.simplexIterations
        << " branch_history_hits=" << b.branchTesting.historyHits << " branch_history_samples=" << b.branchTesting.samples
        << " bkf_calls=" << b.branchTesting.bkfCalls << " bkf_adaptations=" << b.branchTesting.bkfAdaptations
        << " cut_calls=" << b.cutStatistics.calls << " cut_rounds=" << b.cutStatistics.rounds
        << " cut_work=" << b.cutStatistics.work << " cut_seconds=" << b.cutStatistics.seconds
        << " cut_rcc=" << b.cutStatistics.newRcc << " cut_lm=" << b.cutStatistics.newLm
        << " cut_memory_updates=" << b.cutStatistics.memoryUpdates << " cut_active_peak=" << b.cutStatistics.active
        << " cut_memory_peak=" << b.cutStatistics.maxMemory << " cut_soft_stops=" << b.cutStatistics.softStops
        << " cut_arc_memory_peak=" << b.cutStatistics.maxArcMemory
        << " cut_memory_reduction_attempts=" << b.cutStatistics.memoryReductionAttempts
        << " cut_memory_reductions=" << b.cutStatistics.memoryReductions
        << " cut_memory_entries_removed=" << b.cutStatistics.memoryEntriesRemoved
        << " cut_memory_reduction_work=" << b.cutStatistics.memoryReductionWork
        << " cut_memory_reduction_seconds=" << b.cutStatistics.memoryReductionSeconds
        << " cut_retirement_passes=" << b.cutStatistics.retirementPasses
        << " cut_retired_rcc=" << b.cutStatistics.retiredRcc << " cut_retired_lm=" << b.cutStatistics.retiredLm
        << " cut_observations=" << b.cutStatistics.managementObservations
        << " cut_management_work=" << b.cutStatistics.managementWork
        << " cut_management_seconds=" << b.cutStatistics.managementSeconds
        << " cut_union_checks=" << b.cutStatistics.unionChecks << " cut_union_kept=" << b.cutStatistics.unionKept
        << " seconds=" << b.seconds << " message=" << quoted(b.message) << '\n';
    writeSolverMetrics(out,b);
    for(std::size_t round=0;round<b.branchProbes.size();++round) {
        const auto& probe=b.branchProbes[round];
        out << "BRANCH_PROBE round=" << round << " seconds=" << probe.seconds
            << " completed_sides=" << probe.completedSides << " incomplete_sides=" << probe.incompleteSides
            << " lp_candidates=" << probe.choices[0].count << " heuristic_candidates=" << probe.choices[1].count
            << " exact_candidates=" << probe.choices[2].count << " cg_iterations=" << probe.cgIterations
            << " pricing_calls=" << probe.pricingCalls << " labels=" << probe.generatedLabels
            << " message=" << quoted(probe.message) << '\n';
    }
    for(const auto& node:b.nodes) for(const auto& it:node.iterations) if(it.poolMip) {
        const auto& m=*it.poolMip;
        out << "POOL_MIP stage=" << b.stageId << " node=" << node.context.nodeId << " iteration=" << it.iteration
            << " status=" << static_cast<int>(m.status) << " witness=" << it.poolMipWitnessFound
            << " improved=" << it.poolMipImproved << " columns=" << m.inputColumns
            << " eligible=" << m.eligibleColumns << " rejected=" << m.rejectedColumns
            << " duplicates=" << m.duplicateColumns << " seconds=" << m.seconds
            << " message=" << quoted(m.message) << '\n';
    }
    for(const auto& node:b.nodes) if(node.postCgPoolMip) {
        const auto& m=*node.postCgPoolMip;
        out << "POOL_MIP_CLOSURE stage=" << b.stageId << " node=" << node.context.nodeId
            << " status=" << static_cast<int>(m.status) << " witness=" << node.postCgPoolMipWitnessFound
            << " improved=" << node.postCgPoolMipImproved << " columns=" << m.inputColumns
            << " eligible=" << m.eligibleColumns << " rejected=" << m.rejectedColumns
            << " duplicates=" << m.duplicateColumns << " seconds=" << m.seconds
            << " message=" << quoted(m.message) << '\n';
    }
    if (b.incumbent) for (const auto& r : b.incumbent->routes) {
        out << "ROUTE stage=" << b.stageId << " start=" << r.startKey << " executed=" << (accepted ? "true" : "false")
            << " customers="; ids(out,r.customerSequence); out << '\n';
    }
    emit(log,out);
}
void summaryLog(std::ostream* log, const SimulationResult& r) {
    auto out = textStream();
    out << "SUMMARY status=" << simulationStatusName(r.status) << " complete="
        << (r.status == SimulationStatus::Completed ? "true" : "false")
        << " stage=" << r.finalState.stageId << " time=" << r.finalState.currentTime
        << " snapshot_status=" << simulationStatusName(r.finalState.status)
        << " actual_distance=" << r.finalState.cumulativeActualDistance
        << " served=" << r.finalState.servedCustomerIds.size() << " vehicles=" << r.finalState.vehicles.size()
        << " solve_calls=" << r.solves.size() << " seconds=" << r.seconds
        << " bp_status=" << (r.stoppedBp ? bpStatusName(r.stoppedBp->status) : "NA")
        << " message=" << quoted(r.message) << '\n'; emit(log,out);
}
void validateConversion(const BpResult& b, const StageSolution& s) {
    switch (b.status) {
        case BpStatus::Optimal: require(s.status==SolveStatus::Optimal,"BP Optimal result failed conversion"); break;
        case BpStatus::Infeasible: require(s.status==SolveStatus::Infeasible,"BP Infeasible result failed conversion"); break;
        case BpStatus::TimeLimit:
            require(s.status==(b.incumbent ? SolveStatus::TimeLimitWithSolution : SolveStatus::TimeLimitWithoutSolution),
                    "BP TimeLimit result failed conversion"); break;
        case BpStatus::NodeLimit: case BpStatus::ResourceLimit: case BpStatus::IterationLimit:
        case BpStatus::NumericalUnresolved: case BpStatus::Error: case BpStatus::CutoffReached:
            require(s.status==SolveStatus::Error,"BP error result failed conversion"); break;
        default: throw std::runtime_error("unknown BP status");
    }
}
}
const char* simulationStatusName(SimulationStatus s) {
    switch(s) {
        case SimulationStatus::Running:return "Running";
        case SimulationStatus::Completed:return "Completed";
        case SimulationStatus::StoppedInfeasible:return "StoppedInfeasible";
        case SimulationStatus::StoppedTimeLimit:return "StoppedTimeLimit";
        default:return "StoppedError";
    }
}
int simulationExitCode(const SimulationResult& r) {
    if (r.status==SimulationStatus::Completed) return 0;
    if (r.status==SimulationStatus::StoppedInfeasible) return 3;
    if (r.status==SimulationStatus::StoppedTimeLimit) return 4;
    if (r.stoppedByBp && (*r.stoppedByBp==BpStatus::NodeLimit || *r.stoppedByBp==BpStatus::ResourceLimit
                         || *r.stoppedByBp==BpStatus::IterationLimit)) return 5;
    return 1;
}
SimulationResult DVRP_SimulationController::run(DynamicController dynamic, const BpOptions& options, std::ostream* log,bool initialLm) const {
    return SimulationDetail::runWithSolver(std::move(dynamic),options,
        [](const StageProblem& s,const BpOptions& o) { return DVRP_BpController{}.solve(s,o); },log,initialLm);
}
SimulationResult SimulationDetail::runWithSolver(DynamicController dynamic, const BpOptions& options,
                                                 const StageSolver& solve, std::ostream* log,bool initialLm) {
    const auto began = Clock::now(); SimulationResult result;
    const BpOptions fixedOptions = options; // No cross-stage options mutation.
    std::optional<StageProblem> stage;
    std::optional<BpResult> bp;
    static_assert(std::is_nothrow_move_assignable_v<DynamicController>);
    try {
        const auto initial = dynamic.state();
        require(initial.status==SimulationStatus::Running && initial.awaitingSolution && initial.stageId==0
                && initial.currentTime==0 && dynamic.records().empty(),"simulation requires a fresh dynamic controller");
        require(bool(solve),"missing stage solver");
        runLog(log,fixedOptions);
        for (;;) {
            stage = dynamic.buildStageProblem(); const auto next = dynamic.nextEventTime();
            stageLog(log,*stage,next);
            if(initialLm || fixedOptions.nodeCg.cuts.lm.mixedOnly)
                bp = solve(*stage,stageOptions(fixedOptions,*stage,initialLm,log));
            else bp = solve(*stage,fixedOptions);
            result.solves.push_back(summarize(*bp));
            require(bp->stageId==stage->stageId && bp->strategy==fixedOptions.strategy
                    && bp->backend==fixedOptions.nodeCg.pricing.backend && bp->direction==fixedOptions.nodeCg.pricing.direction,"BP result identity mismatch");
            const auto solution = toStageSolution(*bp); validateConversion(*bp,solution);
            auto pending = dynamic;
            pending.acceptSolution(solution);
            const bool accepted = bp->status==BpStatus::Optimal;
            if (accepted) {
                const auto records = pending.records(); const auto& record = records.back();
                require(bp->incumbent && record.executed && near(record.routeCost,bp->incumbent->routeCost)
                        && near(record.totalPlannedCost,bp->incumbent->totalPlannedCost),"dynamic/BP cost mismatch");
            }
            solveLog(log,*bp,accepted);
            dynamic = std::move(pending);
            result.solves.back().accepted = accepted;
            if (!accepted) {
                result.status = dynamic.state().status; result.stoppedByBp = bp->status;
                result.message = solution.message; break;
            }
            const auto before = dynamic.state(); pending = dynamic;
            if (next) pending.advanceTo(*next); else pending.finish();
            const auto after = pending.state();
            require(std::isfinite(after.cumulativeActualDistance) && after.cumulativeActualDistance>=before.cumulativeActualDistance
                    && std::isfinite(after.currentTime) && after.currentTime>=before.currentTime,"invalid actual distance/time accounting");
            auto out = textStream();
            out << "ADVANCE stage=" << stage->stageId << " operation=" << (next ? "event" : "finish")
                << " from=" << before.currentTime << " to=" << after.currentTime
                << " distance=" << after.cumulativeActualDistance-before.cumulativeActualDistance
                << " cumulative=" << after.cumulativeActualDistance << '\n'; emit(log,out);
            dynamic = std::move(pending);
            bp.reset();
            if (!next) {
                require(after.status==SimulationStatus::Completed,"finish did not complete simulation");
                result.status=SimulationStatus::Completed;
                result.message="all disclosure stages accepted and all vehicles returned; not a clairvoyant global optimum";
                break;
            }
        }
    } catch (const std::exception& e) {
        result.status=SimulationStatus::StoppedError; result.stoppedByBp.reset(); result.message=e.what();
    } catch (...) {
        result.status=SimulationStatus::StoppedError; result.stoppedByBp.reset(); result.message="unknown simulation exception";
    }
    result.finalState=dynamic.state(); result.stages=dynamic.records();
    if (result.status!=SimulationStatus::Completed) { result.stoppedStage=stage; result.stoppedBp=std::move(bp); }
    result.seconds=std::chrono::duration<double>(Clock::now()-began).count();
    try { summaryLog(log,result); }
    catch (...) {
        result.status=SimulationStatus::StoppedError; result.stoppedByBp.reset();
        result.message += "; final summary output failed";
        if (!result.stoppedStage) result.stoppedStage=std::move(stage);
    }
    return result;
}
}
