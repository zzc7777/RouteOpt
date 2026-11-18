/* Stage-local ownership, RouteOpt DVRP GPL-3.0. No CPLEX headers. */
#ifndef ROUTEOPT_DVRP_NODE_STATE_HPP
#define ROUTEOPT_DVRP_NODE_STATE_HPP
#include "rmp_controller.hpp"
#include "pricing_controller.hpp"
#include "cut_controller.hpp"
#include <stdexcept>
#include <span>
namespace RouteOpt::Application::DVRP {
using RouteId=std::size_t; // Stage catalog identity, NOT RmpColumn.id or LP column.
struct NodeState {
    BranchContext context;
    std::vector<RouteId> seedRoutes;
    std::shared_ptr<const NgState> ng;
    std::shared_ptr<const CutState> cuts;
    std::size_t depth{}; // Tree depth, not node ID; RootOnly still enforces inherited cuts.
};
struct RouteCatalogLimit : std::runtime_error { RouteCatalogLimit():std::runtime_error("stage route catalog limit"){} };
class StageSolveSession {
public:
    explicit StageSolveSession(const StageProblem&,std::size_t maxRoutes=100000);
    StageSolveSession(const StageSolveSession&)=delete;
    StageSolveSession& operator=(const StageSolveSession&)=delete;
    const std::shared_ptr<const StageData>& data() const {return data_;}
    DVRP_PricingController& pricing() {return pricing_;}
    std::unique_ptr<DVRP_RmpController> makeRmp(const BranchContext&,RmpOptions);
    std::vector<RouteId> remember(const std::vector<RmpColumn>&);
    std::vector<RouteId> remember(std::span<const RmpColumn>); // Borrowed for this call only.
    std::vector<StageRoute> seeds(const NodeState&) const;
    std::shared_ptr<const CutState> withRccCuts(const std::vector<std::vector<int>>& customerSets,
        std::shared_ptr<const CutState> previous = {});
    std::shared_ptr<const CutState> withSeparatedRccCuts(const RccCutBatch&,const RmpLpResult&,
        std::span<const RmpColumn>,const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
    std::shared_ptr<const CutState> withLmSrcCuts(const std::vector<Cuts::LmSrcSpec>&,
        std::shared_ptr<const CutState> previous = {});
    std::shared_ptr<const CutState> withSeparatedLmSrcCuts(const LmSrcCutBatch&,const RmpLpResult&,
        std::span<const RmpColumn>,const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
    std::size_t routeCount() const {return routes_.size();}
    double preparationSeconds() const {return preparationSeconds_;}
    std::shared_ptr<const SolverResourceStatistics> resources() const {return environment_->statistics();}
private:
    double preparationSeconds_{};
    std::shared_ptr<const StageData> data_;
    std::shared_ptr<RmpEnvironment> environment_;
    DVRP_PricingController pricing_;
    std::size_t maxRoutes_;
    std::vector<StageRoute> routes_;
    std::map<std::pair<int,std::vector<int>>,RouteId> ids_;
    Cuts::CutId nextCutId_{1};
};
}
#endif
