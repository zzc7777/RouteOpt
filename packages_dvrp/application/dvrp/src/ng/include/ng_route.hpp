/* DVRP ng memory, RouteOpt GPL-3.0. Memory recurrence follows Roberti/Mingozzi
 * (2014) and RouteOpt pricing_functors.hpp; no DMP objective is imported. */
#ifndef ROUTEOPT_DVRP_NG_ROUTE_HPP
#define ROUTEOPT_DVRP_NG_ROUTE_HPP
#include "branching.hpp"
#include "route_opt_macro.hpp"
namespace RouteOpt::Application::DVRP {
struct NgAdaptiveOptions {
    bool enabled{false};
    double softTimeFactor{1.0}, hardTimeFactor{2.0}, tailOff{0.5};
    std::size_t maxRecoveryRounds{8}, maxSupportRoutes{200}, maxCycleLength{8};
};
struct NgOptions {
    bool enabled{false};
    std::size_t initialSize{8}, softMaxSize{16}, maxAugmentationRounds{3};
    double augmentationTimeFraction{0.2}, minimumRelativeImprovement{1e-4};
    std::size_t mandatoryRoundsBeforeFull{8};
    NgAdaptiveOptions adaptive; // LP-support reduction, DSSR recovery, transactional augmentation.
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
// Customer/customer support only. Starts are identities, never ng vertices.
std::shared_ptr<const NgState> reduceNgBySupport(const NgState&,
    const std::vector<StageRoute>& routes,const std::vector<double>& weights);
std::shared_ptr<const NgState> strengthenNgSupport(const NgState&,
    const std::vector<StageRoute>& routes,std::size_t maxSize,std::size_t maxCycleLength);
// Restore contents, not identity/revision: no old proof survives rollback.
std::shared_ptr<const NgState> restoreNgState(const NgState& current,const NgState& saved);
std::vector<DirectedArc> ngBranchRows(const BranchContext&);
}
#endif
