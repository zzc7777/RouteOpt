/* DVRP ng memory, RouteOpt GPL-3.0. Memory recurrence follows Roberti/Mingozzi
 * (2014) and RouteOpt pricing_functors.hpp; no DMP objective is imported. */
#ifndef ROUTEOPT_DVRP_NG_ROUTE_HPP
#define ROUTEOPT_DVRP_NG_ROUTE_HPP
#include "branching.hpp"
#include "route_opt_macro.hpp"
namespace RouteOpt::Application::DVRP {
struct NgOptions {
    bool enabled{false};
    std::size_t initialSize{8}, softMaxSize{16}, maxAugmentationRounds{3};
    double augmentationTimeFraction{0.2}, minimumRelativeImprovement{1e-4};
    std::size_t mandatoryRoundsBeforeFull{8};
};
struct NgState {
    std::shared_ptr<const StageData> data;
    std::vector<routeOptLong> neighborhoods; // Local 1..n, index zero unused.
    std::size_t revision{1};
};
std::shared_ptr<const NgState> makeNgState(std::shared_ptr<const StageData>,std::size_t size);
void validateNgState(const NgState&,const StageData&);
bool ngRouteAllowed(const StageRoute&,const NgState&,const BranchContext&);
bool hasRepeatedCustomers(const StageRoute&);
// Empty means no eligible cycle; all edits are atomic and exclude the chosen route.
std::shared_ptr<const NgState> strengthenNg(const NgState&,const StageRoute&,std::size_t maxSize);
std::shared_ptr<const NgState> fullNgState(const NgState&);
std::vector<DirectedArc> ngBranchRows(const BranchContext&);
}
#endif
