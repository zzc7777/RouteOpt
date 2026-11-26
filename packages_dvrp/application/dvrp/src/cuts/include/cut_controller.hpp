/* RouteOpt DVRP, GPL-3.0. Manual RCC construction and verified separation batches. */
#ifndef ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#define ROUTEOPT_DVRP_CUT_CONTROLLER_HPP
#include "optimization_data.hpp"
namespace RouteOpt::Application::DVRP {
// The caller owns a monotonically increasing session counter; IDs may be skipped on failure.
// Input customer IDs are ORIGINAL IDs. The published immutable state uses dense indices.
std::shared_ptr<const CutState> appendRccCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous, const std::vector<std::vector<int>>& sets,
    Cuts::CutId& nextId);
void validateCutState(const CutState&, const StageData&);
std::vector<std::pair<Cuts::CutId,int>> evaluateCuts(const CutState&,const StageRoute&);
int cutCoefficient(const Cuts::CutDefinition&,std::span<const int> localSequence);
std::shared_ptr<const CutState> appendLmSrcCuts(std::shared_ptr<const StageData>,
    std::shared_ptr<const CutState>,const std::vector<Cuts::LmSrcSpec>&,Cuts::CutId& nextId);
void validateCutDuals(const std::shared_ptr<const CutState>&,const RmpDuals&);
struct RccCutBatch : Cuts::RccSeparationResult {
    std::shared_ptr<const StageData> data;
    RmpLpResult sourceLp;
    std::vector<RmpColumn> sourceColumns; // Owned snapshot, never borrows the current model.
    Cuts::RccSeparationOptions options;
};
RccCutBatch separateRccCuts(std::shared_ptr<const StageData>,const RmpLpResult&,
    std::span<const RmpColumn>,const Cuts::RccSeparationOptions& = {},const Cuts::SeparationBudget& = {});
std::shared_ptr<const CutState> commitRccBatch(const std::shared_ptr<const StageData>&,
    const RccCutBatch&,const RmpLpResult&,std::span<const RmpColumn>,Cuts::CutId& nextId,
    const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
struct LmSrcCutBatch : Cuts::LmSrcSeparationResult {
    std::shared_ptr<const StageData> data;
    RmpLpResult sourceLp;
    std::vector<RmpColumn> sourceColumns;
    Cuts::LmSrcSeparationOptions options;
};
// Upper bound on commit work.check() calls, not validation or a proof of feasibility.
// The estimate itself is charged to planningWork and saturates on size overflow.
std::size_t estimateLmCommitWork(const RmpLpResult&,std::span<const RmpColumn>,
    std::size_t maxUpdates,std::size_t maxMemory,Cuts::SeparationWork& planningWork);
LmSrcCutBatch separateLmSrcCuts(std::shared_ptr<const StageData>,const RmpLpResult&,
    std::span<const RmpColumn>,const Cuts::LmSrcSeparationOptions& = {},const Cuts::SeparationBudget& = {});
std::shared_ptr<const CutState> commitLmSrcBatch(const std::shared_ptr<const StageData>&,
    const LmSrcCutBatch&,const RmpLpResult&,std::span<const RmpColumn>,Cuts::CutId& nextId,
    const Cuts::SeparationBudget& = {},std::size_t* workUsed = nullptr);
}
#endif
