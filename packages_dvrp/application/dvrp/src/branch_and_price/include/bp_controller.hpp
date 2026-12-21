/* DVRP adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. Single-stage BP, no dynamic simulation or CLI. */
#ifndef ROUTEOPT_DVRP_BP_CONTROLLER_HPP
#define ROUTEOPT_DVRP_BP_CONTROLLER_HPP
#include "root_cg_controller.hpp"
#include "branch_probe.hpp"
#include "node_enumeration.hpp"

namespace RouteOpt::Application::DVRP {
enum class BpStatus { Optimal, Infeasible, TimeLimit, NodeLimit, ResourceLimit,
                      IterationLimit, NumericalUnresolved, Error, CutoffReached };
struct BpOptions {
    BpOptions(BranchStrategy strategy, PricingBackend backend) : strategy(strategy), nodeCg(backend) { nodeCg.pricing.maxNegativeRoutesPerStart=16; nodeCg.useHeuristicPricing=true; }
    BranchStrategy strategy;
    RootCgOptions nodeCg;
    double timeLimitSeconds{60};
    // Search only needs solutions strictly below this ROUTE-cost threshold.
    // It is not a feasible incumbent, does not include fixedCostAfterTau, and
    // must never become upperBound or be passed to dynamic dispatch as a route.
    std::optional<double> searchCutoff;
    bool inheritParentRoutes{true};
    std::size_t maxCatalogRoutes{100000};
    std::size_t maxNodes{10000}; // Started node CG calls; bound-only pruning does not count.
    BranchTestingOptions branchTesting; // A09 opt-in; does not change mathematical partitions.
    EnumerationOptions enumeration; // Complete improvement domain, not heuristic pool closure.
};
enum class IntegerRecoveryStatus { Recovered, NotRecovered, NumericalUnresolved, Error };
struct IntegerRecoveryResult {
    IntegerRecoveryStatus status{IntegerRecoveryStatus::Error};
    std::optional<IntegerWitness> witness;
    std::string message;
};
struct BpNodeRecord {
    BranchContext context;
    std::optional<std::size_t> parentId;
    std::optional<bool> incomingSide; // Actual side at the parent; never inferred from the node ID.
    std::size_t depth{};
    double inheritedLowerBound{};
    // Tree ledger before startNext(), not the selected node's LP objective.
    std::optional<double> entryGlobalLowerBound,entryUpperBound;
    // A scalar observation, not another owner of the route witness. The
    // stage clock records acceptance, which may follow discovery by a probe.
    struct UpperChange { double seconds,routeCost;std::string source; };
    std::vector<UpperChange> upperChanges;
    std::optional<double> nodeLowerBound, lpObjective, incumbentCost;
    std::optional<RootCgStatus> cgStatus;
    bool rootNgPreprocessStarted{};
    std::optional<BranchCandidate> candidate;
    std::optional<std::size_t> probeIndex;
    std::vector<RootCgIteration> iterations;
    CutRunStatistics cutStatistics;
    LpReuseStatistics lpReuse;
    std::vector<CutRoundRecord> cutRounds;
    std::shared_ptr<const CutState> inheritedCuts, cuts;
    std::string action;
    double seconds{};
    std::optional<EnumerationStatus> enumerationStatus;
    std::size_t enumeratedRoutes{};
    std::size_t enumerationLabels{}, enumerationJoins{}, enumerationCandidates{};
    std::size_t completionLabels{}, completionChecks{}, completionPrunes{};
    std::size_t reusedLabels{};
    const char* enumerationStep{"start"};
    double routeEnumerationSeconds{}, finalMipSeconds{}, finalSolverSeconds{};
    std::size_t recoveredRows{};
    std::size_t inspectionRounds{},inspectionAdded{},inspectionFixed{};
    double enumerationThreshold{};
    double enumerationSeconds{};
    // Mature restricted pool after this node's CG closure. This is still an
    // upper-bound heuristic, not the complete-enumeration final MIP certificate.
    std::optional<PoolMipResult> postCgPoolMip;
    bool postCgPoolMipWitnessFound{}, postCgPoolMipImproved{};
};
struct BpResult {
    std::size_t stageId{};
    BranchStrategy strategy{BranchStrategy::None};
    PricingBackend backend{PricingBackend::PlainLabeling};
    PricingDirection direction{PricingDirection::Forward};
    BpStatus status{BpStatus::Error};
    std::optional<IntegerWitness> incumbent;
    std::optional<double> firstIncumbentSeconds; // Stage clock, verified discovery (not node return time).
    std::size_t cgIntegerImprovements{}; // Sum of node-local improvements, not global UB updates.
    double integerCheckSeconds{};
    std::size_t poolMipCalls{}, poolMipWitnesses{}, poolMipImprovements{};
    std::size_t poolMipClosureCalls{}; // Subset of poolMipCalls; shares all A05 budgets.
    double poolMipSeconds{}, poolMipMipSeconds{};
    std::optional<double> firstPoolMipSeconds; // Verified pool witness; not full optimality.
    std::optional<double> lowerBound, upperBound, totalLowerBound, totalUpperBound, absoluteGap, relativeGap;
    double absoluteGapTolerance{1e-6}, relativeGapTolerance{1e-8};
    std::size_t nodesCreated{}, nodesSolved{}, nodesSplit{}, nodesPruned{}, nodesInfeasible{}, remainingNodes{};
    std::optional<double> searchCutoff;
    std::size_t cutoffPrunedNodes{}; // Closed by a certified bound, not infeasibility.
    std::size_t pricingCalls{};
    std::size_t lightPricingCalls{},heavyPricingCalls{},exactPricingCalls{};
    std::size_t lightColumns{},heavyColumns{},heuristicEscalations{},heuristicProductiveSoftLimitCalls{};
    std::optional<double> firstExactSeconds; // Stage clock; first EXACT starts, not completion/proof.
    std::size_t stabilizedPricingCalls{}, stabilizedColumns{}, stabilizationRawRetries{}, stabilizationRejectedCandidates{};
    double stabilizationSeconds{};
    double lightPricingSeconds{},heavyPricingSeconds{},exactPricingSeconds{};
    PricingStatistics pricingStatistics;
    SolverResourceStatistics solverResources;
    std::size_t inheritedColumns{}, catalogRoutes{}, stagePreparations{};
    std::size_t peakCatalogRoutes{},retiredCatalogRoutes{};
    std::size_t cgIterations{}, addedColumns{};
    std::size_t ngAugmentations{},ngMandatoryAugmentations{},ngFullFallbacks{},ngFilteredColumns{};
    std::size_t ngReductions{},ngMemoryEntriesRemoved{},ngRollbacks{},ngRecoveryRounds{};
    double lpSeconds{}, preparationSeconds{};
    LpReuseStatistics lpReuse;
    std::size_t simplexIterations{};
    CutRunStatistics cutStatistics; // active/maxMemory are per-node peaks; other counters are totals.
    std::vector<BpNodeRecord> nodes;
    std::optional<BranchContext> stoppedNode;
    BranchTestingStatistics branchTesting;
    std::vector<BranchProbeReport> branchProbes;
    double branchTestingSeconds{}; // Charged to the same stage clock; separate from formal node CG.
    std::size_t enumerationCalls{}, enumerationCompletions{}, enumerationClosedNodes{}, enumerationRoutes{};
    std::size_t enumerationLabels{}, enumerationFixedArcs{}, enumerationJoinChecks{}, enumerationBoundPrunes{};
    double enumerationSeconds{};
    double seconds{};
    std::string message;
};
IntegerWitness validateIntegerRoutes(const StageProblem&, const BranchContext&, const std::vector<StageRoute>&);
IntegerRecoveryResult recoverIntegerRoutes(const StageProblem&, const RootCgResult&, const BranchSelection&);
StageSolution toStageSolution(const BpResult&);
const char* bpStatusName(BpStatus);
class DVRP_BpController {
public:
    BpResult solve(const StageProblem&, const BpOptions&) const;
private:
    static IntegerRecoveryResult recoverCurrent(const StageProblem&,const RootCgResult&,const BranchSelection&);
};
// Shared value checks, not a solver injection interface.
namespace BpDetail {
    void validateStage(const StageProblem&);
    void validateConverged(const StageProblem&, const RootCgResult&);
}
}
#endif
