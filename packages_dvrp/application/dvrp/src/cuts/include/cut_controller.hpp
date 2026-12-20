/* RouteOpt DVRP, GPL-3.0. Manual RCC construction and verified separation batches. */
#ifndef ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#define ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#include "optimization_data.hpp"
#include <deque>
#include <optional>
#include <mutex>
namespace RouteOpt::Application::DVRP {
// The caller owns a monotonically increasing session counter; IDs may be skipped on failure.
// Input customer IDs are ORIGINAL IDs. The published immutable state uses dense indices.
std::shared_ptr<const CutState> appendRccCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous, const std::vector<std::vector<int>>& sets,
    Cuts::CutId& nextId);
void validateCutState(const CutState&, const StageData&);
// Remove valid inequalities only; preserve retained IDs and increment revision,
// including when the resulting definitions are empty. Never mutates previous.
std::shared_ptr<const CutState> removeCuts(std::shared_ptr<const StageData>,
    std::shared_ptr<const CutState> previous,std::span<const Cuts::CutId> ids);
std::vector<std::pair<Cuts::CutId,int>> evaluateCuts(const CutState&,const StageRoute&);
int cutCoefficient(const Cuts::CutDefinition&,std::span<const int> localSequence);
int cutCoefficient(const Cuts::CutDefinition&,std::span<const int> localSequence,int startKey);
// Explicit memory-mode transaction: identities/multipliers stay unchanged.
// Support consists of independent route sequences (never concatenated vehicles).
// A scoped cut requires a startKey: only that start's rule and support participate.
std::shared_ptr<const CutState> convertLmSrcToArc(const std::shared_ptr<const StageData>&,
    std::shared_ptr<const CutState>,std::span<const StageRoute> support,const Cuts::SeparationBudget& = {},
    std::optional<int> startKey=std::nullopt);
// Oldest first; each batch is the ordered support of ONE node-memory separation.
// No partial conversion: local search/soft limits return the original pointer;
// a hard deadline propagates SeparationStop to the node solver.
std::shared_ptr<const CutState> convertLmSrcHistoryToArc(const std::shared_ptr<const StageData>&,
    std::shared_ptr<const CutState>,const std::deque<std::vector<StageRoute>>& support,
    const Cuts::SeparationBudget& = {},std::optional<int> startKey=std::nullopt);
std::shared_ptr<const CutState> appendLmSrcCuts(std::shared_ptr<const StageData>,
    std::shared_ptr<const CutState>,const std::vector<Cuts::LmSrcSpec>&,Cuts::CutId& nextId);
// Preserve each strictly nonzero LP column's coefficient while shrinking memory.
// Atomic immutable publication; caller must rebuild and reprice before using a new LP proof.
std::shared_ptr<const CutState> reduceLmSrcMemory(const std::shared_ptr<const StageData>&,
    const RmpLpResult&,std::span<const RmpColumn>,const Cuts::SeparationBudget& = {},
    std::size_t* workUsed = nullptr);
void validateCutDuals(const std::shared_ptr<const CutState>&,const RmpDuals&);

// One immutable LP per cutting round, shared by the two families and their
// commits. Public calls without a round still own/check their source batches.
class CutRoundInput {
public:
    struct Prepared {
        std::vector<std::vector<int>> local;
        std::vector<std::size_t> nonzero;
        std::size_t zeroConnections{};
    };
    const RmpLpResult lp;
    const std::vector<RmpColumn> columns;
    CutRoundInput(const std::shared_ptr<const StageData>& stage,const RmpLpResult& source,
                  std::span<const RmpColumn> routes)
        :lp(source),columns(routes.begin(),routes.end()),stage_(stage) {}
    const Prepared& verified(const StageData&,const RmpLpResult&,std::span<const RmpColumn>,
                             Cuts::SeparationWork&) const;
private:
    const std::shared_ptr<const StageData> stage_;
    mutable std::once_flag once_;
    mutable Prepared input_;
    mutable std::size_t preparationWork_{};
};
struct RccCutBatch : Cuts::RccSeparationResult {
    std::shared_ptr<const StageData> data;
    RmpLpResult sourceLp;
    std::vector<RmpColumn> sourceColumns; // Owned snapshot, never borrows the current model.
    Cuts::RccSeparationOptions options;
    std::shared_ptr<const CutRoundInput> round;
};
RccCutBatch separateRccCuts(std::shared_ptr<const StageData>,const RmpLpResult&,
    std::span<const RmpColumn>,const Cuts::RccSeparationOptions& = {},const Cuts::SeparationBudget& = {},
    std::shared_ptr<const CutRoundInput> round = {});
std::shared_ptr<const CutState> commitRccBatch(const std::shared_ptr<const StageData>&,
    const RccCutBatch&,const RmpLpResult&,std::span<const RmpColumn>,Cuts::CutId& nextId,
    const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
struct LmSrcCutBatch : Cuts::LmSrcSeparationResult {
    std::shared_ptr<const StageData> data;
    RmpLpResult sourceLp;
    std::vector<RmpColumn> sourceColumns;
    Cuts::LmSrcSeparationOptions options;
    std::shared_ptr<const CutRoundInput> round;
};
// Upper bound on commit work.check() calls, not validation or a proof of feasibility.
// The estimate itself is charged to planningWork and saturates on size overflow.
// Optional discoveryPreparation reports the fixed snapshot/index preparation work,
// not a guarantee that candidate search will finish or find a cut.
std::size_t estimateLmCommitWork(const RmpLpResult&,std::span<const RmpColumn>,
    std::size_t maxUpdates,std::size_t maxMemory,Cuts::SeparationWork& planningWork,
    std::size_t* discoveryPreparation = nullptr,std::size_t stateQuotaCustomerCount = 0,
    std::size_t startCount = 1);
LmSrcCutBatch separateLmSrcCuts(std::shared_ptr<const StageData>,const RmpLpResult&,
    std::span<const RmpColumn>,const Cuts::LmSrcSeparationOptions& = {},const Cuts::SeparationBudget& = {},
    std::shared_ptr<const CutRoundInput> round = {});
std::shared_ptr<const CutState> commitLmSrcBatch(const std::shared_ptr<const StageData>&,
    const LmSrcCutBatch&,const RmpLpResult&,std::span<const RmpColumn>,Cuts::CutId& nextId,
    const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
}
#endif
