/* DVRP restricted route-pool integer heuristic. RouteOpt GPL-3.0.
 * Independent model/environment; no full-node optimality or lower-bound result. */
#ifndef ROUTEOPT_DVRP_POOL_MIP_HPP
#define ROUTEOPT_DVRP_POOL_MIP_HPP
#include "integer_witness.hpp"
#include <span>

namespace RouteOpt::Application::DVRP {
struct PoolMipOptions {
    bool enabled{false}; // Scheduler switch; solvePoolMip itself runs when called.
    double timeLimitSeconds{1.0}, maxSecondsPerStage{5.0};
    std::size_t maxCallsPerStage{8}, maxCallsPerNode{2};
    std::size_t minLpInterval{50}, minNewColumns{32};
    std::size_t maxColumns{20000}, maxNonzeros{2000000};
};
struct PoolMipUsage {
    std::size_t calls{};
    double seconds{}; // Whole calls, including preparation, audit and destruction.
};
// Only for a complete improvement pool. Seeds select the starting LP;
// the verified stage UB is a threshold, not a feasible child witness.
struct PoolInspection {
    double upper;
    std::span<const RmpColumn> seeds;
};
enum class PoolMipStatus { Skipped, Feasible, PoolInfeasible, TimeLimit, ResourceLimit, Error };
struct PoolMipResult {
    PoolMipStatus status{PoolMipStatus::Skipped};
    std::optional<IntegerWitness> witness; // May coexist with a local limit/error status.
    std::optional<int> rawStatus;
    // Bounds refer ONLY to the supplied/filtered pool, never ungenerated routes.
    // A complete-enumeration caller may combine this with its separate certificate.
    std::optional<double> poolLowerBound;
    bool poolOptimal{};
    std::size_t inputColumns{}, eligibleColumns{}, rejectedColumns{}, duplicateColumns{}, nonzeros{};
    double seconds{}, mipSeconds{};
    std::size_t recoveredRows{};
    std::size_t inspectionRounds{}, inspectionAdded{}, fixedColumns{};
    std::size_t modelsCreated{}, modelsDestroyed{}, environmentsCreated{}, environmentsDestroyed{};
    std::string message;
};
// Invalid configuration throws. Zero budgets are valid, deterministic stop controls.
void validatePoolMipOptions(const PoolMipOptions&);
// Input cap applies BEFORE filtering. Cached costs, IDs and solver indices are ignored.
// Time cap is min(options.timeLimitSeconds, timeLimitSeconds), including preparation.
// PoolInfeasible is ONLY a diagnosis of these filtered columns, never the full node.
PoolMipResult solvePoolMip(const StageProblem&, const BranchContext&, std::span<const RmpColumn>,
                          const PoolMipOptions&, double timeLimitSeconds,const CutState* finalCuts=nullptr,
                          std::optional<PoolInspection> inspection=std::nullopt);
}
#endif
