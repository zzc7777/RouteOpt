/* Shared optimization value contracts. RouteOpt GPL-3.0. */
#ifndef ROUTEOPT_DVRP_OPTIMIZATION_DATA_HPP
#define ROUTEOPT_DVRP_OPTIMIZATION_DATA_HPP
#include "stage_data.hpp"
#include "branching.hpp"
#include "ng_route.hpp"
#include <map>
#include <optional>
#include <utility>
namespace RouteOpt::Application::DVRP {
    enum class RmpPhase { Feasibility, Cost };
    enum class RmpLpStatus { OptimalRmp, TimeLimit, Error };
    enum class RmpRowKind { Customer, ExternalStart, Branch };

    struct RmpRow {
        RmpRowKind kind{};
        int key{}; // Customer ID or external start key, in separate namespaces.
        int lpRow{};
        std::optional<DirectedArc> branch;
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
    };
    struct RmpReadStatistics {
        double optimizeSeconds{}, readSeconds{}, verificationSeconds{}; // Per solve, contained in solveSeconds.
        std::size_t preparedColumns{}, preparedRowEntries{}; // Cumulative for this model, NOT per solve.
        std::size_t verifiedColumns{}; // This solve, including zero-valued columns.
    };
    struct RmpLpResult {
        std::size_t stageId{}, modelRevision{};
        RmpPhase phase{RmpPhase::Feasibility};
        RmpLpStatus status{RmpLpStatus::Error};
        std::optional<int> rawStatus;
        std::optional<double> objective, artificialSum, routeCost, totalPlannedCost;
        std::vector<double> lambda, reducedCosts; // Indexed by stable real column ID.
        std::vector<double> artificial; // Indexed by LP row.
        std::optional<RmpDuals> duals;
        double solveSeconds{};
        std::string message;
        BranchContext context;
        OptimizationStamp stamp;
        std::shared_ptr<const NgState> ng;
        RmpReadStatistics dataStatistics;
    };
    struct RmpOptions { double timeLimitSeconds{60.0}; std::shared_ptr<const NgState> ng; }; // Per LP, not a BP time budget.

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
    };

}
#endif
