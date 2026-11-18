/* Stage-local route catalog and solver ownership. RouteOpt DVRP GPL-3.0. */
#include "node_state.hpp"
#include "cut_controller.hpp"
#include <set>
#include <chrono>
namespace RouteOpt::Application::DVRP {
StageSolveSession::StageSolveSession(const StageProblem& s,std::size_t limit)
    :data_([&]{const auto began=std::chrono::steady_clock::now();
        auto data=std::make_shared<const StageData>(s);
        preparationSeconds_=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();
        return data;}()),environment_(std::make_shared<RmpEnvironment>()),
     pricing_(data_),maxRoutes_(limit){}
std::unique_ptr<DVRP_RmpController> StageSolveSession::makeRmp(const BranchContext& c,RmpOptions o) {
    return std::make_unique<DVRP_RmpController>(data_,c,o,environment_);
}
std::shared_ptr<const CutState> StageSolveSession::withRccCuts(const std::vector<std::vector<int>>& sets,
    std::shared_ptr<const CutState> previous) {
    return appendRccCuts(data_,std::move(previous),sets,nextCutId_);
}
std::vector<RouteId> StageSolveSession::remember(const std::vector<RmpColumn>& columns) {
    return remember(std::span<const RmpColumn>(columns));
}
std::shared_ptr<const CutState> StageSolveSession::withLmSrcCuts(const std::vector<Cuts::LmSrcSpec>& specs,
    std::shared_ptr<const CutState> previous) {return appendLmSrcCuts(data_,std::move(previous),specs,nextCutId_);}
std::shared_ptr<const CutState> StageSolveSession::withSeparatedLmSrcCuts(const LmSrcCutBatch& batch,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {return commitLmSrcBatch(data_,batch,lp,columns,nextCutId_,budget,workUsed);}
std::shared_ptr<const CutState> StageSolveSession::withSeparatedRccCuts(const RccCutBatch& batch,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {
    return commitRccBatch(data_,batch,lp,columns,nextCutId_,budget,workUsed);
}
std::vector<RouteId> StageSolveSession::remember(std::span<const RmpColumn> columns) {
    using Key=std::pair<int,std::vector<int>>;
    std::set<Key> missing;
    for(const auto& c:columns) {
        Key key{c.route.startKey,c.route.customerSequence};
        if(!ids_.contains(key))missing.insert(std::move(key));
    }
    if(missing.size()>maxRoutes_-routes_.size())throw RouteCatalogLimit{};
    routes_.reserve(routes_.size()+missing.size());
    std::vector<RouteId> result;result.reserve(columns.size());
    for(const auto& c:columns) {
        Key key{c.route.startKey,c.route.customerSequence};
        auto it=ids_.find(key);
        if(it==ids_.end()) {
            const RouteId id=routes_.size();routes_.push_back(c.route);
            try{it=ids_.emplace(std::move(key),id).first;}
            catch(...){routes_.pop_back();throw;}
        }
        result.push_back(it->second);
    }
    return result;
}
std::vector<StageRoute> StageSolveSession::seeds(const NodeState& node) const {
    const auto context=normalizeBranches(data_->stage,node.context);
    std::vector<StageRoute> out;
    for(RouteId id:node.seedRoutes) {
        const auto& route=routes_.at(id);
        if(node.ng?ngRouteAllowed(route,*node.ng,context):routeAllowed(route,context))out.push_back(route);
    }
    return out;
}
}
