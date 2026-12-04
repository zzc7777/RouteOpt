/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of candidate_selector/testing: private rather than parent models. */
#include "branch_probe.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace RouteOpt::Application::DVRP {
namespace {
using Clock=std::chrono::steady_clock;
bool costValue(const RmpLpResult& lp) {
    return lp.status==RmpLpStatus::OptimalRmp && lp.phase==RmpPhase::Cost &&
        lp.objective && std::isfinite(*lp.objective) && lp.artificialSum && *lp.artificialSum<=TOLERANCE;
}
void require(bool ok,const char* message){if(!ok)throw std::invalid_argument(message);}
}
BranchProbeReport testBranchCandidates(std::shared_ptr<const StageData> data,const RootCgResult& parent,
    const BranchSelection& selection,const RootCgOptions& cgOptions,const BranchTestingOptions& options,
    BranchTestingState& history,std::size_t depth,double stageRemaining,double spent,
    std::optional<double> upperBound,std::size_t maxCatalogRoutes) {
    const auto began=Clock::now();
    auto elapsed=[&]{return std::chrono::duration<double>(Clock::now()-began).count();};
    BranchProbeReport report;report.selected=selection.selected;
    validateBranchTestingOptions(options);
    require(data && parent.snapshot && parent.status==RootCgStatus::LpConverged,"branch probe requires a closed parent");
    require(parent.stageId==data->stage.stageId && history.stageId()==parent.stageId && history.strategy()==parent.context.strategy,
        "foreign branch testing history");
    require(selection.stageId==parent.stageId && selection.context==parent.context &&
        selection.stamp==parent.snapshot->lp.stamp && selection.modelRevision==parent.snapshot->lp.modelRevision,
        "branch testing selection does not match parent snapshot");
    require(costValue(parent.snapshot->lp),"branch testing parent is not a finite Cost LP");
    require(std::isfinite(stageRemaining) && stageRemaining>=0 && std::isfinite(spent) && spent>=0,"invalid probe deadline");
    const double allowance=std::min({stageRemaining,options.nodeSeconds,std::max(0.,options.stageSeconds-spent)});
    auto left=[&]{return std::max(0.,allowance-elapsed());};
    const double base=*parent.snapshot->lp.objective;
    if(!options.enabled || selection.candidates.size()<2) {report.message="branch testing disabled or only one candidate";return report;}
    auto choose=[&](ProbeLevel level,std::size_t available,std::size_t cap) {
        BranchKChoice k;
        if(options.useBkf) k=history.bestK(level,available,cap,upperBound,base);
        else {k.count=std::min(available,cap);k.alpha=available?std::min(.8,double(cap)/available):0.;}
        report.choices.at(static_cast<std::size_t>(level))=k;return k.count;
    };
    auto candidates=history.screen(selection.candidates,
        choose(ProbeLevel::Lp,selection.candidates.size(),options.lpCandidates),options.useHistory);
    if(!candidates.empty())report.selected=candidates.front();
    std::unique_ptr<StageSolveSession> session;
    std::shared_ptr<const SolverResourceStatistics> resources;
    auto accept=[&](const std::optional<IntegerWitness>& witness) {
        if(!witness)return;
        // This is a real route proposal, never a score/LP bound. Revalidate after copying.
        auto verified=validateIntegerRoutes(data->stage,witness->context,witness->routes);
        require(verified.stageId==witness->stageId && verified.routeCost==witness->routeCost &&
            verified.totalPlannedCost==witness->totalPlannedCost,"altered branch probe witness");
        if(!report.incumbent || verified.routeCost<report.incumbent->routeCost) {
            report.incumbent=std::move(verified);
            if(!report.firstIntegerSeconds)report.firstIntegerSeconds=elapsed();
        }
    };
    try {
        if(left()>0 && !candidates.empty()) {
            session=std::make_unique<StageSolveSession>(data,maxCatalogRoutes);resources=session->resources();
            const auto seeds=session->remember(parent.snapshot->columns);
            for(ProbeLevel level:{ProbeLevel::Lp,ProbeLevel::Heuristic,ProbeLevel::Exact}) {
                if(left()<=0 || candidates.size()<2)break;
                std::size_t cap=candidates.size();
                if(level!=ProbeLevel::Lp) {
                    const auto wanted=level==ProbeLevel::Heuristic?options.heuristicCandidates:options.exactCandidates;
                    // Original BKF controls the first two testing budgets. Exact remains a fixed small tail.
                    if(level==ProbeLevel::Heuristic)cap=choose(level,candidates.size(),wanted);
                    else {cap=std::min(candidates.size(),wanted);report.choices[2].count=cap;}
                }
                if(cap<2)break;
                candidates.resize(cap);
                std::vector<BranchProbeSample> layer;
                const auto layerBegan=Clock::now();std::size_t actualSides=0;
                for(const auto& candidate:candidates) {
                    if(left()<=0)break;
                    auto chosen=selection;chosen.selected=candidate;
                    // IDs are private to the probe session and never consume BBT identities.
                    const std::size_t leftId=parent.context.nodeId==1?3:1;
                    const std::size_t rightId=parent.context.nodeId==2?4:2;
                    auto children=makeChildren(data->stage,parent.context,chosen,leftId,rightId);
                    for(bool side:{false,true}) {
                        if(left()<=0)break;
                        const auto sideBegan=Clock::now();
                        auto sideElapsed=[&]{return std::chrono::duration<double>(Clock::now()-sideBegan).count();};
                        BranchProbeSample sample{level,candidate,side};
                        const auto& context=side?children.second:children.first;
                        const double perSide=level==ProbeLevel::Lp?options.lpSeconds:
                            level==ProbeLevel::Heuristic?options.heuristicSeconds:options.exactSeconds;
                        const double sideBudget=std::min(perSide,left());
                        if(sideBudget<=0)continue;
                        ++actualSides;
                        auto sideLeft=[&]{return std::max(0.,std::min(left(),sideBudget-sideElapsed()));};
                        NodeState child{context,seeds,parent.ng,parent.cuts,depth+1,{}};
                        try {
                            if(level==ProbeLevel::Lp) {
                                auto ro=cgOptions.rmp;ro.ng=parent.ng;ro.cuts=parent.cuts;
                                auto rmp=session->makeRmp(context,ro);
                                rmp->addRoutes(session->seeds(child));
                                if(cgOptions.addInitialRoutes)rmp->addInitialRoutes();
                                if(sideLeft()>0) {
                                    auto lp=rmp->solveLp(std::min(ro.timeLimitSeconds,sideLeft()));
                                    if(lp.status==RmpLpStatus::OptimalRmp && lp.artificialSum && *lp.artificialSum<=TOLERANCE && sideLeft()>0) {
                                        rmp->enterCostPhase();lp=rmp->solveLp(std::min(ro.timeLimitSeconds,sideLeft()));
                                        if(costValue(lp)) {
                                            accept(captureLpIntegerWitness(data->stage,context,lp,rmp->columns()));
                                            if(sideLeft()>0){sample.objective=lp.objective;sample.completed=true;}
                                        }
                                    }
                                    sample.message=sample.completed?"fixed pool Cost optimum; ranking only":
                                        "incomplete LP or positive artificial amount; not infeasibility";
                                } else sample.message="LP construction consumed probe budget";
                            } else {
                                auto co=cgOptions;co.timeLimitSeconds=sideLeft();
                                co.maxIterations=std::min(co.maxIterations,level==ProbeLevel::Heuristic?
                                    options.maxHeuristicIterations:options.maxExactIterations);
                                co.pricing.maxLabels=std::min(co.pricing.maxLabels,options.maxLabels);
                                co.cuts.mode=CutMode::Off;co.cuts.management.enabled=false;co.cuts.lm.shrinkMemory=false;
                                co.poolMip.enabled=false;co.stabilization.enabled=false;co.pricing.safeArcs.enabled=false;
                                co.lpReuse.enabled=false;co.rmp.dualSimplex=false; // A10 formal cache/basis never enters A09 trials.
                                co.stageIncumbent.reset();co.manualRccSets.clear();
                                co.useHeuristicPricing=level==ProbeLevel::Heuristic;
                                auto cg=DVRP_NodeSolver{}.solve(*session,child,co,level==ProbeLevel::Heuristic?
                                    DVRP_NodeSolver::Mode::HeuristicProbe:DVRP_NodeSolver::Mode::Full);
                                accept(cg.incumbent);report.cgIterations+=cg.iterations.size();
                                for(const auto& it:cg.iterations)if(it.pricingStatistics) {
                                    ++report.pricingCalls;report.generatedLabels+=it.pricingStatistics->generatedLabels;
                                }
                                const bool ended=level==ProbeLevel::Heuristic?cg.status==RootCgStatus::HeuristicProbeFinished:
                                    cg.status==RootCgStatus::LpConverged;
                                if(ended && cg.snapshot && costValue(cg.snapshot->lp) && sideLeft()>0) {
                                    sample.objective=cg.snapshot->lp.objective;sample.completed=true;
                                }
                                sample.message=cg.message;
                            }
                        } catch(const RouteCatalogLimit& e){sample.message=e.what();}
                          catch(const std::bad_alloc&){sample.message="private probe allocation limit";}
                        sample.seconds=sideElapsed();
                        // Reading and model destruction count too; a stopped side supplies no score.
                        if(sample.seconds>=sideBudget || left()<=0){sample.completed=false;sample.objective.reset();}
                        if(sample.completed)++report.completedSides;else ++report.incompleteSides;
                        history.record(sample,base);layer.push_back(sample);report.samples.push_back(std::move(sample));
                    }
                }
                // Actual two-sided attempts only. Charge any unfinished tail as overhead,
                // but never count a one-sided attempt as another completed pair.
                if(actualSides>=2)history.observeTesting(level,
                    std::chrono::duration<double>(Clock::now()-layerBegan).count(),actualSides/2);
                candidates=history.rank(candidates,layer,base,candidates.size());
                if(!candidates.empty())report.selected=candidates.front();
            }
        }
        report.message=left()>0?"branch candidate testing finished; scores are not bounds":"branch testing soft/hard allowance used; retain available ranking";
    } catch(const RouteCatalogLimit& e){report.message=e.what();}
      catch(const std::bad_alloc&){report.message="private branch testing allocation limit; retain available ranking";}
    session.reset();if(resources)report.resources=*resources;
    report.seconds=elapsed();return report;
}
}
