#ifndef ROUTEOPT_DVRP_DYNAMIC_DATA_HPP
#define ROUTEOPT_DVRP_DYNAMIC_DATA_HPP

#include "stage_data.hpp"
#include <cstddef>
#include <string>
#include <vector>

namespace RouteOpt::Application::DVRP {
    struct VisitSchedule {
        int customerId{};
        int fromCustomerId{}; // Internal physical location ID; 0 is the real depot.
        double departureTime{};
        double arrivalTime{};
        double serviceStartTime{};
        double completionTime{};
        double incomingDistance{};
    };

    struct RouteExecution {
        StageRoute selection;
        std::vector<VisitSchedule> visits;
        double returnDepartureTime{};
        double returnArrivalTime{};
        double returnDistance{};
        double travelCost{};
    };

    enum class VehiclePhase { Driving, Waiting, Serving, ReadyForReplan, Returning, Finished };

    struct VehicleState {
        int vehicleId{};
        VehiclePhase phase{VehiclePhase::Finished};
        Location actualPosition;
        int committedCustomerId{}; // 0 means no committed customer.
        int anchorCustomerId{};
        double availableTime{}; // Completion of the commitment, or the held boundary time.
        double actualLoad{}; // Updated at service completion, not when projecting a start.
        double remainingCapacityAfterCommitment{};
        double fixedRemainingDistance{};
        std::size_t retainedVisits{}; // Executed prefix plus the current commitment.
    };

    enum class SimulationStatus { Running, Completed, StoppedInfeasible, StoppedTimeLimit, StoppedError };

    struct DynamicState {
        double currentTime{};
        std::size_t stageId{};
        bool awaitingSolution{true};
        SimulationStatus status{SimulationStatus::Running};
        std::vector<int> releasedCustomerIds;
        std::vector<int> servedCustomerIds;
        std::vector<int> remainingCustomerIds;
        std::vector<VehicleState> vehicles;
        double cumulativeActualDistance{};
    };

    struct StageRecord {
        StageProblem problem;
        StageSolution solution;
        std::vector<RouteExecution> validatedRoutes;
        bool executed{};
        double routeCost{}; // Cost fields are validated only when executed == true.
        double totalPlannedCost{}; // fixed + routes; NEVER sum this across stages.
        double actualDistanceToNextEvent{};
    };
}
#endif
