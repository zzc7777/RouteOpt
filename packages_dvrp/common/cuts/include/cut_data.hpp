/* RouteOpt DVRP, GPL-3.0. Solver-independent cut value types. */
#ifndef ROUTEOPT_DVRP_CUT_DATA_HPP
#define ROUTEOPT_DVRP_CUT_DATA_HPP
#include <cstddef>
#include <chrono>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>
namespace RouteOpt::Cuts {
using CutId = std::size_t; // Stage-session identity, NEVER an LP row index. Zero is reserved.
enum class CutFamily { Rcc, LmSrc };
enum class LmMemoryMode { Node, Arc };
struct LmMemory {
    LmMemoryMode memoryMode{LmMemoryMode::Node};
    std::vector<int> memory;
    std::vector<std::pair<int,int>> arcMemory;
    bool operator==(const LmMemory&) const = default;
};
struct CutDefinition {
    CutId id{};
    CutFamily family{CutFamily::Rcc};
    std::vector<int> customers; // Sorted, unique LOCAL indices 1..n; no source/return.
    int rhs{};
    std::vector<int> memory; // LmSrc only: canonical C subset M subset customers.
    int numerator{1}, denominator{2}; // Legacy uniform numerator; keep at 1.
    std::vector<int> multipliers; // Empty means unit weights; otherwise aligned with customers.
    LmMemoryMode memoryMode{LmMemoryMode::Node};
    std::vector<std::pair<int,int>> arcMemory; // Arc mode: sorted unique undirected edges u<=v; memory is empty.
    bool requiredForFeasibility{false}; // Lazy capacity repair: never retire this row.
    // Empty = original shared representation. Otherwise every stage start has
    // its own transition, with the SAME global base, multipliers, RHS and ID.
    std::map<int,LmMemory> byStart;
    // Global row data. Keys are stable external start IDs, independent of memory.
    std::map<int,int> vehicleWeights;
    bool mixed() const { return !vehicleWeights.empty(); }
    std::size_t rowCount() const { return customers.size()+vehicleWeights.size(); }
    int initialNumerator(int startKey) const {
        const auto it=vehicleWeights.find(startKey);
        return it==vehicleWeights.end()?0:it->second;
    }
    LmMemory asMemory() const { return {memoryMode,memory,arcMemory}; }
    CutDefinition forStart(int startKey) const {
        if(byStart.empty())return *this;
        const auto& m=byStart.at(startKey);
        return {id,family,customers,rhs,m.memory,numerator,denominator,multipliers,
                m.memoryMode,m.arcMemory,requiredForFeasibility,{},vehicleWeights};
    }
};
struct CutColumnView { std::span<const int> customers; double weight{}; int startKey{}; };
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
    // Reused input still consumes the same logical work budget. No per-column
    // clock reads are needed for a block of operations that were eliminated.
    void charge(std::size_t count) {
        if(!count)return;
        if(std::chrono::steady_clock::now()>=budget.deadline)throw SeparationStop{SeparationStatus::TimeLimit};
        if(used>=budget.maxWork || count>budget.maxWork-used) {
            used=budget.maxWork;throw SeparationStop{SeparationStatus::SoftLimit};
        }
        used+=count;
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
    std::size_t fullViolated{}, memoryRejected{}, unchangedMemory{}, activeQuotaRejected{}, stateQuotaRejected{};
    std::size_t highSeeds{}, highEvaluations{}, highPermutations{}, highMoves{}, memoryCalls{}, selections{};
    double highSeconds{}, memorySeconds{}, selectionSeconds{}, verificationSeconds{};
    double seconds{};
    std::size_t mixedSeeds{}, mixedEvaluations{}, mixedViolated{}, mixedAccepted{};
    double mixedSearchSeconds{};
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
    LmMemoryMode memoryMode{LmMemoryMode::Node};
    std::vector<std::pair<int,int>> arcMemory; // Original-ID endpoints; canonicalized at the API boundary.
    std::map<int,LmMemory> byStart; // Same original-ID convention.
    std::map<int,int> vehicleWeights; // Start IDs, never remapped as customers.
};
struct LmSrcSeparationOptions {
    std::size_t maxCandidates{256}, maxUpdates{8}, maxActiveCuts{16}, maxMemory{32};
    double violationTolerance{1e-6}, supportTolerance{1e-8};
    int maxBaseSize{5}; // Original application default range; use 3 for the small-family ablation.
    bool optimizeMemory{true}; // Bounded alternative node-memory plans; false keeps conservative construction.
    bool balancedSelection{true}; // Reserve small/high-order candidate opportunities; unused slots are shared.
    LmMemoryMode memoryMode{LmMemoryMode::Node}; // Existing cuts retain their own mode.
    std::size_t maxArcMemory{128};
    bool shrinkMemory{false}; // Explicit closed-LP rebuild path; never silently shrink during separation.
    // Zero preserves the legacy unlimited per-customer selection policy. Count
    // base plus remembered vertices (arc mode: both endpoints), once per cut.
    std::size_t maxStatesPerCustomer{};
    std::size_t smallFamilyUpdates{}; // 0 = legacy balanced split; RouteOpt 3-row quota = 150.
    bool routeOptCandidates{}; // Aligned large-stage search; requires the stage's customer distances.
    bool perStart{}; // Opt-in. A single start still uses the shared representation.
    std::map<int,LmMemoryMode> startModes; // Populated by the stage controller, not a second user option.
    bool mixedR1c{}; // Additional weighted customer + external vehicle rows.
    std::size_t mixedPairsPerStart{8}, mixedBeamWidth{32}, mixedMaxUpdates{8};
    bool mixedOnly{}; // Require a nonempty vehicle multiplier support on every separated Rank-1 row.
    bool mixedCompact{}; // Opt-in, batch-local selection for the pure mixed experiment.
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
