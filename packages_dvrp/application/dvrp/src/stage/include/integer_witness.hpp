/* Independent integer route witness, shared by CG and BP. RouteOpt GPL-3.0. */
#ifndef ROUTEOPT_DVRP_INTEGER_WITNESS_HPP
#define ROUTEOPT_DVRP_INTEGER_WITNESS_HPP
#include "optimization_data.hpp"

namespace RouteOpt::Application::DVRP {
struct IntegerWitness {
    std::size_t stageId{};
    BranchContext context;
    std::vector<StageRoute> routes;
    double routeCost{}, totalPlannedCost{};
};
IntegerWitness validateIntegerRoutes(const StageProblem&, const BranchContext&, const std::vector<StageRoute>&);
// A proposal from a single CURRENT LP, not CG closure or a lower-bound certificate.
// Invalid identity/shape throws; fractional/Phase-I/infeasible route proposals return empty.
std::optional<IntegerWitness> captureLpIntegerWitness(const StageProblem&, const BranchContext&,
    const RmpLpResult&, const std::vector<RmpColumn>&, bool allowUnusedSoftBox=false);
namespace BpDetail { void validateStage(const StageProblem&); }
namespace IntegerWitnessDetail {
    double routeCost(const StageProblem&, const BranchContext&, const StageRoute&, bool ngWalk=false,bool relaxCapacity=false);
}
}
#endif
