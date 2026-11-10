/*
 * DVRP adaptation of RouteOpt (Copyright (c) 2025 Zhengzhong (Ricky) You).
 * License: GPL-3.0. See node.cpp and add_column.cpp in packages/application/cvrp.
 */
#ifndef ROUTEOPT_DVRP_RMP_CONTROLLER_HPP
#define ROUTEOPT_DVRP_RMP_CONTROLLER_HPP

#include "optimization_data.hpp"
#include "branching.hpp"
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace RouteOpt::Application::DVRP {
    struct SolverResourceStatistics {
        std::size_t environmentsCreated{}, environmentsDestroyed{}, modelsCreated{}, modelsDestroyed{};
    };
    class RmpEnvironment {
    public:
        RmpEnvironment();
        ~RmpEnvironment();
        RmpEnvironment(const RmpEnvironment&) = delete;
        RmpEnvironment& operator=(const RmpEnvironment&) = delete;
        std::shared_ptr<const SolverResourceStatistics> statistics() const;
    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
        friend class DVRP_RmpController;
    };
    class DVRP_RmpController {
    public:
        explicit DVRP_RmpController(const StageProblem& stage, RmpOptions options = {});
        DVRP_RmpController(const StageProblem& stage, const BranchContext& context, RmpOptions options);
        DVRP_RmpController(std::shared_ptr<const StageData> stage, const BranchContext& context,
                           RmpOptions options, std::shared_ptr<RmpEnvironment> environment);
        ~DVRP_RmpController();
        DVRP_RmpController(const DVRP_RmpController&) = delete;
        DVRP_RmpController& operator=(const DVRP_RmpController&) = delete;

        std::vector<std::size_t> addInitialRoutes();
        std::vector<std::size_t> addRoutes(const std::vector<StageRoute>& routes);
        RmpLpResult solveLp();
        RmpLpResult solveLp(double timeLimitSeconds); // This call only; no model revision change.
        void enterCostPhase(); // Requires the controller's own current zero-artificial result.
        RmpModelSnapshot inspectModel() const; // Actual solver data, not cached coefficients.
        const std::vector<RmpColumn>& columns() const; // Read-only; invalidated by addRoutes.

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
#endif
