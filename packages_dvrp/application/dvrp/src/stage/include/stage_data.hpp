/* DVRP stage contracts, RouteOpt GPL-3.0. No solver or execution state. */
#ifndef ROUTEOPT_DVRP_STAGE_DATA_HPP
#define ROUTEOPT_DVRP_STAGE_DATA_HPP
#include <cstddef>
#include <string>
#include <vector>
#include <map>
#include <memory>
namespace RouteOpt::Application::DVRP {
    struct OptimizationStamp {
        std::size_t modelGeneration{}, ngRevision{}, cutRevision{};
        bool operator==(const OptimizationStamp&) const = default;
    };
    struct Location {
        double x{};
        double y{};
    };

    // Original input IDs are preserved; local pricing indices are a downstream concern.
    struct StageCustomer {
        int id{};
        Location location;
        double demand{};
        double readyTime{};
        double dueDate{};
        double serviceTime{};
    };

    enum class StartKind { Origin, External };

    struct StartSpec {
        int startKey{}; // 0 = unlimited origin; positive = stable physical vehicle ID.
        StartKind kind{StartKind::Origin};
        int locationCustomerId{}; // A location, NOT the start's identity.
        Location location;
        double startTime{};
        double remainingCapacity{};
    };

    struct ReturnDepot {
        Location location;
        double deadline{};
    };

    struct StageProblem {
        std::size_t stageId{};
        std::string instanceName;
        double currentTime{};
        std::vector<StageCustomer> customers;
        StartSpec originStart;
        std::vector<StartSpec> externalStarts;
        ReturnDepot returnDepot; // Separate from the origin even at the same coordinates.
        double fixedCostAfterTau{};
    };

    // Only an integer selection is accepted. Timing/cost are independently reconstructed.
    struct StageRoute {
        int startKey{};
        std::vector<int> customerSequence;
    };

    enum class SolveStatus {
        Optimal, Feasible, Infeasible, TimeLimitWithSolution, TimeLimitWithoutSolution, Error
    };

    struct StageSolution {
        std::size_t stageId{};
        SolveStatus status{SolveStatus::Error};
        std::vector<StageRoute> routes;
        std::string message;
    };


    double routeOptDistance(Location from, Location to);
    // Construct once, publish as shared_ptr<const StageData>; caller mutations cannot leak in.
    struct StageData {
        StageProblem stage;
        std::map<int,int> index;
        std::vector<std::vector<double>> distances;
        std::map<int,std::vector<double>> sourceDistances;
        bool resourcesPrepared{};
        explicit StageData(const StageProblem& source, bool prepareResources=true);
        int n() const { return static_cast<int>(stage.customers.size()); }
    };
}
#endif
