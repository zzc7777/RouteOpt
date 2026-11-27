/* DVRP adaptation of RouteOpt (Copyright (c) 2025 Zhengzhong (Ricky) You).
 * License: GPL-3.0. Root LP orchestration, not a branch-and-price tree. */
#ifndef ROUTEOPT_DVRP_ROOT_CG_CONTROLLER_HPP
#define ROUTEOPT_DVRP_ROOT_CG_CONTROLLER_HPP

#include "pricing_controller.hpp"
#include "rmp_controller.hpp"
#include "node_state.hpp"

namespace RouteOpt::Application::DVRP {
    enum class RootCgStatus {
        LpConverged, LpInfeasible, TimeLimit, ResourceLimit,
        IterationLimit, NumericalUnresolved, Error
    };
    enum class CutMode { Off, Rcc, LmSrc, Both };
    enum class CutScope { RootOnly, EveryNode };
    struct CutOptions {
        CutMode mode{CutMode::Off};
        CutScope scope{CutScope::RootOnly};
        std::size_t maxRounds{3}, maxUpdatesPerRound{8}, maxWorkPerNode{2000000};
        std::size_t maxLibraryBytes{64*1024*1024};
        Cuts::RccSeparationOptions rcc;
        Cuts::LmSrcSeparationOptions lm;
    };
    struct CutRunStatistics {
        std::size_t calls{}, rounds{}, work{}, softStops{}, skipped{};
        std::size_t newRcc{}, newLm{}, memoryUpdates{}, inherited{}, active{}, maxMemory{};
        double seconds{}; // Separation plus commit validation, not rebuilding/pricing.
    };
    struct CutRoundRecord {
        Cuts::CutFamily family{Cuts::CutFamily::Rcc};
        Cuts::SeparationStatus status{Cuts::SeparationStatus::Error};
        std::size_t oldRevision{}, newRevision{}, updates{}, work{};
        std::size_t planningWork{}, discoveryLimit{}, discoveryWork{}, commitReserve{}, commitWork{};
        double seconds{};
        std::string message;
    };
    struct RootCgOptions {
        explicit RootCgOptions(PricingBackend backend) { pricing.backend = backend; }
        double timeLimitSeconds{60};
        std::size_t maxIterations{10000}; // Counts LP solves, including Phase-I.
        NgOptions ng;
        CutOptions cuts;
        RmpOptions rmp;
        PricingOptions pricing;
        bool addInitialRoutes{true};
        double absoluteGapTolerance{1e-6}, relativeGapTolerance{1e-8};
        bool useHeuristicPricing{false}; // BP opts in; standalone root/exact oracle API stays unchanged.
        double lightTimeLimitSeconds{0.25}, heavyTimeLimitSeconds{1};
        std::size_t lightMaxLabels{5000}, heavyMaxLabels{20000};
        std::vector<std::vector<int>> manualRccSets; // C0 root/node experiments, original IDs. Empty = OFF.
    };
    struct RootCgBound {
        std::size_t stageId{}, modelRevision{}, rowCount{}; // rowCount = RHS-one equality count, NOT all rows.
        RmpPhase phase{RmpPhase::Feasibility};
        double dualSum{}, minimumReducedCost{}; // delta includes 0 and Phase-I artificials.
        double rcRoundingGuard{}, sumRoundingGuard{};
        double lowerBound{}, rmpObjective{}, gap{};
        std::optional<double> totalLowerBound, totalRmpObjective; // Cost phase only.
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const CutState> cuts;
    };
    struct RootCgSnapshot {
        RmpLpResult lp;
        std::vector<RmpColumn> columns; // lambda[id] belongs to THIS snapshot, not a newer pool.
        std::optional<RootCgBound> bound;
    };
    struct RootCgIteration {
        std::size_t iteration{}, stageId{}, modelRevision{};
        std::size_t columnsBefore{}, columnsAfter{}, addedColumns{};
        RmpPhase phase{RmpPhase::Feasibility};
        RmpLpStatus lpStatus{RmpLpStatus::Error};
        std::optional<PricingStatus> pricingStatus;
        std::optional<double> objective, artificialSum;
        std::map<int, std::optional<double>> minimumReducedCosts;
        std::optional<RootCgBound> bound;
        double lpTimeLimit{}, pricingTimeLimit{}, lpSeconds{}, pricingSeconds{}, elapsedSeconds{};
        std::string action;
        std::size_t nodeId{};
        std::optional<PricingStatistics> pricingStatistics; // Empty when pricing was not called.
        PricingLevel pricingLevel{PricingLevel::Exact};
        PricingDirection pricingDirection{PricingDirection::Forward};
        std::size_t ngMaxNeighborhood{}, ngPositiveRepeatedColumns{}, ngBranchRows{};
        RmpReadStatistics rmpData;
        double registrationSeconds{}, snapshotSeconds{};
        std::size_t registeredColumns{}, copiedSnapshotColumns{}; // Actual inputs/copies in this iteration.
    };
    struct RootCgResult {
        std::size_t stageId{};
        PricingBackend backend{PricingBackend::PlainLabeling};
        PricingDirection direction{PricingDirection::Forward};
        RootCgStatus status{RootCgStatus::Error};
        std::optional<RootCgSnapshot> snapshot;
        std::vector<RootCgIteration> iterations;
        std::vector<RouteId> inheritableRoutes;
        std::size_t inheritedColumns{};
        std::shared_ptr<const NgState> ng;
        std::size_t ngAugmentations{}, ngMandatoryAugmentations{}, ngFullFallbacks{}, ngFilteredColumns{};
        std::optional<double> retainedLowerBound; // Valid scalar across monotone ng rebuilds, never closure evidence.
        double seconds{};
        std::string message;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const CutState> cuts;
        CutRunStatistics cutStatistics;
        std::vector<CutRoundRecord> cutRounds;
    };
    class DVRP_NodeSolver {
    public:
        RootCgResult solve(StageSolveSession&,const NodeState&,const RootCgOptions&) const;
    };
    class DVRP_RootCgController {
    public:
        RootCgResult solve(const StageProblem& stage, const RootCgOptions& options) const;
        RootCgResult solve(const StageProblem& stage, const BranchContext& context, const RootCgOptions& options) const;
    };
}
#endif
