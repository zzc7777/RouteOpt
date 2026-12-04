/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0. */
#ifndef ROUTEOPT_DVRP_NODE_CG_INTERNAL_HPP
#define ROUTEOPT_DVRP_NODE_CG_INTERNAL_HPP
#include "root_cg_controller.hpp"
#include <chrono>
#include <functional>

namespace RouteOpt::Application::DVRP::NodeCgDetail {
    using Clock = std::chrono::steady_clock;
    struct Stop { RootCgStatus status; std::string message; };
    struct NgProgress {
        std::optional<double> previousBound;
        bool ordinaryStopped{};
        bool reductionConsidered{}, recovering{};
        std::size_t recoveryRounds{};
        double referenceSeconds{}, bestRelativeGain{}, trialStarted{}, trialDeadline{};
        double trialObjective{};
        std::shared_ptr<const NgState> saved;
        std::vector<StageRoute> savedRoutes;
    };
    struct NgRefinement { std::shared_ptr<const NgState> state; bool mandatory{}; };
    struct PoolMipSchedule {
        std::size_t costLps{}, calls{}, lastCallLp{}, newColumns{}, lastCallColumns{};
        bool due(const PoolMipOptions&,const PoolMipUsage&,double remaining) const;
        void record();
    };
    // Node-local search history, not a dual solution or a lower-bound certificate.
    class DualStabilizer {
        std::optional<RmpDuals> center_;
        std::size_t consecutive_{};
        bool forceRaw_{};
    public:
        void reset();
        RmpDuals prepare(const RmpDuals&,PricingLevel,const DualStabilizationOptions&);
        bool observe(const RmpDuals& raw,const RmpDuals& search,std::size_t actualAdded);
    };
    std::vector<PricedRoute> validatedSearchCandidates(const StageProblem&,const RmpLpResult&,
        const RmpDuals& search,const PricingResult&,PricingBackend,PricingDirection=PricingDirection::Forward);
    NgRefinement nextNg(const StageProblem&,const NodeState*,const RootCgOptions&,
        const RmpLpResult&,const RootCgBound&,const std::vector<RmpColumn>&,
        RootCgResult&,RootCgIteration&,NgProgress&,
        const std::function<double()>& elapsed,const std::function<double()>& remaining);
    void validateCutOptions(const CutOptions&);
    std::shared_ptr<const CutState> manageCuts(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&);
    std::shared_ptr<const CutState> nextCuts(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&,
        double absoluteGapTolerance=1e-6,double relativeGapTolerance=1e-8);
    std::shared_ptr<const CutState> shrinkCutMemory(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&);
}
#endif
