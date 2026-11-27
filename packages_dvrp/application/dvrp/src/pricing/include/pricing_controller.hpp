/* DVRP pricing adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. See pricing_internal.hpp for original source locations. */
#ifndef ROUTEOPT_DVRP_PRICING_CONTROLLER_HPP
#define ROUTEOPT_DVRP_PRICING_CONTROLLER_HPP

#include "optimization_data.hpp"
#include <memory>

namespace RouteOpt::Application::DVRP {
    enum class PricingBackend { PlainLabeling, BucketGraph };
    enum class PricingDirection { Forward, Bidirectional };
    enum class PricingLevel { Light, Heavy, Exact };
    enum class PricingStatus { Complete, TimeLimit, ResourceLimit, Error, HeuristicFinished, HeuristicLimit };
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
        PricingDirection direction{PricingDirection::Forward}; // Exact only; heuristics stay forward.
        bool shareBackwardLabels{true};
        double meetingFraction{0.5};
        bool balanceBidirectional{true};
        double heuristicTimeLimitSeconds{0.25}; // Soft elapsed-call quota checked during search; recovery uses hard deadline.
        std::size_t heuristicMaxLabels{5000}; // Per start. Exact ignores both soft quotas.
    };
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
        double graphBuildSeconds{}, searchSeconds{};
        std::size_t forwardLabels{}, backwardLabels{}, backwardGroups{}, backwardReuseStarts{};
        std::size_t joinChecks{}, feasibleJoins{};
        double forwardSeconds{}, backwardSeconds{}, joinSeconds{}, meetingPoint{};
    };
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
    };
    class DVRP_PricingController {
    public:
        explicit DVRP_PricingController(const StageProblem& stage); // Invalid stage throws.
        DVRP_PricingController(const StageProblem& stage, const BranchContext& context);
        DVRP_PricingController(std::shared_ptr<const StageData> stage, const BranchContext& context = {});
        void bindNg(std::shared_ptr<const NgState> state);
        void bindCuts(std::shared_ptr<const CutState> state);
        void bindContext(const BranchContext& context); // Serial session; resets node-specific rules.
        ~DVRP_PricingController();
        DVRP_PricingController(const DVRP_PricingController&) = delete;
        DVRP_PricingController& operator=(const DVRP_PricingController&) = delete;
        PricingResult price(const RmpDuals& duals, const PricingOptions& options) const;
    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
#endif
