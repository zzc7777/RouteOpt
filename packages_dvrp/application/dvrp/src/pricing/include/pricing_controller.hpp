/* DVRP pricing adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. See pricing_internal.hpp for original source locations. */
#ifndef ROUTEOPT_DVRP_PRICING_CONTROLLER_HPP
#define ROUTEOPT_DVRP_PRICING_CONTROLLER_HPP

#include "optimization_data.hpp"
#include <map>
#include <memory>

namespace RouteOpt::Application::DVRP {
    namespace PricingDetail { struct ReplayAccess; struct ClosedHalves; }
    enum class PricingBackend { PlainLabeling, BucketGraph };
    enum class PricingDirection { Forward, Bidirectional };
    enum class BidirectionalSplitResource { Time, Capacity };
    enum class PricingLevel { Light, Heavy, Exact };
    enum class PricingStatus { Complete, TimeLimit, ResourceLimit, Error, HeuristicFinished, HeuristicLimit };
    struct SafeArcOptions {
        bool enabled{false}; // Cost/Exact bucket search only; full-domain certificate or full-graph retry.
        bool jumpArcs{true};
        std::size_t maxWork{10000000}; // Optional preprocessing quota; exhaustion abandons the whole filter.
    };
    struct PricingOptions {
        PricingBackend backend{PricingBackend::PlainLabeling};
        double timeLimitSeconds{60}; // ALL starts together, including graph construction.
        std::size_t maxLabels{200000}; // Retained records per start, including dead predecessors.
        std::size_t maxNegativeRoutesPerStart{1};
        bool cacheBucketGraph{true};
        std::size_t bucketCount{25};
        std::size_t maxGraphNodes{100000};
        std::size_t maxGraphArcs{5000000}; // Successor + dependency/transpose adjacency entries.
        PricingLevel level{PricingLevel::Exact};
        PricingDirection direction{PricingDirection::Forward};
        bool bidirectionalHeuristics{false}; // Cost LIGHT/HEAVY only; Phase-I remains forward.
        bool shareBackwardLabels{true};
        // Also chooses the bucket axis for aligned bidirectional supply;
        // other backends keep the completion-time graph.
        BidirectionalSplitResource splitResource{BidirectionalSplitResource::Time};
        double meetingFraction{0.5};
        bool balanceBidirectional{true};
        bool bidirectionalBucketBounds{false}; // Completed backward buckets: Exact, or aligned heuristic supply only.
        bool resourceCertifiedVisitDominance{false}; // Exact/ng only: omit visits comparison after a resource certificate; retain every length guard.
        double heuristicTimeLimitSeconds{0.25}; // Soft elapsed-call quota checked during search; recovery uses hard deadline.
        std::size_t heuristicMaxLabels{5000}; // Per start. Exact ignores both soft quotas.
        bool heuristicEarlySupply{false}; // Heuristics may stop a start after collecting a negative-route batch; never a certificate.
        bool routeoptSupply{false}; // Incremental rc_std / deferred recovery, as in RouteOpt.
        bool frontierJoins{false}; // Collect split-crossing arcs while extending.
        SafeArcOptions safeArcs;
        std::optional<double> incumbentRouteCost; // CG supplies an independently verified STAGE UB, excluding fixed cost.
        // Cut trial only. The usual all-start time limit still covers the entire call.
        std::optional<double> cutDirectionSeconds;
        // Rebuild the aligned, resource-axis SCCs on actual bucket successors
        // after the initial root solve. This is ordering, not gap fixing.
        bool orderByBucketArcs{false};
        // Alternative to cutDirectionSeconds for independent memory trials.
        // Missing starts have no directional trial cap, never a renewed hard deadline.
        std::map<int,double> cutDirectionByStart;
        // Optional, invocation-local physical suffix cache. Never a label quota.
        static constexpr std::size_t backwardCacheLimit=8u*1024*1024;
        std::size_t backwardCacheBytes{};
        std::optional<double> startDirectionLimit(int key) const {
            const auto it=cutDirectionByStart.find(key);
            return it==cutDirectionByStart.end()?std::nullopt:std::optional<double>(it->second);
        }
    };
    PricingDirection effectivePricingDirection(RmpPhase,const PricingOptions&);
    struct PricedRoute {
        StageRoute route;
        double cost{}, reducedCost{};
    };
    struct StartPricingResult {
        int startKey{};
        bool hasFeasibleRoute{};
        std::optional<double> minimumReducedCost;
        std::optional<PricedRoute> bestRoute;
    };
    struct PricingStatistics {
        std::size_t generatedLabels{}, extendedLabels{}, dominanceChecks{}, boundSkips{};
        std::size_t peakRetainedLabels{}, bucketNodes{}, bucketArcs{}, dependencyArcs{};
        std::size_t sccPasses{}, crossBinExtensions{}, crossBinDominated{};
        std::size_t graphBuilds{}, graphCacheHits{};
        std::size_t heuristicBatchStops{}; // Completed negative batch ended this start's heuristic search early.
        std::size_t heuristicBackwardSoftStops{}, heuristicForwardSoftStops{}, heuristicJoinSoftStops{};
        std::size_t heuristicPartialBackwardGroups{}, heuristicJoinedNegativeCandidates{};
        double graphBuildSeconds{}, searchSeconds{};
        std::size_t forwardLabels{}, backwardLabels{}, backwardGroups{}, backwardReuseStarts{};
        std::size_t joinChecks{}, feasibleJoins{};
        std::size_t frontierConnections{}, candidateThresholdQueries{}, candidateTupleUpdates{};
        std::size_t joinDuplicateCandidates{}; // Eligible pairs already represented by a retained ordered route.
        std::size_t heuristicRcDuplicateCandidates{}; // Heuristic supply diversity only; never EXACT pruning.
        std::size_t joinBucketBoundChecks{}, joinBucketBoundSkips{}, joinSuffixBoundSkips{}, backwardIndexReuses{};
        std::size_t capacitySplitStarts{}, capacityFrontierStops{}; // Stops count customer-extension attempts from a crossed prefix.
        std::size_t certifiedVisitStarts{}, certifiedVisitBackwardGroups{}, visitComparisonsSkipped{};
        std::size_t forwardReverseVisitDominations{}, backwardReverseVisitDominations{}; // Successful dominance with a.visits > b.visits, not just attempted checks.
        double forwardSeconds{}, backwardSeconds{}, joinSeconds{}, meetingPoint{};
        std::size_t safeArcBuilds{}, safeArcWork{}, safeArcsRemoved{}, safeArcJumps{};
        std::size_t safeArcFallbacks{}, safeArcCertificates{}, safeArcSoftStops{};
        double safeArcSeconds{};
        std::size_t backwardCacheHits{}, backwardCacheSkippedArcs{}, backwardCacheFallbacks{};
    };
    void accumulatePricingStatistics(PricingStatistics&,const PricingStatistics&);
    struct PricingResult {
        std::size_t stageId{}, modelRevision{};
        RmpPhase phase{RmpPhase::Feasibility};
        PricingBackend backend{PricingBackend::PlainLabeling};
        PricingStatus status{PricingStatus::Error};
        // starts is ONLY exact evidence; always empty for heuristic levels.
        // Hard interruption/error clears both vectors. A soft HeuristicLimit may keep checked candidates.
        std::vector<StartPricingResult> starts;
        std::vector<PricedRoute> candidates;
        PricingStatistics statistics;
        double seconds{};
        std::string message;
        BranchContext context;
        OptimizationStamp stamp;
        PricingLevel level{PricingLevel::Exact}; // Only Complete + Exact may carry starts/minima.
        PricingDirection direction{PricingDirection::Forward}; // Actual search direction.
        std::shared_ptr<const CutState> cuts;
        bool heuristicOnly{}; // Preserved from input; cannot carry a closure certificate.
        // Only a per-start directional trial limit, never the hard call limit.
        std::optional<int> cutTimedOutStart;
    };
    class DVRP_PricingController {
    public:
        explicit DVRP_PricingController(const StageProblem& stage); // Invalid stage throws.
        DVRP_PricingController(const StageProblem& stage, const BranchContext& context);
        DVRP_PricingController(std::shared_ptr<const StageData> stage, const BranchContext& context = {});
        void bindNg(std::shared_ptr<const NgState> state);
        void bindCuts(std::shared_ptr<const CutState> state);
        void bindContext(const BranchContext& context); // Serial session; resets node-specific rules.
        // Seed a separate search in this same stage. No labels, prices or proof cache.
        void copyProbeTraversal(const DVRP_PricingController& parent);
        ~DVRP_PricingController();
        DVRP_PricingController(const DVRP_PricingController&) = delete;
        DVRP_PricingController& operator=(const DVRP_PricingController&) = delete;
        PricingResult price(const RmpDuals& duals, const PricingOptions& options) const;
    private:
        friend struct PricingDetail::ReplayAccess;
        friend struct PricingDetail::ClosedHalves;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
#endif
