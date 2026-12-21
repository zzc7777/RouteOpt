/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * A09 isolated candidate testing: ranking values are NOT tree bounds. */
#ifndef ROUTEOPT_DVRP_BRANCH_PROBE_HPP
#define ROUTEOPT_DVRP_BRANCH_PROBE_HPP
#include "branch_testing.hpp"
#include "root_cg_controller.hpp"
namespace RouteOpt::Application::DVRP {
struct BranchProbeReport {
    std::optional<BranchCandidate> selected;
    std::vector<BranchProbeSample> samples;
    std::array<BranchKChoice,3> choices{};
    std::optional<IntegerWitness> incumbent;
    std::optional<double> firstIntegerSeconds;
    SolverResourceStatistics resources;
    std::size_t cgIterations{}, pricingCalls{}, generatedLabels{}, completedSides{}, incompleteSides{};
    std::size_t seedColumns{}, keptSeedColumns{};
    std::size_t cgMatrixClones{}, cgMatrixFallbacks{};
    double seconds{};
    std::string message;
};
// A warm start only. Never changes the closed LP, bounds, or pricing domain.
void thinBranchSeeds(const RootCgSnapshot&,std::vector<RouteId>&);
// Caller passes the current stage HARD remaining time and accumulated probe time.
// Only const stage/parent inputs escape here; no formal session/tree is writable.
BranchProbeReport testBranchCandidates(std::shared_ptr<const StageData>,const RootCgResult& parent,
    const BranchSelection&,const RootCgOptions&,const BranchTestingOptions&,BranchTestingState&,
    std::size_t depth,double stageRemaining,double stageProbeSeconds,
    std::optional<double> upperBound,std::size_t maxCatalogRoutes,
    const StageSolveSession* parentSession=nullptr);
}
#endif
