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
    };
    struct NgRefinement { std::shared_ptr<const NgState> state; bool mandatory{}; };
    NgRefinement nextNg(const StageProblem&,const NodeState*,const RootCgOptions&,
        const RmpLpResult&,const RootCgBound&,const std::vector<RmpColumn>&,
        RootCgResult&,RootCgIteration&,NgProgress&,
        const std::function<double()>& elapsed,const std::function<double()>& remaining);
    void validateCutOptions(const CutOptions&);
    std::shared_ptr<const CutState> nextCuts(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&);
}
#endif
