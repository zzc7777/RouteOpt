/* Stage-local route catalog and solver ownership. RouteOpt DVRP GPL-3.0. */
#include "node_state.hpp"
#include "cut_controller.hpp"
#include <set>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <limits>
#include <cmath>
namespace RouteOpt::Application::DVRP {
void StageSolveSession::seedBranchProbePricing(const StageSolveSession& parent) {
    pricing_.copyProbeTraversal(parent.pricing_); // checks identity before copying
    averageRouteLength_=parent.averageRouteLength_;
    lengthSamples_=parent.lengthSamples_;
}
bool StageSolveSession::publishIncumbent(const IntegerWitness& witness,const StageData* identity) {
    if(identity!=data_.get())throw std::invalid_argument("foreign stage incumbent identity");
    // Reverify against actual stage resources and the witness's own partition.
    // A sibling witness is never asserted feasible in the caller's partition.
    auto verified=validateIntegerRoutes(data_->stage,witness.context,witness.routes);
    if(verified.stageId!=witness.stageId || verified.routeCost!=witness.routeCost ||
       verified.totalPlannedCost!=witness.totalPlannedCost || verified.context!=witness.context)
        throw std::invalid_argument("altered stage incumbent");
    if(incumbent_ && incumbent_->routeCost<=verified.routeCost)return false;
    incumbent_=std::move(verified);
    if(incumbentObserver_)incumbentObserver_(*incumbent_);
    return true;
}
std::optional<double> StageSolveSession::upperBound() const noexcept {
    return incumbent_?std::optional<double>(incumbent_->routeCost):std::nullopt;
}
double StageSolveSession::recordBranchImprovement(std::size_t depth,bool side,double increase) {
    if(!depth || !std::isfinite(increase))throw std::invalid_argument("invalid branch improvement");
    auto& pair=branchGains_[depth];auto& gain=side?pair.second:pair.first;
    gain.logSum+=std::log(std::max(1e-6,increase));++gain.count;
    auto mean=[](const BranchGain& g){return std::exp(g.logSum/double(g.count));};
    double reference=std::numeric_limits<double>::infinity();
    if(pair.first.count && pair.second.count)reference=std::sqrt(mean(pair.first)*mean(pair.second));
    else {
        for(const auto& [level,p]:branchGains_)if(p.first.count && p.second.count)
            reference=std::min(reference,std::sqrt(mean(p.first)*mean(p.second)));
        if(!std::isfinite(reference))reference=mean(gain)*.2;
    }
    return reference*.72; // initial_screen.hpp: INITIAL_CUTTING_BRANCHING_RATIO / R_DISCOUNT.
}
bool StageSolveSession::beginRootNg() {
    if(rootNgState_==RootNgRunState::Completed || rootNgState_==RootNgRunState::Running)return false;
    rootNgState_=RootNgRunState::Running;return true;
}
void StageSolveSession::finishRootNg(bool completed) noexcept {
    if(rootNgState_==RootNgRunState::Running)
        rootNgState_=completed?RootNgRunState::Completed:RootNgRunState::Interrupted;
}
void StageSolveSession::limitCachedModel(std::size_t maxColumns) {
    if(cachedModel_ && (!maxColumns || cachedModel_->columns().size()>maxColumns)) {
        cachedModel_.reset();cachedToken_.reset();
    }
}
StageSolveSession::StageSolveSession(const StageProblem& s,std::size_t limit)
    :data_([&]{const auto began=std::chrono::steady_clock::now();
        auto data=std::make_shared<const StageData>(s);
        preparationSeconds_=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();
        return data;}()),environment_(std::make_shared<RmpEnvironment>()),
     pricing_(data_),maxRoutes_(limit){}
StageSolveSession::StageSolveSession(std::shared_ptr<const StageData> data,std::size_t limit)
    :data_([&]{if(!data)throw std::invalid_argument("missing private session stage data");return std::move(data);}()),
     environment_(std::make_shared<RmpEnvironment>()),pricing_(data_),maxRoutes_(limit){}
std::unique_ptr<DVRP_RmpController> StageSolveSession::makeRmp(const BranchContext& c,RmpOptions o) {
    return std::make_unique<DVRP_RmpController>(data_,c,o,environment_);
}
std::unique_ptr<DVRP_RmpController> StageSolveSession::cloneCached(std::size_t token,const BranchContext& c,
    RmpOptions o,std::span<const RouteId> seeds,bool* restored,bool useBasis) {
    if(restored)*restored=false;
    if(!cachedToken_ || token!=*cachedToken_ || !cachedModel_)return {};
    // The closed parent can hold more columns than its screened export.
    // Match catalog identities before cloning, without copying route vectors.
    const auto& columns=cachedModel_->columns();
    if(seeds.size()>columns.size())return {};
    std::vector<std::size_t> selected;selected.reserve(seeds.size());
    std::size_t next=0;
    for(auto id:seeds) {
        const auto& route=routes_.at(id);
        while(next<columns.size() && (columns[next].route.startKey!=route.startKey ||
            columns[next].route.customerSequence!=route.customerSequence))++next;
        if(next==columns.size())return {}; // Additional or reordered seeds: cold-build verbatim.
        selected.push_back(next++);
    }
    return cachedModel_->cloneFor(c,std::move(o),restored,useBasis,&selected);
}
std::optional<std::size_t> StageSolveSession::cacheModel(std::unique_ptr<DVRP_RmpController> model,std::size_t limit) {
    if(model && !model->belongsTo(data_.get(),environment_.get()))throw std::invalid_argument("foreign stage/session model cannot enter session cache");
    cachedModel_.reset();cachedToken_.reset();
    if(!model || !limit || model->columns().size()>limit)return {};
    // Tokens are process-unique as well as stage-private: equal numeric stage/node IDs cannot hit another session.
    static std::atomic_size_t next{0};
    const auto token=++next;
    if(!token)throw std::overflow_error("LP cache token exhausted");
    cachedModel_=std::move(model);cachedToken_=token;return token;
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
    std::vector<RouteId> result;result.reserve(columns.size());
    for(const auto& c:columns) {
        Key key{c.route.startKey,c.route.customerSequence};
        auto it=ids_.find(key);
        if(it==ids_.end()) {
            if(nextRouteId_==std::numeric_limits<RouteId>::max())throw std::overflow_error("stage RouteId exhausted");
            const RouteId id=nextRouteId_++;
            routes_.emplace(id,c.route);
            try{it=ids_.emplace(std::move(key),id).first;}
            catch(...){routes_.erase(id);throw;}
            peakRoutes_=std::max(peakRoutes_,routes_.size());
        }
        result.push_back(it->second);
    }
    return result;
}
std::size_t StageSolveSession::collectRoutes(std::span<const RouteId> keep) {
    const std::set<RouteId> pinned(keep.begin(),keep.end());
    // Validate the complete root set BEFORE reclaiming anything. Unknown or
    // already retired IDs are an ownership error, not permission to evict data.
    for(auto id:pinned)if(!routes_.contains(id))throw std::invalid_argument("catalog collection references an unknown RouteId");
    std::size_t removed=0;
    for(auto it=routes_.begin();it!=routes_.end();) {
        if(pinned.contains(it->first)){++it;continue;}
        const auto& r=it->second;
        ids_.erase({r.startKey,r.customerSequence});
        it=routes_.erase(it);++removed;++retiredRoutes_;
    }
    return removed;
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
