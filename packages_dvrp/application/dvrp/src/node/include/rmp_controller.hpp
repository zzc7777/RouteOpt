/*
 * DVRP adaptation of RouteOpt (Copyright (c) 2025 Zhengzhong (Ricky) You).
 * License: GPL-3.0. See node.cpp and add_column.cpp in packages/application/cvrp.
 */
#ifndef ROUTEOPT_DVRP_RMP_CONTROLLER_HPP
#define ROUTEOPT_DVRP_RMP_CONTROLLER_HPP

#include "optimization_data.hpp"
#include "branching.hpp"
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace RouteOpt::Application::DVRP {
    enum class RmpLpMethod { Configured, Barrier, Primal, Dual };
    // No duals, LP stamp or node bound escape from a tentative branch.
    struct RmpArcTrial {
        bool attempted{};
        double seconds{};
        std::optional<double> objective;
        std::vector<StageRoute> integralProposal;
    };
    class RmpBasisSnapshot; // Opaque, immutable solver start; never an LP certificate.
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

        // missingOnly is used after a row-only change; return just the replenished IDs.
        std::vector<std::size_t> addInitialRoutes(bool missingOnly=false);
        std::vector<std::size_t> addRoutes(const std::vector<StageRoute>& routes);
        RmpLpResult solveLp();
        RmpLpResult solveLp(double timeLimitSeconds, RmpLpMethod method=RmpLpMethod::Configured);
        void enterCostPhase(); // Requires the controller's own current zero-artificial result.
        std::array<RmpArcTrial,2> testNgArcPair(const DirectedArc&,double seconds,double perSideSeconds);
        void setSoftBox(const RmpDuals& center,double delta,double gamma);
        void shrinkSoftBox(); // Divide applied radii by 10 without changing the applied center.
        void clearSoftBox(); // Remove perturbations; next LP is the original RMP.
        // Same node/domain transaction. No dual or closure receipt survives.
        // API failure poisons this model; caller must cold-build before continuing.
        std::size_t updateDomain(std::shared_ptr<const NgState>,std::shared_ptr<const CutState>,bool rowsOnly=false);
        // Bounded same-node cut-round rollback, not parent-node inheritance.
        std::unique_ptr<DVRP_RmpController> checkpoint() const;
        RmpModelSnapshot inspectModel() const; // Actual solver data, not cached coefficients.
        const std::vector<RmpColumn>& columns() const; // Invalidated by additions or cleanup.
        std::size_t lpColumnCount() const; // Includes Phase-I and softbox columns.
        std::size_t routeOptColumnCount() const; // One auxiliary slot, then real and perturbation columns.
        bool belongsTo(const StageData* data, const RmpEnvironment* environment) const noexcept;

        std::shared_ptr<const RmpBasisSnapshot> captureBasis() const;
        bool restoreBasis(const RmpBasisSnapshot&); // Incompatible/missing basic columns: false, unchanged.
        // A supplied seed list uses ordered model-local RmpColumn ids;
        // a null pointer requests all admissible columns, not an empty pool.
        std::unique_ptr<DVRP_RmpController> cloneFor(const BranchContext&,RmpOptions,
                                                   bool* basisRestored=nullptr,bool useBasis=true,
                                                   const std::vector<std::size_t>* seeds=nullptr) const;
        // Removes only current zero-valued, nonbasic-at-lower, positive-RC real columns.
        // Real IDs/solver indices compact; stage RouteIds are owned elsewhere and do not change.
        std::size_t cleanColumns(const RmpLpResult&,double minReducedCost,std::size_t maxRemove);
        // RouteOpt rm_cols.cpp policy: retain the rc quantile, remove real
        // positive-RC columns above it; perturbation/artificial columns stay.
        // No permanent fixing: every deleted route remains in the pricing domain.
        std::size_t cleanColumnsRouteOpt(const RmpLpResult&,double keepFraction=.67);

    private:
        struct Impl;
        explicit DVRP_RmpController(std::unique_ptr<Impl>);
        std::unique_ptr<Impl> impl_;
    };
}
#endif
