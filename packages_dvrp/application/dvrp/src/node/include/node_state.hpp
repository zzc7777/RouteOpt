/* Stage-local ownership, RouteOpt DVRP GPL-3.0. No CPLEX headers. */
#ifndef ROUTEOPT_DVRP_NODE_STATE_HPP
#define ROUTEOPT_DVRP_NODE_STATE_HPP
#include "rmp_controller.hpp"
#include "pricing_controller.hpp"
#include "cut_controller.hpp"
#include "pool_mip.hpp"
#include <stdexcept>
#include <span>
#include <functional>
namespace RouteOpt::Application::DVRP {
using RouteId=std::size_t; // Stage catalog identity, NOT RmpColumn.id or LP column.
struct LpReuseOptions {
    bool enabled{false};
    bool cloneParentModel{true}, inheritBasis{true}, cleanColumns{true}, dualSimplex{true};
    std::size_t cleanupMinColumns{1000}, cleanupEvery{50}, maxCleanupPasses{1};
    std::size_t maxColumnsRemoved{1000}, maxCachedColumns{10000};
    double minReducedCost{1e-7};
};
struct LpReuseStatistics {
    std::size_t coldBuilds{},cloneAttempts{},clonedModels{},cloneFallbacks{};
    std::size_t domainUpdates{}, domainFallbacks{};
    std::size_t basisAttempts{},basisRestored{},basisRejected{},cleanupCalls{},removedColumns{},modelsCached{};
    double modelSeconds{},basisSeconds{},cleanupSeconds{},addColumnsSeconds{};
    LpReuseStatistics& operator+=(const LpReuseStatistics& b) {
        coldBuilds+=b.coldBuilds;cloneAttempts+=b.cloneAttempts;clonedModels+=b.clonedModels;cloneFallbacks+=b.cloneFallbacks;
        domainUpdates+=b.domainUpdates;domainFallbacks+=b.domainFallbacks;
        basisAttempts+=b.basisAttempts;basisRestored+=b.basisRestored;basisRejected+=b.basisRejected;
        cleanupCalls+=b.cleanupCalls;removedColumns+=b.removedColumns;modelsCached+=b.modelsCached;
        modelSeconds+=b.modelSeconds;basisSeconds+=b.basisSeconds;cleanupSeconds+=b.cleanupSeconds;addColumnsSeconds+=b.addColumnsSeconds;
        return *this;
    }
};
struct NodeState {
    BranchContext context;
    std::vector<RouteId> seedRoutes;
    std::shared_ptr<const NgState> ng;
    std::shared_ptr<const CutState> cuts;
    std::size_t depth{}; // Tree depth, not node ID; RootOnly still enforces inherited cuts.
    CutActivityState cutActivity;
    std::shared_ptr<const RmpBasisSnapshot> basis; // Starting information only, never LP evidence.
    std::optional<std::size_t> modelToken; // Stage-session-private, bounded one-slot cache.
    std::optional<double> parentLpObjective;
    bool branchSide{};
};
struct RouteCatalogLimit : std::runtime_error { RouteCatalogLimit():std::runtime_error("stage route catalog limit"){} };
enum class RootNgRunState { NotStarted, Running, Completed, Interrupted };
class StageSolveSession {
public:
    explicit StageSolveSession(const StageProblem&,std::size_t maxRoutes=100000);
    // A09: share ONLY immutable stage data; environment/catalog/pricing remain private.
    explicit StageSolveSession(std::shared_ptr<const StageData>,std::size_t maxRoutes=100000);
    StageSolveSession(const StageSolveSession&)=delete;
    StageSolveSession& operator=(const StageSolveSession&)=delete;
    const std::shared_ptr<const StageData>& data() const {return data_;}
    DVRP_PricingController& pricing() {return pricing_;}
    // A private trial inherits only traversal and stabilization statistics.
    void seedBranchProbePricing(const StageSolveSession& parent);
    std::unique_ptr<DVRP_RmpController> makeRmp(const BranchContext&,RmpOptions);
    std::unique_ptr<DVRP_RmpController> cloneCached(std::size_t,const BranchContext&,RmpOptions,
        std::span<const RouteId> seeds,bool*,bool useBasis);
    std::optional<std::size_t> cacheModel(std::unique_ptr<DVRP_RmpController>,std::size_t maxColumns);
    void limitCachedModel(std::size_t maxColumns);
    bool hasCachedModel(std::size_t token) const noexcept {return cachedToken_==token;}
    std::vector<RouteId> remember(const std::vector<RmpColumn>&);
    std::vector<RouteId> remember(std::span<const RmpColumn>); // Borrowed for this call only.
    // Caller supplies ALL active/queued references. Never called implicitly by
    // a standalone node solve, which cannot know the caller's other nodes.
    std::size_t collectRoutes(std::span<const RouteId> keep);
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
    std::size_t peakRouteCount() const {return peakRoutes_;}
    std::size_t retiredRouteCount() const {return retiredRoutes_;}
    double preparationSeconds() const {return preparationSeconds_;}
    std::shared_ptr<const SolverResourceStatistics> resources() const {return environment_->statistics();}
    PoolMipUsage& poolMipUsage() {return poolMipUsage_;} // Stage-local soft effort, not inherited by nodes/stages.
    double averageRouteLength() const {return averageRouteLength_>0?averageRouteLength_:10.;}
    void observeRouteLength(std::span<const RmpColumn> columns) {
        if(columns.empty())return;
        double length=0;
        for(const auto& col:columns)length+=double(col.route.customerSequence.size());
        const auto mean=length/double(columns.size());
        averageRouteLength_+=(mean-averageRouteLength_)/double(++lengthSamples_);
    }
    bool beginRootNg();
    void finishRootNg(bool completed) noexcept;
    RootNgRunState rootNgState() const noexcept {return rootNgState_;}
    // Stage identity is the immutable data object, not a reusable numeric ID.
    bool publishIncumbent(const IntegerWitness&,const StageData* identity);
    std::optional<double> upperBound() const noexcept;
    const std::optional<IntegerWitness>& incumbent() const noexcept {return incumbent_;}
    void onIncumbent(std::function<void(const IntegerWitness&)> observer) {incumbentObserver_=std::move(observer);}
    double recordBranchImprovement(std::size_t depth,bool side,double increase);
private:
    struct BranchGain {double logSum{};std::size_t count{};};
    std::map<std::size_t,std::pair<BranchGain,BranchGain>> branchGains_;
    std::optional<IntegerWitness> incumbent_;
    std::function<void(const IntegerWitness&)> incumbentObserver_;
    RootNgRunState rootNgState_{RootNgRunState::NotStarted};
    double preparationSeconds_{};
    double averageRouteLength_{};
    std::size_t lengthSamples_{};
    std::shared_ptr<const StageData> data_;
    std::shared_ptr<RmpEnvironment> environment_;
    DVRP_PricingController pricing_;
    std::size_t maxRoutes_;
    std::map<RouteId,StageRoute> routes_; // Sparse after collection; IDs are never reused.
    RouteId nextRouteId_{};
    std::size_t peakRoutes_{},retiredRoutes_{};
    std::map<std::pair<int,std::vector<int>>,RouteId> ids_;
    Cuts::CutId nextCutId_{1};
    PoolMipUsage poolMipUsage_;
    std::unique_ptr<DVRP_RmpController> cachedModel_; // Destroyed before environment_; queued nodes own no model.
    std::optional<std::size_t> cachedToken_;
};
}
#endif
