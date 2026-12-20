/* DVRP adaptation of RouteOpt (Copyright (c) 2025 Zhengzhong (Ricky) You).
 * License: GPL-3.0. Root LP orchestration, not a branch-and-price tree. */
#ifndef ROUTEOPT_DVRP_ROOT_CG_CONTROLLER_HPP
#define ROUTEOPT_DVRP_ROOT_CG_CONTROLLER_HPP

#include "pricing_controller.hpp"
#include "branching.hpp"
#include "rmp_controller.hpp"
#include "node_state.hpp"
#include "integer_witness.hpp"
#include "pool_mip.hpp"
#include <string_view>
#include <map>

namespace RouteOpt::Application::DVRP {
    enum class RootCgStatus {
        LpConverged, LpInfeasible, TimeLimit, ResourceLimit,
        IterationLimit, NumericalUnresolved, Error, HeuristicProbeFinished, IntegerGapClosed
    };
    enum class CutMode { Off, Rcc, LmSrc, Both };
    enum class CutScope { RootOnly, EveryNode };
    struct CutManagementOptions {
        bool enabled{true}; // Only within enabled cut mode/scope; false reproduces append-only scheduling.
        std::size_t inactiveClosures{2}, maxRemovalsPerNode{4};
        double dualTolerance{1e-9}, slackTolerance{1e-6};
        bool recheckLmUnion{false}; // Temporary per-start union for near-zero-dual retirement only.
    };
    // Optional root-only experiment. These are hard ceilings, not a promise to
    // consume every round. Descendants retain the ordinary per-node budgets.
    struct RootCutScheduleOptions {
        bool enabled{false};
        std::size_t maxRounds{12}, maxUpdatesPerRound{32}, maxWorkPerNode{20000000};
        std::size_t maxActiveRcc{64}, maxActiveLm{128}, maxLmStatesPerCustomer{24};
        std::size_t minimumRounds{2}, stagnantRounds{2};
        double minimumRelativeGain{1e-4}, maxRepricingSeconds{10};
    };
    struct CutOptions {
        CutMode mode{CutMode::Off};
        CutScope scope{CutScope::RootOnly};
        std::size_t maxRounds{3}, maxUpdatesPerRound{8}, maxWorkPerNode{2000000};
        std::size_t maxLibraryBytes{64*1024*1024};
        Cuts::RccSeparationOptions rcc;
        Cuts::LmSrcSeparationOptions lm;
        CutManagementOptions management;
        RootCutScheduleOptions rootSchedule;
        bool routeoptSchedule{false}; // call_cutting.cpp control flow; legacy budgets stay available.
        double nodeMemoryPricingSeconds{6}, arcMemoryPricingSeconds{10};
    };
    enum class CutStopReason { None, RoundLimit, WorkLimit, UpdatesDisabled,
        BoundTailOff, RepricingCost, NoUsableCandidate, IntegerGapClosed, CutRoundRollback, IncompleteSeparation };
    struct CutLoopState {
        bool initialized{}, rank1Phase{}, arcMemory{}, stopped{};
        std::size_t tailCounter{};
        double maxRepricingSeconds{}, branchImprovement{};
        // One submission may include both families and undergo several domain rebuilds.
        std::size_t pendingBegin{};
        std::shared_ptr<const CutState> pendingCuts;
        // Empty for shared memory and single-start stages. In C the aggregate
        // flag above governs only global cut-loop tail-off (all starts arc).
        std::map<int,Cuts::LmMemoryMode> startModes;
        void refreshArcPhase() {
            if(startModes.empty())return;
            arcMemory=true;
            for(const auto& entry:startModes)
                if(entry.second==Cuts::LmMemoryMode::Node){arcMemory=false;break;}
        }
    };
    struct CutRunStatistics {
        std::size_t calls{}, rounds{}, work{}, softStops{}, skipped{};
        std::size_t newRcc{}, newLm{}, memoryUpdates{}, inherited{}, active{}, maxMemory{};
        double seconds{}; // Separation plus commit validation, not rebuilding/pricing.
        std::size_t managementObservations{}, managementWork{}, retirementPasses{}, retiredRcc{}, retiredLm{};
        std::size_t managementQuotaHits{}, managementCandidates{};
        double managementSeconds{}; // Also included in seconds; work is included in work above.
        std::size_t memoryReductionAttempts{}, memoryReductions{}, memoryEntriesRemoved{}, memoryReductionWork{};
        std::size_t maxArcMemory{}; // Edge count; do not compare with node-memory cardinality.
        double memoryReductionSeconds{};
        // Per-node diagnostics. The aggregate BP statistics do not combine
        // terminal reasons belonging to different nodes.
        CutStopReason stopReason{CutStopReason::None};
        bool rootScheduleUsed{};
        std::size_t arcConversions{}, roundRollbacks{};
        std::size_t unionChecks{}, unionKept{}; // Completed row inspections, not distinct cut IDs.
    };
    struct CutRoundRecord {
        Cuts::CutFamily family{Cuts::CutFamily::Rcc};
        Cuts::SeparationStatus status{Cuts::SeparationStatus::Error};
        std::size_t oldRevision{}, newRevision{}, updates{}, work{};
        std::size_t logicalRound{};
        std::optional<std::size_t> pricedRevision;
        bool resetBaseline{}, rolledBack{};
        std::size_t planningWork{}, discoveryLimit{}, discoveryWork{}, commitReserve{}, commitWork{};
        double seconds{};
        std::string message;
        std::size_t activeRccBefore{}, activeLmBefore{}, candidateCount{};
        std::size_t effectiveMaxRounds{}, effectiveMaxWork{}, effectiveMaxUpdates{};
        std::size_t effectiveMaxActiveRcc{}, effectiveMaxActiveLm{}, effectiveStatesPerCustomer{};
        Cuts::SeparationStatistics discovery;
        std::optional<double> boundBefore, boundAfter, repricingSeconds;
        std::optional<std::size_t> referenceBeforeRetirement; // Older revision, not proof on oldRevision.
        double cgWorkSecondsBefore{}; // Sum of measured LP/pricing work, not wall time.
        std::optional<double> averageRouteLength;
        std::optional<Cuts::LmMemoryMode> separationMemory;
        std::map<int,Cuts::LmMemoryMode> separationByStart;
    };
    struct EarlySupplyOptions {
        bool enabled{true}; // Only with useHeuristicPricing; false restores legacy escalation.
        bool stopAfterBatch{false}; // Independent heuristic early-stop experiment; Exact ignores it.
        bool restartAfterExact{false}; // Cost/Full only: resume quota-deferred heuristics after real EXACT supply.
        std::size_t maxProductiveSoftLimitRoundsPerLevel{32}; // Per Phase/domain/level, productive soft-limit calls only.
    };
    struct DualStabilizationOptions {
        bool enabled{false}; // Cost heuristics only; raw RMP/EXACT proofs remain untouched.
        double centerWeight{0.5}; // [0,1); zero restores raw search.
        std::size_t maxConsecutiveRounds{8}; // Periodically refresh with the raw dual.
    };
    struct RootCgOptions {
        explicit RootCgOptions(PricingBackend backend) { pricing.backend = backend; }
        double timeLimitSeconds{60};
        std::size_t maxIterations{10000}; // Counts LP solves, including Phase-I.
        NgOptions ng;
        CutOptions cuts;
        RmpOptions rmp;
        LpReuseOptions lpReuse; // A10, off by default; model/basis are never closure certificates.
        PricingOptions pricing;
        // Optional CG-only supply cap. Nullopt inherits pricing's common cap;
        // changing it never permits Exact to stop before its full-domain proof.
        std::optional<std::size_t> exactMaxNegativeRoutesPerStart;
        bool addInitialRoutes{true};
        double absoluteGapTolerance{1e-6}, relativeGapTolerance{1e-8};
        bool useHeuristicPricing{false}; // BP opts in; standalone root/exact oracle API stays unchanged.
        bool routeoptSchedule{false}; // Natural supply / original LP-column exits, not 32 soft rounds.
        bool softBox{false}; // RouteOpt bounded perturbation columns, not dual averaging.
        bool routeoptColumnLifecycle{false}; // Repeated LP cleanup; catalog only at closed-node export.
        bool inPlaceDomainUpdates{true}; // False is the cold-update correctness control.
        double lightTimeLimitSeconds{0.25}, heavyTimeLimitSeconds{1};
        std::size_t lightMaxLabels{5000}, heavyMaxLabels{20000};
        EarlySupplyOptions earlySupply;
        DualStabilizationOptions stabilization;
        PoolMipOptions poolMip; // Optional, separate restricted MIP; never a node lower-bound proof.
        std::shared_ptr<const IntegerWitness> stageIncumbent; // Optional global UB; rechecked against the stage, not this node's branches.
        std::vector<std::vector<int>> manualRccSets; // C0 root/node experiments, original IDs. Empty = OFF.
    };
    struct RootCgBound {
        std::size_t stageId{}, modelRevision{}, rowCount{}; // rowCount = RHS-one equality count, NOT all rows.
        RmpPhase phase{RmpPhase::Feasibility};
        double dualSum{}, minimumReducedCost{}; // delta includes 0 and Phase-I artificials.
        double rcRoundingGuard{}, sumRoundingGuard{};
        double lowerBound{}, rmpObjective{}, gap{};
        std::optional<double> totalLowerBound, totalRmpObjective; // Cost phase only.
        // Integer route domain only: excludes fixedCostAfterTau, never an LP certificate.
        [[nodiscard]] double integerRouteLowerBound(const StageProblem&) const;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const CutState> cuts;
    };
    struct RootCgSnapshot {
        RmpLpResult lp;
        std::vector<RmpColumn> columns; // lambda[id] belongs to THIS snapshot, not a newer pool.
        std::optional<RootCgBound> bound;
        // Owned by this solve only. updateSnapshot replaces the whole snapshot
        // on every reoptimize, even when the model revision did not change.
        std::optional<BranchSelection> branchSelection{};
    };
    // Why the current pricing pass began. The action at its end can start
    // a different pass; it does not describe the columns just generated.
    enum class RootPricingWork {
        Initial, NgRecovery, NgStrengthen, NgMandatory, NgRollback, CutRcc,
        CutRank1, CutArc, Retirement, CutShrink, CutRollback, CapacityRepair
    };
    struct RootCgIteration {
        std::size_t iteration{}, stageId{}, modelRevision{};
        std::size_t columnsBefore{}, columnsAfter{}, addedColumns{}, removedColumns{};
        RmpPhase phase{RmpPhase::Feasibility};
        RmpLpStatus lpStatus{RmpLpStatus::Error};
        std::optional<PricingStatus> pricingStatus;
        std::optional<double> objective, artificialSum;
        bool softBoxActive{}, relaxedCapacity{};
        double softBoxMass{};
        std::map<int, std::optional<double>> minimumReducedCosts;
        std::optional<RootCgBound> bound;
        double lpTimeLimit{}, pricingTimeLimit{}, lpSeconds{}, pricingSeconds{}, elapsedSeconds{};
        RmpLpMethod requestedLpMethod{RmpLpMethod::Configured};
        std::string action;
        std::size_t nodeId{};
        std::optional<PricingStatistics> pricingStatistics; // Empty when pricing was not called.
        PricingLevel pricingLevel{PricingLevel::Exact};
        RootPricingWork pricingWork{RootPricingWork::Initial};
        std::size_t pricingBatchSize{}; // Actual per-start cap; zero if pricing was not invoked.
        std::optional<double> pricingStartedSeconds; // Node CG clock, including incomplete calls.
        std::size_t heuristicCandidates{}, heuristicProductiveRounds{}, heuristicProductiveSoftLimitRounds{};
        std::string heuristicEscalationReason; // Empty when staying at this level.
        bool heuristicRestartedAfterExact{};
        std::string heuristicRestartReason; // Nonempty only when a quota-deferred cycle is consumed.
        bool stabilizedPricing{}, stabilizationRawRetry{};
        std::size_t stabilizationRejectedCandidates{};
        double stabilizationSeconds{}; // Mixing plus raw re-scoring; outside pricingSeconds.
        PricingDirection pricingDirection{PricingDirection::Forward};
        std::size_t ngMaxNeighborhood{}, ngPositiveRepeatedColumns{}, ngBranchRows{};
        bool ngMemoryReduced{}, ngRolledBack{}, ngRecovery{};
        // Literal describing a finished adaptive pass. No stop decision is
        // inferred from an incomplete LP or from the next pricing phase.
        std::string_view ngDecision{};
        bool ngNoSuccessor{};
        double ngPassSeconds{},ngReferenceSeconds{};
        RmpReadStatistics rmpData;
        double registrationSeconds{}, snapshotSeconds{};
        std::size_t registeredColumns{}, copiedSnapshotColumns{}; // Actual inputs/copies in this iteration.
        std::optional<double> integerRouteCost; // Verified proposal from this LP, not its objective or a bound.
        bool integerImproved{};
        double integerCheckSeconds{};
        std::optional<PoolMipResult> poolMip; // Diagnostics only; witness is moved to the node result.
        bool poolMipWitnessFound{}, poolMipImproved{};
        std::optional<double> poolMipFoundSeconds; // Node clock after independent verification.
        std::vector<Cuts::CutId> retiredCutIds;
        bool domainUpdatedInPlace{};
        std::string domainFallbackReason;
    };
    struct RootCgResult {
        std::shared_ptr<const StageData> data; // Immutable certificate identity; a stageId alone is not sufficient.
        std::size_t stageId{};
        PricingBackend backend{PricingBackend::PlainLabeling};
        PricingDirection direction{PricingDirection::Forward};
        RootCgStatus status{RootCgStatus::Error};
        std::optional<RootCgSnapshot> snapshot;
        std::optional<IntegerWitness> incumbent; // Owned real routes survive later LPs and model rebuilds.
        std::optional<double> firstIntegerSeconds; // Since this node CG began, after independent verification.
        std::optional<double> firstExactSeconds; // Since node CG began, before the first EXACT call.
        std::vector<RootCgIteration> iterations;
        std::vector<RouteId> inheritableRoutes;
        std::size_t inheritedColumns{};
        std::shared_ptr<const NgState> ng;
        bool rootNode{}, rootNgPreprocessStarted{};
        std::size_t ngAugmentations{}, ngMandatoryAugmentations{}, ngFullFallbacks{}, ngFilteredColumns{};
        std::size_t ngReductions{}, ngMemoryEntriesRemoved{}, ngRollbacks{}, ngRecoveryRounds{};
        std::optional<double> retainedLowerBound; // Valid INTEGER-domain bound across ng/cut rebuilds, never current-LP closure evidence.
        std::optional<double> pruningUpperBound; // Verified GLOBAL stage UB, not a node-local feasible route.
        double seconds{};
        std::string message;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const CutState> cuts;
        CutRunStatistics cutStatistics;
        std::vector<CutRoundRecord> cutRounds;
        CutActivityState cutActivity;
        CutLoopState cutLoop;
        std::shared_ptr<const RmpBasisSnapshot> basis;
        std::optional<std::size_t> modelToken;
        LpReuseStatistics lpReuse;
    };
    class DVRP_NodeSolver {
    public:
        enum class Mode { Full, HeuristicProbe }; // Probe stops BEFORE EXACT; never supplies a closure certificate.
        RootCgResult solve(StageSolveSession&,const NodeState&,const RootCgOptions&,Mode=Mode::Full) const;
    };
    class DVRP_RootCgController {
    public:
        RootCgResult solve(const StageProblem& stage, const RootCgOptions& options) const;
        RootCgResult solve(const StageProblem& stage, const BranchContext& context, const RootCgOptions& options) const;
    };
}
#endif
