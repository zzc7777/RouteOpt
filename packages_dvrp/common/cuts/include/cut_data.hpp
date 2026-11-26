/* RouteOpt DVRP, GPL-3.0. Solver-independent cut value types. */
#ifndef ROUTEOPT_DVRP_CUT_DATA_HPP
#define ROUTEOPT_DVRP_CUT_DATA_HPP
#include <cstddef>
#include <chrono>
#include <span>
#include <string>
#include <vector>
namespace RouteOpt::Cuts {
using CutId = std::size_t; // Stage-session identity, NEVER an LP row index. Zero is reserved.
enum class CutFamily { Rcc, LmSrc };
struct CutDefinition {
    CutId id{};
    CutFamily family{CutFamily::Rcc};
    std::vector<int> customers; // Sorted, unique LOCAL indices 1..n; no source/return.
    int rhs{};
    std::vector<int> memory; // LmSrc only: canonical C subset M subset customers.
    int numerator{1}, denominator{2}; // Legacy uniform numerator; keep at 1.
    std::vector<int> multipliers; // Empty means unit weights; otherwise aligned with customers.
};
struct CutColumnView { std::span<const int> customers; double weight{}; };
// Partial means a SOFT work limit with fully verified candidates, never a completeness proof.
// Append to preserve the existing diagnostic status numbers.
enum class SeparationStatus { Complete, Skipped, SoftLimit, TimeLimit, ResourceLimit, Error, Partial };
inline bool usableLmBatch(SeparationStatus status) {
    return status==SeparationStatus::Complete || status==SeparationStatus::Partial;
}
struct SeparationStop { SeparationStatus status; };
struct SeparationBudget {
    std::chrono::steady_clock::time_point deadline{std::chrono::steady_clock::time_point::max()};
    std::size_t maxWork{2000000}, maxLibraryBytes{64*1024*1024};
};
// One call, including conversion and candidate verification; never resets the caller's deadline.
struct SeparationWork {
    SeparationBudget budget;
    std::size_t used{};
    void check() {
        if(std::chrono::steady_clock::now()>=budget.deadline)throw SeparationStop{SeparationStatus::TimeLimit};
        if(used>=budget.maxWork)throw SeparationStop{SeparationStatus::SoftLimit};
        ++used;
    }
};
struct RccSeparationOptions {
    std::size_t maxCandidates{32}, maxNewCuts{8}, maxActiveCuts{32};
    double violationTolerance{1e-6};
};
struct RccCandidate { std::vector<int> customers; int rhs{}; double violation{}; };
struct SeparationStatistics {
    std::size_t work{}, generated{}, duplicates{}, rejected{}, accepted{};
    std::size_t projectedWeights{}; // Tiny negative LP weights, for the heuristic graph only.
    std::size_t libraryPolls{}, libraryAllocations{}, libraryPeakBytes{}, libraryLiveBlocks{};
    std::size_t inputVisits{}, zeroColumns{}, nonzeroColumns{}, coefficientEntries{}, skippedSingletons{};
    double seconds{};
};
struct RccSeparationResult {
    SeparationStatus status{SeparationStatus::Error};
    std::vector<RccCandidate> candidates;
    SeparationStatistics statistics;
    std::string message;
};
struct LmSrcSpec {
    std::vector<int> customers, memory; // Original IDs interpreted at the API boundary.
    std::vector<int> multipliers; // Aligned BEFORE canonical sorting; empty means all 1.
    int denominator{2};
};
struct LmSrcSeparationOptions {
    std::size_t maxCandidates{256}, maxUpdates{8}, maxActiveCuts{16}, maxMemory{32};
    double violationTolerance{1e-6}, supportTolerance{1e-8};
    int maxBaseSize{5}; // Original application default range; use 3 for the small-family ablation.
    bool optimizeMemory{true}; // Bounded alternative node-memory plans; false keeps conservative construction.
    bool balancedSelection{true}; // Reserve small/high-order candidate opportunities; unused slots are shared.
};
struct LmSrcCandidate { CutDefinition definition; double violation{}; };
struct LmSrcSeparationResult {
    SeparationStatus status{SeparationStatus::Error};
    std::vector<LmSrcCandidate> candidates;
    SeparationStatistics statistics;
    std::string message;
};
}
#endif
