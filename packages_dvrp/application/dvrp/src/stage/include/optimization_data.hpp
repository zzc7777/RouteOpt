/* Shared optimization value contracts. RouteOpt GPL-3.0. */
#ifndef ROUTEOPT_DVRP_OPTIMIZATION_DATA_HPP
#define ROUTEOPT_DVRP_OPTIMIZATION_DATA_HPP
#include "stage_data.hpp"
#include "branching.hpp"
#include "ng_route.hpp"
#include "cut_data.hpp"
#include <map>
#include <optional>
#include <utility>
namespace RouteOpt::Application::DVRP {
    struct CutState {
        std::shared_ptr<const StageData> data;
        std::vector<Cuts::CutDefinition> definitions;
        std::size_t revision{};
    };
    // Heuristic activity evidence only; never an LP closure certificate.
    // Value-copied to children. A changed memory or a new CutId starts at zero.
    struct CutActivityState {
        std::shared_ptr<const CutState> cuts;
        std::map<Cuts::CutId,std::size_t> inactiveClosures;
        OptimizationStamp stamp;
        BranchContext context;
        std::size_t modelRevision{};
    };
    enum class RmpPhase { Feasibility, Cost };
    enum class RmpLpStatus { OptimalRmp, TimeLimit, Error };
    enum class RmpRowKind { Customer, ExternalStart, Branch, Cut, ExternalCapacity };

    struct RmpRow {
        RmpRowKind kind{};
        int key{}; // Customer ID or external start key, in separate namespaces.
        int lpRow{};
        std::optional<DirectedArc> branch;
        std::optional<Cuts::CutId> cutId;
        double rhs{1};
        char sense{'E'};
    };
    struct RmpColumn {
        std::size_t id{}; // Model-local real-column ID; NOT stage RouteId or solver column index.
        StageRoute route;
        double cost{};
        int lpColumn{};
    };
    struct RmpDuals {
        std::size_t stageId{}, modelRevision{};
        RmpPhase phase{RmpPhase::Feasibility};
        std::map<int, double> customers, externalStarts;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const NgState> ng;
        std::map<DirectedArc,double> branches;
        std::shared_ptr<const CutState> cuts;
        std::map<Cuts::CutId,double> cutDuals;
        bool heuristicOnly{}; // Search vector, never an original LP/EXACT certificate.
        bool relaxCapacity{}; // SINGLE_RESOURCE domain, not physical route feasibility.
        std::map<int,double> capacityDuals; // <= remainingCapacity, external starts only.
    };
    struct RmpReadStatistics {
        double optimizeSeconds{}, readSeconds{}, verificationSeconds{}; // Per solve, contained in solveSeconds.
        std::size_t preparedColumns{}, preparedRowEntries{}; // Cumulative for this model, NOT per solve.
        std::size_t verifiedColumns{}; // This solve, including zero-valued columns.
        std::size_t projectedCutDuals{}; // Tiny positive solver duals projected to the <= cone, then reverified.
        double largestProjectedCutDual{};
        std::size_t simplexIterations{}; // This LP call; presolve/retained optimum can require zero.
    };
    struct RmpLpResult {
        std::size_t stageId{}, modelRevision{};
        RmpPhase phase{RmpPhase::Feasibility};
        RmpLpStatus status{RmpLpStatus::Error};
        std::optional<int> rawStatus;
        std::optional<double> objective, artificialSum, routeCost, totalPlannedCost;
        std::vector<double> lambda, reducedCosts; // Current snapshot's dense real ID; NOT stable across model revisions.
        std::vector<double> artificial; // Indexed by LP row.
        std::optional<RmpDuals> duals;
        double solveSeconds{};
        std::string message;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const NgState> ng;
        RmpReadStatistics dataStatistics;
        std::shared_ptr<const CutState> cuts;
        bool relaxCapacity{}, softBoxActive{};
        double softBoxMass{}, maxSoftBoxValue{};
    };
    struct RmpOptions {
        double timeLimitSeconds{60.0}; // Per LP, not a BP time budget.
        std::shared_ptr<const NgState> ng;
        std::shared_ptr<const CutState> cuts; // Null means OFF. Shared StageData overload required.
        bool dualSimplex{false}; // Explicit method per call; false restores automatic selection.
        bool relaxCapacity{false};
    };

    struct RmpSnapshotColumn {
        int lpColumn{};
        std::optional<std::size_t> routeId; // Empty means artificial.
        double objective{}, lower{}, upper{};
        std::vector<std::pair<int, double>> coefficients;
    };
    struct RmpModelSnapshot {
        std::size_t stageId{}, modelRevision{};
        RmpPhase phase{RmpPhase::Feasibility};
        bool continuousLp{};
        std::vector<RmpRow> rows;
        std::vector<double> rhs;
        std::vector<char> senses;
        std::vector<RmpSnapshotColumn> columns;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const NgState> ng;
        std::shared_ptr<const CutState> cuts;
    };

}
#endif
