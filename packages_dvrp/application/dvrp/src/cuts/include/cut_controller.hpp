/* RouteOpt DVRP, GPL-3.0. C0 manual RCC construction, no automatic separation. */
#ifndef ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#define ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#include "optimization_data.hpp"
namespace RouteOpt::Application::DVRP {
// The caller owns a monotonically increasing session counter; IDs may be skipped on failure.
// Input customer IDs are ORIGINAL IDs. The published immutable state uses dense indices.
std::shared_ptr<const CutState> appendRccCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous, const std::vector<std::vector<int>>& sets,
    Cuts::CutId& nextId);
void validateCutState(const CutState&, const StageData&);
std::vector<std::pair<Cuts::CutId,int>> evaluateCuts(const CutState&,const StageRoute&);
void validateCutDuals(const std::shared_ptr<const CutState>&,const RmpDuals&);
}
#endif
