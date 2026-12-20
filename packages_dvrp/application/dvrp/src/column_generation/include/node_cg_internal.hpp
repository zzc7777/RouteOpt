/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0. */
#ifndef ROUTEOPT_DVRP_NODE_CG_INTERNAL_HPP
#define ROUTEOPT_DVRP_NODE_CG_INTERNAL_HPP
#include "root_cg_controller.hpp"
#include <chrono>
#include <deque>
#include <functional>

namespace RouteOpt::Application::DVRP::NodeCgDetail {
    using Clock = std::chrono::steady_clock;
    struct Stop { RootCgStatus status; std::string message; };
    inline const BranchSelection& selectionForSnapshot(const StageProblem& s,RootCgSnapshot& snapshot) {
        if(!snapshot.branchSelection)
            snapshot.branchSelection.emplace(selectCandidate(s,snapshot.lp.context,snapshot.lp,snapshot.columns));
        return *snapshot.branchSelection;
    }
    // One stabilization cycle: no information here is a valid pruning bound.
    struct SoftBox {
        double previousNodeLp{}, entryPrice{1e9};
        bool initialized{}, improved{}, checkHeavy{}, afterRemoval{};
        double gamma{.1}, delta{}, score{};
        RmpDuals center;
        void start(DVRP_RmpController&,const RmpLpResult&);
        void afterPricing(DVRP_RmpController&,const RmpLpResult&,bool added,double rcCorrection);
    };
    struct NgProgress {
        std::optional<double> previousBound;
        bool ordinaryStopped{};
        bool reductionConsidered{}, recovering{};
        std::size_t recoveryRounds{};
        double referenceSeconds{}, bestRelativeGain{}, trialStarted{}, trialDeadline{};
        // call_dynamic_ng.cpp::dssrRound: the first post-reduction closure
        // replaces the unshrunk baseline. Each later closure is one sample.
        void observeDssrPass(double seconds) {
            if(!recoveryRounds || seconds>referenceSeconds)referenceSeconds=seconds;
        }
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
    // Pure policy copied from call_cutting.cpp/setIfTailOff, independently testable.
    CutStopReason routeoptCutTailOff(CutLoopState&,double before,double after,double seconds,std::optional<double> upper);
    void followCutBatch(RootCgResult&,const std::shared_ptr<const CutState>& from,
                        const std::shared_ptr<const CutState>& to,bool resetBaseline=false);
    void finishCutBatch(RootCgResult&,const RmpLpResult&,std::optional<double> upper);
    std::shared_ptr<const CutState> manageCuts(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&);
    using Rank1SupportHistory=std::deque<std::vector<StageRoute>>;
    void rememberRank1Support(Rank1SupportHistory&,const RmpLpResult&,std::span<const RmpColumn>);
    bool startInArcMemory(Cuts::LmMemoryMode mode,bool root,double mean,BidirectionalSplitResource axis);
    std::map<int,Cuts::LmMemoryMode> initialStartModes(const StageProblem&,std::span<const RmpColumn>,
        const Cuts::LmSrcSeparationOptions&,bool root,BidirectionalSplitResource,const CutState* inherited);
    // One-shot tail-off comparison only. Never a certificate of the new LP.
    struct RetirementReference {
        double previousBound;
        std::size_t previousRevision;
        std::shared_ptr<const CutState> reduced;
    };
    std::shared_ptr<const CutState> nextCuts(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&,
        double absoluteGapTolerance=1e-6,double relativeGapTolerance=1e-8,Rank1SupportHistory* history=nullptr,
        BidirectionalSplitResource axis=BidirectionalSplitResource::Time,
        const RetirementReference* retired=nullptr);
    std::shared_ptr<const CutState> shrinkCutMemory(StageSolveSession&,const RmpLpResult&,
        std::span<const RmpColumn>,const CutOptions&,Clock::time_point,RootCgResult&);
}
#endif
