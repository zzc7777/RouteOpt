/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP node refinement policies extracted from root_cg_controller.cpp.
 * Legacy budgets unchanged; optional root-only adaptive scheduling and diagnostics. */
#include "node_cg_internal.hpp"
#include "cut_controller.hpp"
#include "lm_src_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    namespace NodeCgDetail {
        void SoftBox::start(DVRP_RmpController& rmp,const RmpLpResult& lp) {
            center=*lp.duals;
            std::size_t rows=0;
            const auto clear=[&](auto& y) {
                rows+=y.size();
                for(auto& item:y)item.second=0.;
            };
            clear(center.customers);clear(center.externalStarts);clear(center.capacityDuals);
            clear(center.branches);clear(center.cutDuals);
            // cg.cpp: the two initial costs are BOTH the incumbent at entry,
            // not the freshly read dual +/- delta. The first center is zero.
            delta=(previousNodeLp>TOLERANCE?previousNodeLp:std::max(0.,*lp.objective)/10.)
                  /std::max(std::size_t(1),rows);
            if(rows)rmp.setSoftBox(center,entryPrice,gamma);
            initialized=true;
        }

        void SoftBox::afterPricing(DVRP_RmpController& rmp,const RmpLpResult& lp,bool added,double rcCorrection) {
            // Apply the preceding center and only then score this dual. No LP
            // solve between read and insertion, so the old stamp stays valid.
            if(delta>1.) {
                const bool unused=lp.maxSoftBoxValue<=TOLERANCE;
                if(unused)delta/=2.;
                if(improved || unused) {
                    rmp.setSoftBox(center,delta,gamma);
                    improved=false;
                }
            }
            if(added && *lp.objective+rcCorrection>score+TOLERANCE) {
                score=*lp.objective+rcCorrection;
                center=*lp.duals;
                improved=true;
            }
        }

        namespace {
            void require(bool ok, const char* why) {
                if(!ok)throw std::runtime_error(std::string("root CG: ")+why);
            }
            CutOptions effectiveCutOptions(const CutOptions& input,const RootCgResult& result) {
                auto o=input;
                if(input.routeoptSchedule) {
                    // Frozen RouteOpt macros, NOT the former 12/32/128/24 policy.
                    o.rootSchedule.enabled=false;
                    o.maxRounds=std::numeric_limits<std::size_t>::max();
                    o.maxWorkPerNode=std::numeric_limits<std::size_t>::max()/8;
                    o.maxUpdatesPerRound=250; // Legacy small-domain reference.
                    o.rcc.maxNewCuts=o.rcc.maxCandidates=100; // rounded_cap_cuts MAX_NUM_OF_CUTS.
                    o.rcc.maxActiveCuts=std::numeric_limits<std::size_t>::max()/8;
                    o.lm.maxUpdates=250;o.lm.maxCandidates=250;o.lm.smallFamilyUpdates=150;
                    o.lm.maxActiveCuts=2048-50; // pricing capacity minus MIN_CUTS_ADDED_PER_ROUND.
                    if(result.data->n()>8 && o.lm.maxBaseSize==5) {
                        // 150/100 limit per-family discovery, not the final merged list.
                        o.lm.routeOptCandidates=true;
                        o.lm.balancedSelection=false;o.lm.smallFamilyUpdates=0;
                        o.maxUpdatesPerRound=o.lm.maxCandidates=o.lm.maxUpdates=o.lm.maxActiveCuts;
                    }
                    o.lm.maxStatesPerCustomer=127; // MAX_POSSIBLE_NUM_R1CS_FOR_VERTEX - 1.
                    o.lm.maxMemory=result.data->n();
                    o.lm.maxArcMemory=std::size_t(result.data->n())*(result.data->n()+1)/2;
                    if(!result.cutLoop.startModes.empty())o.lm.startModes=result.cutLoop.startModes;
                    else o.lm.memoryMode=result.cutLoop.arcMemory?Cuts::LmMemoryMode::Arc:o.lm.memoryMode;
                }
                // Restriction-free root, independent of its numeric node ID.
                if(!input.routeoptSchedule && input.rootSchedule.enabled && result.rootNode) {
                    const auto& p=input.rootSchedule;
                    o.maxRounds=p.maxRounds;o.maxUpdatesPerRound=p.maxUpdatesPerRound;o.maxWorkPerNode=p.maxWorkPerNode;
                    o.rcc.maxActiveCuts=p.maxActiveRcc;o.lm.maxActiveCuts=p.maxActiveLm;
                    o.rcc.maxNewCuts=p.maxUpdatesPerRound;o.lm.maxUpdates=p.maxUpdatesPerRound;
                    o.lm.maxStatesPerCustomer=p.maxLmStatesPerCustomer;
                }
                // A child can inherit more valid rows than its discovery quota.
                // Preserve/strengthen those rows but add no new ones until space
                // is available. A smaller discovery quota must not reject a model.
                std::size_t rcc=0,lm=0;
                if(result.cuts)for(const auto& c:result.cuts->definitions)(c.family==Cuts::CutFamily::Rcc?rcc:lm)++;
                o.rcc.maxActiveCuts=std::max(o.rcc.maxActiveCuts,rcc);
                o.lm.maxActiveCuts=std::max(o.lm.maxActiveCuts,lm);
                return o;
            }
            double cgWorkSeconds(const RootCgResult& result) {
                double seconds=0;
                for(const auto& iteration:result.iterations)seconds+=iteration.lpSeconds+iteration.pricingSeconds;
                return seconds;
            }
            void observeRepricing(RootCgResult& result,const RmpLpResult& lp) {
                if(!result.snapshot || !result.snapshot->bound || !lp.cuts)return;
                for(auto it=result.cutRounds.rbegin();it!=result.cutRounds.rend();++it)if(it->updates) {
                    if(it->newRevision==lp.cuts->revision && !it->boundAfter) {
                        it->boundAfter=result.snapshot->bound->lowerBound;
                        it->repricingSeconds=std::max(0.,cgWorkSeconds(result)-it->cgWorkSecondsBefore);
                    }
                }
            }
            CutStopReason scheduleStop(const CutOptions& o,const RootCgResult& result,double absoluteGapTolerance,double relativeGapTolerance) {
                if(!o.rootSchedule.enabled || !result.context.decisions.empty())return CutStopReason::None;
                require(std::isfinite(absoluteGapTolerance) && absoluteGapTolerance>=0 &&
                    std::isfinite(relativeGapTolerance) && relativeGapTolerance>=0,"invalid cut scheduling gap tolerance");
                // The witness has already passed independent integer recovery.
                // This skips redundant cut search only; BP still validates and
                // applies its own final incumbent/bound termination decision.
                if(result.incumbent && result.snapshot && result.snapshot->bound &&
                    result.status==RootCgStatus::LpConverged && result.snapshot->bound->phase==RmpPhase::Cost) {
                    const double upper=result.incumbent->routeCost;
                    const double tolerance=absoluteGapTolerance+relativeGapTolerance*std::max(1.,std::abs(upper));
                    if(std::isfinite(upper) && std::isfinite(tolerance) &&
                        result.snapshot->bound->lowerBound>=upper-tolerance)return CutStopReason::IntegerGapClosed;
                }
                const auto& p=o.rootSchedule;
                if(result.cutStatistics.rounds<p.minimumRounds)return CutStopReason::None;
                std::size_t stagnant=0;
                for(auto it=result.cutRounds.rbegin();it!=result.cutRounds.rend();++it)if(it->updates) {
                    // Never attribute an unclosed LP or a removal/shrink to this batch.
                    if(!it->boundBefore || !it->boundAfter || !it->repricingSeconds)break;
                    if(stagnant==0 && *it->repricingSeconds>p.maxRepricingSeconds)return CutStopReason::RepricingCost;
                    if(*it->boundAfter-*it->boundBefore>p.minimumRelativeGain*std::max(1.,std::abs(*it->boundBefore)))break;
                    if(++stagnant>=p.stagnantRounds)return CutStopReason::BoundTailOff;
                }
                return CutStopReason::None;
            }
        }
    CutStopReason routeoptCutTailOff(CutLoopState& state,double before,double after,double seconds,std::optional<double> upper) {
        require(std::isfinite(before)&&std::isfinite(after)&&std::isfinite(seconds)&&seconds>=0,"invalid cut round evidence");
        const double gain=after-before,ratio=state.arcMemory?.1:.2;
        CutStopReason stop=CutStopReason::None;
        if(gain<TOLERANCE*std::max(1.,std::abs(after)))stop=CutStopReason::BoundTailOff;
        else {
            if(state.branchImprovement>TOLERANCE) {
                const double reference=state.maxRepricingSeconds==0?std::numeric_limits<float>::max():state.maxRepricingSeconds;
                if(seconds>gain/ratio/state.branchImprovement*reference || gain<ratio*state.branchImprovement || seconds>60)
                    stop=CutStopReason::RepricingCost;
            }
            // call_cutting.cpp: NOMINAL=.1, RELATIVE=.04, GAP=.1, tolerance count=3.
            if(gain<.1)state.tailCounter=3;
            else if(upper && *upper>0 && *upper>after && 1-after/(*upper)<=.1 && gain/(*upper-after)<.04)
                ++state.tailCounter;
            if(state.tailCounter>=3)stop=CutStopReason::BoundTailOff;
        }
        state.maxRepricingSeconds=std::max(state.maxRepricingSeconds,seconds);
        if(stop!=CutStopReason::None) {
            state.tailCounter=0;
            if(!state.rank1Phase){state.rank1Phase=true;return CutStopReason::None;}
            state.stopped=true;
        }
        return stop;
    }
    void followCutBatch(RootCgResult& result,const std::shared_ptr<const CutState>& from,
                        const std::shared_ptr<const CutState>& to,bool resetBaseline) {
        auto& state=result.cutLoop;
        if(!state.pendingCuts)return; // Outside a RouteOpt separation batch.
        require(state.pendingCuts==from,"cut batch transition from unrelated domain");
        for(auto i=state.pendingBegin;i<result.cutRounds.size();++i) {
            auto& r=result.cutRounds[i];
            r.resetBaseline|=resetBaseline;
            r.rolledBack=!to;
        }
        state.pendingCuts=to;
    }
    void finishCutBatch(RootCgResult& result,const RmpLpResult& lp,std::optional<double> upper) {
        auto& state=result.cutLoop;
        if(!state.pendingCuts)return;
        require(result.status==RootCgStatus::LpConverged && result.snapshot && result.snapshot->bound &&
            result.cuts==state.pendingCuts && lp.cuts==result.cuts && lp.phase==RmpPhase::Cost &&
            lp.status==RmpLpStatus::OptimalRmp && lp.objective && result.snapshot->lp.cuts==lp.cuts &&
            result.snapshot->lp.stamp==lp.stamp && result.snapshot->lp.modelRevision==lp.modelRevision &&
            result.snapshot->lp.objective==lp.objective && result.snapshot->bound->cuts==lp.cuts &&
            result.snapshot->bound->stageId==lp.stageId && result.snapshot->bound->phase==lp.phase &&
            result.snapshot->bound->modelRevision==lp.modelRevision && result.snapshot->bound->stamp==lp.stamp &&
            result.snapshot->bound->context==lp.context && result.snapshot->bound->rmpObjective==*lp.objective,
            "cut round requires exact closure of the repriced domain");
        const auto& first=result.cutRounds.at(state.pendingBegin);
        const auto seconds=std::max(0.,cgWorkSeconds(result)-first.cgWorkSecondsBefore);
        const double after=result.snapshot->bound->lowerBound;
        for(auto i=state.pendingBegin;i<result.cutRounds.size();++i) {
            auto& r=result.cutRounds[i];
            r.pricedRevision=lp.cuts->revision;
            if(r.updates){r.boundAfter=after;r.repricingSeconds=seconds;}
        }
        state.pendingCuts.reset();
        // RouteOpt restarts old_val at -infinity after conversion. A closed
        // converted round sets the new reference, not a cross-memory gain.
        if(first.resetBaseline) {
            state.maxRepricingSeconds=std::max(state.maxRepricingSeconds,seconds);
            return;
        }
        const auto stop=routeoptCutTailOff(state,first.boundBefore.value(),after,seconds,upper);
        if(stop!=CutStopReason::None)result.cutStatistics.stopReason=stop;
    }
    NgRefinement nextNg(const StageProblem& s,const NodeState* node,const RootCgOptions& o,
        const RmpLpResult& lp,const RootCgBound& bound,const std::vector<RmpColumn>& columns,
        RootCgResult& result,RootCgIteration& log,NgProgress& progress,
        const std::function<double()>& elapsed,const std::function<double()>& remaining) {
        std::vector<std::size_t> repeated;
        for(std::size_t j=0;j<lp.lambda.size();++j)if(lp.lambda[j]>0 && hasRepeatedCustomers(columns[j].route))repeated.push_back(j);
        std::stable_sort(repeated.begin(),repeated.end(),[&](auto a,auto b){return lp.lambda[a]>lp.lambda[b];});
        log.ngPositiveRepeatedColumns=repeated.size();
        bool mandatory=false;
        if(node && result.context.strategy!=BranchStrategy::None) {
            require(result.snapshot.has_value(),"missing branch LP snapshot");
            const auto& selection=selectionForSnapshot(s,*result.snapshot);
            mandatory=selection.status==BranchSelectionStatus::NeedsNgRefinement ||
                (selection.status==BranchSelectionStatus::NoFractionalCandidate && !repeated.empty());
            require(selection.status!=BranchSelectionStatus::Error && selection.status!=BranchSelectionStatus::NumericalUnresolved,selection.message.c_str());
            require(!mandatory || !repeated.empty(),"nonbinary ng flow without a repeated support route");
        }
        if(!o.ng.adaptive.enabled && progress.previousBound && (bound.lowerBound-*progress.previousBound)<=o.ng.minimumRelativeImprovement*std::max(1.,std::abs(*progress.previousBound)))progress.ordinaryStopped=true;
        const bool ordinary=!progress.ordinaryStopped && (o.ng.adaptive.enabled ||
            (result.ngAugmentations<o.ng.maxAugmentationRounds && elapsed()<o.timeLimitSeconds*o.ng.augmentationTimeFraction));
        std::shared_ptr<const NgState> next;
        if(mandatory && result.ngMandatoryAugmentations>=o.ng.mandatoryRoundsBeforeFull) {
            next=fullNgState(*result.ng);++result.ngFullFallbacks;
        } else if(mandatory || ordinary) {
            if(o.ng.adaptive.enabled) {
                std::vector<StageRoute> support;
                for(auto j:repeated) {
                    remaining();support.push_back(columns[j].route);
                    if(support.size()>=o.ng.adaptive.maxSupportRoutes)break;
                }
                next=strengthenNgSupport(*result.ng,support,mandatory?s.customers.size():o.ng.softMaxSize,o.ng.adaptive.maxCycleLength);
            } else for(auto j:repeated) {
                remaining();next=strengthenNg(*result.ng,columns[j].route,mandatory?s.customers.size():o.ng.softMaxSize);
                if(next)break;
            }
        }
        require(!mandatory || bool(next),"mandatory ng refinement made no progress");
        return {std::move(next),mandatory};
    }
        void validateCutOptions(const CutOptions& o) {
            require(o.mode==CutMode::Off || o.mode==CutMode::Rcc || o.mode==CutMode::LmSrc || o.mode==CutMode::Both,"unknown cut mode");
            require(o.scope==CutScope::RootOnly || o.scope==CutScope::EveryNode,"unknown cut scope");
            if(o.mode==CutMode::Off)return;
            require(!o.management.recheckLmUnion || (o.routeoptSchedule && o.management.enabled && o.lm.perStart &&
                (o.mode==CutMode::LmSrc || o.mode==CutMode::Both)),"union retirement requires managed per-start lm-SRC");
            require(!o.routeoptSchedule || (std::isfinite(o.nodeMemoryPricingSeconds)&&o.nodeMemoryPricingSeconds>=0 &&
                std::isfinite(o.arcMemoryPricingSeconds)&&o.arcMemoryPricingSeconds>=0),"invalid cut repricing limits");
            const auto& p=o.rootSchedule;
            require(!p.enabled || (p.minimumRounds<=p.maxRounds && p.stagnantRounds>0 &&
                std::isfinite(p.minimumRelativeGain) && p.minimumRelativeGain>=0 &&
                std::isfinite(p.maxRepricingSeconds) && p.maxRepricingSeconds>=0),"invalid root cut schedule");
            require(o.lm.memoryMode==Cuts::LmMemoryMode::Node || o.lm.memoryMode==Cuts::LmMemoryMode::Arc,"invalid lm memory mode");
            require(!o.management.enabled || (o.management.inactiveClosures>=2 &&
                std::isfinite(o.management.dualTolerance) && o.management.dualTolerance>=0 &&
                std::isfinite(o.management.slackTolerance) && o.management.slackTolerance>0),"invalid cut management options");
            require(std::isfinite(o.rcc.violationTolerance) && o.rcc.violationTolerance>0 &&
                std::isfinite(o.lm.violationTolerance) && o.lm.violationTolerance>0 &&
                std::isfinite(o.lm.supportTolerance) && o.lm.supportTolerance>=0,"invalid cut tolerance");
        }
        std::shared_ptr<const CutState> manageCuts(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& input,Clock::time_point deadline,RootCgResult& result) {
            const auto o=effectiveCutOptions(input,result);
            const auto& m=o.management;auto& stats=result.cutStatistics;
            if(!m.enabled || o.mode==CutMode::Off || !lp.cuts || lp.cuts->definitions.empty() ||
                result.status!=RootCgStatus::LpConverged || lp.phase!=RmpPhase::Cost ||
                lp.status!=RmpLpStatus::OptimalRmp || !lp.artificialSum || !std::isfinite(*lp.artificialSum) ||
                *lp.artificialSum<0 || *lp.artificialSum>TOLERANCE ||
                stats.work>=o.maxWorkPerNode)return {};
            validateCutOptions(o);
            require(result.snapshot && result.snapshot->bound && lp.duals && lp.objective,"management needs exact closure evidence");
            const auto& b=*result.snapshot->bound;
            require(lp.cuts==result.cuts && lp.cuts==result.snapshot->lp.cuts && b.cuts==lp.cuts &&
                b.stageId==lp.stageId && b.phase==lp.phase && b.stamp==lp.stamp && b.context==lp.context &&
                b.modelRevision==lp.modelRevision && result.snapshot->lp.modelRevision==lp.modelRevision &&
                result.snapshot->lp.stamp==lp.stamp && result.snapshot->lp.context==lp.context &&
                result.snapshot->lp.phase==lp.phase && result.snapshot->lp.objective==lp.objective &&
                result.context==lp.context && std::isfinite(b.lowerBound) && std::isfinite(b.gap) && b.gap>=0 &&
                std::isfinite(*lp.objective) && b.rmpObjective==*lp.objective,
                "stale cut management closure");
            require(lp.stageId==session.data()->stage.stageId && lp.lambda.size()==columns.size(),"management LP/stage size mismatch");
            require(lp.duals->stageId==lp.stageId && lp.duals->modelRevision==lp.modelRevision &&
                lp.duals->phase==lp.phase && lp.duals->context==lp.context && lp.duals->stamp==lp.stamp &&
                lp.duals->ng==lp.ng,"cut management stale dual");
            validateCutState(*lp.cuts,*session.data());validateCutDuals(lp.cuts,*lp.duals);
            const auto& old=result.cutActivity;
            if(old.cuts) {
                require(old.cuts->data==session.data(),"foreign cut activity history");
                if(old.cuts==lp.cuts && old.stamp==lp.stamp && old.context==lp.context && old.modelRevision==lp.modelRevision)return {};
            }
            Cuts::SeparationBudget budget;budget.deadline=deadline;budget.maxWork=o.maxWorkPerNode-stats.work;
            Cuts::SeparationWork work{budget};const auto begin=Clock::now();
            struct Accounting {
                CutRunStatistics& stats;Cuts::SeparationWork& work;Clock::time_point begin;
                ~Accounting(){stats.work+=work.used;stats.managementWork+=work.used;
                    const double seconds=std::chrono::duration<double>(Clock::now()-begin).count();
                    stats.managementSeconds+=seconds;stats.seconds+=seconds;}
            } accounting{stats,work,begin};
            try {
                const auto& definitions=lp.cuts->definitions;
                if(input.routeoptSchedule) {
                    // BbNode::findNonActiveCuts, not the pre-pricing slack test.
                    std::vector<Cuts::CutId> ids;
                    // Read the LP support once, only if a split-memory row is up for
                    // retirement. Keep the exact signed weights and the original start.
                    std::vector<std::vector<int>> local;
                    std::vector<Cuts::CutColumnView> support;
                    std::size_t checks=0,kept=0;
                    for(const auto& c:definitions) {
                        work.check();
                        if(c.requiredForFeasibility || std::abs(lp.duals->cutDuals.at(c.id))>=1e-6)continue;
                        if(m.recheckLmUnion && !result.cutLoop.stopped && c.family==Cuts::CutFamily::LmSrc &&
                           c.byStart.size()>1) {
                            if(!checks)for(std::size_t j=0;j<columns.size();++j) {
                                work.check();
                                const auto weight=lp.lambda[j];
                                require(columns[j].id==j && std::isfinite(weight) && weight>=-TOLERANCE,
                                        "invalid lm union column/weight");
                                if(weight==0)continue;
                                const auto& route=columns[j].route;
                                auto& seq=local.emplace_back();
                                seq.reserve(route.customerSequence.size());
                                for(int id:route.customerSequence){work.check();seq.push_back(session.data()->index.at(id));}
                                support.push_back({seq,weight,route.startKey});
                            }
                            ++checks;
                            if(Rank1Cuts::unionLhs(c,support,work)-c.rhs>o.lm.violationTolerance) {
                                ++kept;
                                continue; // Keep the original row, NOT the temporary union.
                            }
                        }
                        ids.push_back(c.id);
                    }
                    const auto next=ids.empty()?nullptr:removeCuts(session.data(),lp.cuts,ids);
                    work.check();
                    ++stats.managementObservations;stats.managementCandidates+=ids.size();
                    stats.unionChecks+=checks;stats.unionKept+=kept;
                    result.cutActivity={};
                    return next;
                }
                std::vector<long double> lhs(definitions.size(),0);
                for(std::size_t j=0;j<columns.size();++j) {
                    work.check();const double weight=lp.lambda[j];
                    require(columns[j].id==j && std::isfinite(weight) && weight>=-TOLERANCE,"invalid activity column/weight");
                    if(weight==0)continue; // Never threshold away small or signed solver weights.
                    std::vector<int> local;local.reserve(columns[j].route.customerSequence.size());
                    for(int id:columns[j].route.customerSequence){work.check();local.push_back(session.data()->index.at(id));}
                    for(std::size_t i=0;i<definitions.size();++i) {
                        work.check();for(auto unused:local){(void)unused;work.check();}
                        lhs[i]+=static_cast<long double>(weight)*cutCoefficient(definitions[i],local,columns[j].route.startKey);
                    }
                }
                CutActivityState observed;observed.cuts=lp.cuts;observed.stamp=lp.stamp;
                observed.context=lp.context;observed.modelRevision=lp.modelRevision;
                std::size_t rcc=0,lm=0;
                for(const auto& c:definitions)(c.family==Cuts::CutFamily::Rcc?rcc:lm)++;
                const bool rccFull=(o.mode==CutMode::Rcc || o.mode==CutMode::Both) && o.rcc.maxActiveCuts>0 && rcc>=o.rcc.maxActiveCuts;
                const bool lmFull=(o.mode==CutMode::LmSrc || o.mode==CutMode::Both) && o.lm.maxActiveCuts>0 && lm>=o.lm.maxActiveCuts;
                struct Candidate {Cuts::CutId id;std::size_t age;long double slack;Cuts::CutFamily family;};
                std::vector<Candidate> eligible;
                for(std::size_t i=0;i<definitions.size();++i) {
                    work.check();const auto& c=definitions[i];const long double slack=c.rhs-lhs[i];
                    require(std::isfinite(slack) && slack>=-TOLERANCE,"activity snapshot violates a cut");
                    std::size_t age=0;
                    if(std::abs(lp.duals->cutDuals.at(c.id))<=m.dualTolerance && slack>m.slackTolerance) {
                        if(old.cuts)for(const auto& before:old.cuts->definitions)if(before.id==c.id) {
                            if(before.family==c.family && before.customers==c.customers && before.memory==c.memory &&
                                before.memoryMode==c.memoryMode && before.arcMemory==c.arcMemory && before.byStart==c.byStart &&
                                before.rhs==c.rhs && before.numerator==c.numerator && before.denominator==c.denominator &&
                                before.multipliers==c.multipliers && before.vehicleWeights==c.vehicleWeights && old.inactiveClosures.contains(c.id))age=old.inactiveClosures.at(c.id);
                            break;
                        }
                        if(age<std::numeric_limits<std::size_t>::max())++age;
                    }
                    observed.inactiveClosures.emplace(c.id,age);
                    if(!c.requiredForFeasibility && age>=m.inactiveClosures && (c.family==Cuts::CutFamily::Rcc?rccFull:lmFull))
                        eligible.push_back({c.id,age,slack,c.family});
                }
                std::stable_sort(eligible.begin(),eligible.end(),[](const auto& a,const auto& b){
                    if(a.age!=b.age)return a.age>b.age;if(a.slack!=b.slack)return a.slack>b.slack;return a.id<b.id;});
                std::shared_ptr<const CutState> next;
                if(stats.retirementPasses==0 && stats.rounds<o.maxRounds && o.maxUpdatesPerRound>0 &&
                    m.maxRemovalsPerNode>0 && !eligible.empty()) {
                    std::vector<Cuts::CutId> remove;
                    for(const auto& c:eligible) {
                        if(remove.size()>=m.maxRemovalsPerNode)break;
                        work.check();remove.push_back(c.id);
                    }
                    next=removeCuts(session.data(),lp.cuts,remove);
                    // Publication is all-or-nothing even if the last work/time check fails.
                    work.check();
                }
                result.cutActivity=std::move(observed);++stats.managementObservations;
                stats.managementQuotaHits+=rccFull||lmFull;stats.managementCandidates+=eligible.size();
                // Retirement is counted by the caller only when the new state is published.
                return next;
            } catch(const Cuts::SeparationStop& e) {
                if(e.status==Cuts::SeparationStatus::SoftLimit){++stats.softStops;return {};}
                throw Stop{RootCgStatus::TimeLimit,"cut activity inspection time limit"};
            }
        }
        std::shared_ptr<const CutState> shrinkCutMemory(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& input,Clock::time_point deadline,RootCgResult& result) {
            const auto o=effectiveCutOptions(input,result);
            auto& stats=result.cutStatistics;
            if(!o.lm.shrinkMemory || (o.mode!=CutMode::LmSrc && o.mode!=CutMode::Both) ||
                stats.memoryReductionAttempts || !lp.cuts || stats.work>=o.maxWorkPerNode ||
                std::none_of(lp.cuts->definitions.begin(),lp.cuts->definitions.end(),[](const auto& c){return c.family==Cuts::CutFamily::LmSrc;}))return {};
            require(result.status==RootCgStatus::LpConverged && result.snapshot && result.snapshot->bound &&
                lp.phase==RmpPhase::Cost && result.snapshot->lp.cuts==lp.cuts && result.cuts==lp.cuts &&
                result.snapshot->lp.modelRevision==lp.modelRevision && result.snapshot->lp.stamp==lp.stamp &&
                result.snapshot->lp.context==lp.context && result.snapshot->bound->cuts==lp.cuts &&
                result.snapshot->bound->stageId==lp.stageId && result.snapshot->bound->phase==lp.phase &&
                result.snapshot->bound->modelRevision==lp.modelRevision && result.snapshot->bound->stamp==lp.stamp &&
                result.snapshot->bound->context==lp.context && result.snapshot->lp.objective==lp.objective &&
                lp.objective && result.snapshot->bound->rmpObjective==*lp.objective,
                "memory reduction requires current exact closure");
            ++stats.memoryReductionAttempts;
            Cuts::SeparationBudget budget;budget.deadline=deadline;
            budget.maxWork=std::min<std::size_t>(20000,(o.maxWorkPerNode-stats.work)/4);
            std::size_t used=0;const auto began=Clock::now();
            struct Account {CutRunStatistics& s;std::size_t& used;Clock::time_point begin;
                ~Account(){s.work+=used;s.memoryReductionWork+=used;
                    const auto seconds=std::chrono::duration<double>(Clock::now()-begin).count();
                    s.seconds+=seconds;s.memoryReductionSeconds+=seconds;}} account{stats,used,began};
            try {
                auto next=reduceLmSrcMemory(session.data(),lp,columns,budget,&used);
                return next!=lp.cuts?next:nullptr;
            } catch(const Cuts::SeparationStop& e) {
                if(e.status==Cuts::SeparationStatus::SoftLimit){++stats.softStops;return {};}
                throw Stop{RootCgStatus::TimeLimit,"cut memory reduction time limit"};
            }
        }
    // call_cutting.cpp::getSols and Rank1SeparationController: collect only
    // actual node-memory Rank-1 calls, before the next RMP replaces columns.
    void rememberRank1Support(Rank1SupportHistory& history,const RmpLpResult& lp,std::span<const RmpColumn> columns) {
        require(columns.size()==lp.lambda.size(),"Rank-1 support and LP columns disagree");
        std::vector<std::size_t> positive;
        for(std::size_t i=0;i<lp.lambda.size();++i)
            if(lp.lambda[i]>1e-8)positive.push_back(i);
        std::stable_sort(positive.begin(),positive.end(),[&](auto a,auto b){return lp.lambda[a]>lp.lambda[b];});
        std::vector<StageRoute> support;
        support.reserve(positive.size());
        for(auto i:positive)support.push_back(columns[i].route);
        history.push_back(std::move(support));
        if(history.size()>20)history.pop_front(); // SOL_KEEPER_LIMIT
    }
    // C uses the actual pool at the first separation opportunity, not the
    // combined LP support. Empty returns have length zero. A start without
    // columns has no evidence for an automatic upgrade to arc memory.
    std::map<int,Cuts::LmMemoryMode> initialStartModes(const StageProblem& stage,std::span<const RmpColumn> columns,
        const Cuts::LmSrcSeparationOptions& options,bool root,BidirectionalSplitResource axis,const CutState* inherited) {
        using Mode=Cuts::LmMemoryMode;
        if(!options.perStart || stage.externalStarts.empty())return {};
        if(options.mixedOnly) {
            std::map<int,Mode> modes{{stage.originStart.startKey,Mode::Node}};
            for(const auto& start:stage.externalStarts)modes.emplace(start.startKey,Mode::Node);
            return modes;
        }
        struct Length { double sum{}; std::size_t count{}; };
        std::map<int,Length> lengths;
        lengths.try_emplace(stage.originStart.startKey);
        for(const auto& start:stage.externalStarts)lengths.try_emplace(start.startKey);
        for(const auto& column:columns) {
            auto& value=lengths.at(column.route.startKey);
            value.sum+=double(column.route.customerSequence.size());
            ++value.count;
        }
        std::map<int,Mode> modes;
        for(const auto& [key,value]:lengths) {
            const double mean=value.count?value.sum/double(value.count):0.;
            modes.emplace(key,startInArcMemory(options.memoryMode,root,mean,axis)?Mode::Arc:Mode::Node);
        }
        // A child must adopt the exact inherited transitions. Do not reinterpret
        // the parent's rows using a new mean length from the child's columns.
        bool seen=false;
        if(inherited)for(const auto& c:inherited->definitions)if(c.family==Cuts::CutFamily::LmSrc && !c.mixed()) {
            require(c.byStart.size()==modes.size(),"inherited lm-SRC scope differs from node");
            for(auto& [key,mode]:modes) {
                const auto current=c.byStart.at(key).memoryMode;
                require(!seen || current==mode,"inconsistent inherited lm-SRC start modes");
                mode=current;
            }
            seen=true;
        }
        return modes;
    }
    bool startInArcMemory(Cuts::LmMemoryMode mode,bool root,double mean,BidirectionalSplitResource axis) {
        // RouteOpt VRPTW templates benchmarks_tw_{capmain,single}: NODE_MEMORY_ROUTE_LENGTH.
        const double threshold=axis==BidirectionalSplitResource::Capacity?8.:30.;
        return mode==Cuts::LmMemoryMode::Arc || (root && mean>threshold);
    }
        static std::shared_ptr<const CutState> routeoptNextCuts(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& input,Clock::time_point deadline,RootCgResult& result,
            double absoluteGapTolerance,double relativeGapTolerance,Rank1SupportHistory* history,BidirectionalSplitResource axis,
            const RetirementReference* retired) {
            auto& state=result.cutLoop;auto& stats=result.cutStatistics;
            if(retired) {
                require(!state.pendingCuts && result.snapshot && !result.snapshot->bound &&
                    lp.phase==RmpPhase::Cost && lp.status==RmpLpStatus::OptimalRmp && lp.duals && lp.objective &&
                    !lp.softBoxActive && lp.artificialSum && *lp.artificialSum<=TOLERANCE && lp.cuts &&
                    lp.cuts==retired->reduced && lp.cuts==result.cuts && lp.cuts->data==session.data() &&
                    result.snapshot->lp.cuts==lp.cuts && result.snapshot->lp.stamp==lp.stamp &&
                    result.snapshot->lp.modelRevision==lp.modelRevision && result.snapshot->lp.objective==lp.objective &&
                    result.context==lp.context && lp.ng==result.ng && lp.lambda.size()==columns.size() &&
                    std::isfinite(retired->previousBound) && lp.cuts->revision>0 &&
                    retired->previousRevision==lp.cuts->revision-1,"invalid post-retirement LP");
            } else require(result.snapshot && result.snapshot->bound,"missing cut-round pricing reference");
            if(!state.initialized) {
                state.initialized=true;state.rank1Phase=!result.rootNode;
                state.startModes=initialStartModes(session.data()->stage,columns,input.lm,result.rootNode,axis,lp.cuts.get());
                if(!state.startModes.empty())state.refreshArcPhase();
                else {
                    state.arcMemory=startInArcMemory(input.lm.memoryMode,result.rootNode,session.averageRouteLength(),axis);
                    if(lp.cuts)for(const auto& c:lp.cuts->definitions)
                        state.arcMemory|=c.family==Cuts::CutFamily::LmSrc && c.memoryMode==Cuts::LmMemoryMode::Arc;
                }
            }
            const auto o=effectiveCutOptions(input,result);
            stats.rootScheduleUsed=false;
            if(state.stopped)return {};
            if(const auto upper=session.upperBound();upper && result.snapshot && result.snapshot->bound &&
                result.snapshot->bound->lowerBound>=*upper-(absoluteGapTolerance+relativeGapTolerance*std::max(1.,*upper))) {
                stats.stopReason=CutStopReason::IntegerGapClosed;state.stopped=true;return {};
            }
            stats.stopReason=CutStopReason::None;
            auto budget=[&] {Cuts::SeparationBudget b;b.deadline=deadline;
                b.maxWork=std::numeric_limits<std::size_t>::max()/8;b.maxLibraryBytes=o.maxLibraryBytes;return b;};
            std::shared_ptr<const CutRoundInput> round;
            // Pure RCC first at the root. A natural empty round enters the
            // Rank-1 phase immediately, as SET_TAIL_OFF -> CUTTING does upstream.
            for(;;) {
                std::vector<Cuts::CutFamily> families;
                if(o.mode==CutMode::Rcc || o.mode==CutMode::Both)families.push_back(Cuts::CutFamily::Rcc);
                if((state.rank1Phase || o.mode==CutMode::LmSrc) && (o.mode==CutMode::LmSrc || o.mode==CutMode::Both))
                    families.push_back(Cuts::CutFamily::LmSrc);
                std::vector<std::shared_ptr<const CutState>> batches;
                const auto recordBegin=result.cutRounds.size();
                bool incomplete=false;
                for(auto family:families) {
                    auto& record=result.cutRounds.emplace_back();record.family=family;
                    record.oldRevision=record.newRevision=lp.cuts?lp.cuts->revision:0;
                    record.boundBefore=retired?retired->previousBound:result.snapshot->bound->lowerBound;
                    if(retired)record.referenceBeforeRetirement=retired->previousRevision;
                    record.cgWorkSecondsBefore=cgWorkSeconds(result);
                    record.effectiveMaxRounds=o.maxRounds;record.effectiveMaxUpdates=o.maxUpdatesPerRound;
                    record.effectiveMaxWork=o.maxWorkPerNode;record.effectiveMaxActiveRcc=o.rcc.maxActiveCuts;
                    record.effectiveMaxActiveLm=o.lm.maxActiveCuts;record.effectiveStatesPerCustomer=o.lm.maxStatesPerCustomer;
                    if(lp.cuts)for(const auto& c:lp.cuts->definitions)
                        (c.family==Cuts::CutFamily::Rcc?record.activeRccBefore:record.activeLmBefore)++;
                    ++stats.calls;const auto began=Clock::now();
                    auto accept=[&](auto batch,auto commit) {
                        record.status=batch.status;record.message=batch.message;record.discovery=batch.statistics;
                        record.discoveryWork=batch.statistics.work;record.candidateCount=batch.candidates.size();
                        record.discoveryLimit=budget().maxWork;
                        if(Cuts::usableLmBatch(batch.status) && !batch.candidates.empty()) {
                            auto next=commit(batch,&record.commitWork);
                            record.updates=batch.candidates.size();batches.push_back(std::move(next));
                        }
                    };
                    try {
                        if(!round)round=std::make_shared<const CutRoundInput>(session.data(),lp,columns);
                        if(family==Cuts::CutFamily::Rcc) {
                            auto batch=separateRccCuts(session.data(),round->lp,round->columns,o.rcc,budget(),round);
                            accept(std::move(batch),[&](const auto& b,std::size_t* used){return session.withSeparatedRccCuts(b,round->lp,round->columns,budget(),used);});
                        } else {
                            record.averageRouteLength=session.averageRouteLength();
                            if(state.startModes.empty())record.separationMemory=o.lm.memoryMode;
                            else record.separationByStart=state.startModes;
                            if(history && !o.lm.mixedOnly && (result.rootNode || !state.startModes.empty()) && !state.arcMemory)
                                rememberRank1Support(*history,lp,columns);
                            auto batch=separateLmSrcCuts(session.data(),round->lp,round->columns,o.lm,budget(),round);
                            accept(std::move(batch),[&](const auto& b,std::size_t* used){return session.withSeparatedLmSrcCuts(b,round->lp,round->columns,budget(),used);});
                        }
                    } catch(const Cuts::SeparationStop& e) {record.status=e.status;record.message="cut transaction interrupted";}
                      catch(const std::bad_alloc&){record.status=Cuts::SeparationStatus::ResourceLimit;record.message="cut transaction allocation failed";}
                      catch(const std::exception& e){record.status=Cuts::SeparationStatus::Error;record.message=e.what();}
                    record.work=record.discoveryWork+record.commitWork;stats.work+=record.work;
                    record.seconds=std::chrono::duration<double>(Clock::now()-began).count();stats.seconds+=record.seconds;
                    if(record.status==Cuts::SeparationStatus::TimeLimit)throw Stop{RootCgStatus::TimeLimit,record.message};
                    if(record.status==Cuts::SeparationStatus::ResourceLimit)throw Stop{RootCgStatus::ResourceLimit,record.message};
                    if(record.status==Cuts::SeparationStatus::Error)throw Stop{RootCgStatus::Error,record.message};
                    if(record.status==Cuts::SeparationStatus::SoftLimit || record.status==Cuts::SeparationStatus::Partial) {
                        incomplete=true;++stats.softStops;
                    }
                    if(record.status==Cuts::SeparationStatus::Skipped)++stats.skipped;
                }
                if(!batches.empty()) {
                    auto next=std::make_shared<CutState>();next->data=session.data();
                    if(lp.cuts)*next=*lp.cuts;
                    require(next->revision<std::numeric_limits<std::size_t>::max(),"cut revision exhausted");++next->revision;
                    for(const auto& batch:batches)for(const auto& c:batch->definitions) {
                        auto old=std::find_if(next->definitions.begin(),next->definitions.end(),[&](const auto& v){return v.id==c.id;});
                        // Each family owns only its definitions; never replace a
                        // sibling-family update with the source batch's old row.
                        const Cuts::CutDefinition* source=nullptr;
                        if(lp.cuts)for(const auto& v:lp.cuts->definitions)if(v.id==c.id){source=&v;break;}
                        const bool changed=!source || c.memory!=source->memory || c.arcMemory!=source->arcMemory || c.memoryMode!=source->memoryMode ||
                            c.byStart!=source->byStart;
                        if(!changed)continue;
                        if(old==next->definitions.end()) {next->definitions.push_back(c);(c.family==Cuts::CutFamily::Rcc?stats.newRcc:stats.newLm)++;}
                        else {*old=c;++stats.memoryUpdates;}
                    }
                    validateCutState(*next,*session.data());
                    require(!state.pendingCuts,"unclosed cut batch");
                    state.pendingBegin=recordBegin;
                    state.pendingCuts=next;
                    ++stats.rounds;
                    for(auto i=recordBegin;i<result.cutRounds.size();++i) {
                        auto& r=result.cutRounds[i];
                        r.logicalRound=stats.rounds;
                        if(r.updates)r.newRevision=next->revision;
                    }
                    return next;
                }
                if(incomplete) {
                    stats.stopReason=CutStopReason::IncompleteSeparation;
                    // Cuts are optional strengthening, not pricing. The current
                    // exact LP remains certified; stop separation explicitly,
                    // without asserting that no violated cut exists.
                    state.stopped=true;return {};
                }
                if(!state.rank1Phase && (o.mode==CutMode::Both || o.mode==CutMode::LmSrc)) {
                    state.rank1Phase=true;state.tailCounter=0;continue;
                }
                stats.stopReason=CutStopReason::NoUsableCandidate;state.stopped=true;return {};
            }
        }
        // Candidate discovery and atomic commit share a per-node work counter and hard deadline.
        // Only a verified lm checkpoint can survive a SOFT discovery interruption.
        // Every committed state must be repriced, regardless of discovery completeness.
        std::shared_ptr<const CutState> nextCuts(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& input,Clock::time_point deadline,RootCgResult& result,
            double absoluteGapTolerance,double relativeGapTolerance,Rank1SupportHistory* history,BidirectionalSplitResource axis,
            const RetirementReference* retired) {
            if(input.routeoptSchedule)return routeoptNextCuts(session,lp,columns,input,deadline,result,absoluteGapTolerance,relativeGapTolerance,history,axis,retired);
            require(!retired,"retirement reference in ordinary cut loop");
            const auto o=effectiveCutOptions(input,result);
            auto& stats=result.cutStatistics;
            stats.rootScheduleUsed=o.rootSchedule.enabled && result.context.decisions.empty();
            observeRepricing(result,lp);
            stats.stopReason=CutStopReason::None;
            if(stats.rounds>=o.maxRounds){stats.stopReason=CutStopReason::RoundLimit;return {};}
            if(o.maxUpdatesPerRound==0){stats.stopReason=CutStopReason::UpdatesDisabled;return {};}
            if(stats.work>=o.maxWorkPerNode){stats.stopReason=CutStopReason::WorkLimit;return {};}
            if(auto reason=scheduleStop(o,result,absoluteGapTolerance,relativeGapTolerance);reason!=CutStopReason::None){stats.stopReason=reason;return {};}
            auto budget=[&](std::size_t allowance){Cuts::SeparationBudget b;b.deadline=deadline;
                b.maxWork=std::min(allowance,o.maxWorkPerNode-stats.work);b.maxLibraryBytes=o.maxLibraryBytes;return b;};
            std::vector<Cuts::CutFamily> families;
            if(o.mode==CutMode::Rcc || o.mode==CutMode::Both)families.push_back(Cuts::CutFamily::Rcc);
            if(o.mode==CutMode::LmSrc || o.mode==CutMode::Both)families.push_back(Cuts::CutFamily::LmSrc);
            // Alternate the first family after a successful batch; no stale mixed-batch commit.
            if(families.size()==2 && !result.cutRounds.empty() && result.cutRounds.back().updates &&
                result.cutRounds.back().family==Cuts::CutFamily::Rcc)std::reverse(families.begin(),families.end());
            std::shared_ptr<const CutRoundInput> round;
            for(std::size_t attempt=0;attempt<families.size();++attempt) {
                const auto family=families[attempt];
                if(stats.work>=o.maxWorkPerNode)break;
                auto& record=result.cutRounds.emplace_back();record.family=family;
                record.oldRevision=record.newRevision=lp.cuts?lp.cuts->revision:0;
                if(result.cuts)for(const auto& c:result.cuts->definitions)
                    (c.family==Cuts::CutFamily::Rcc?record.activeRccBefore:record.activeLmBefore)++;
                record.effectiveMaxRounds=o.maxRounds;record.effectiveMaxWork=o.maxWorkPerNode;
                record.effectiveMaxUpdates=o.maxUpdatesPerRound;record.effectiveMaxActiveRcc=o.rcc.maxActiveCuts;
                record.effectiveMaxActiveLm=o.lm.maxActiveCuts;record.effectiveStatesPerCustomer=o.lm.maxStatesPerCustomer;
                if(result.snapshot && result.snapshot->bound)record.boundBefore=result.snapshot->bound->lowerBound;
                record.cgWorkSecondsBefore=cgWorkSeconds(result);
                ++stats.calls;const auto begin=Clock::now();const auto workBefore=stats.work;
                const auto remaining=o.maxWorkPerNode-stats.work;
                // Keep work for the other family and later successful rounds.
                // High-order discovery must not consume the entire node budget.
                const auto allowance=remaining-(attempt+1<families.size()?remaining/4:0);
                auto familyEnd=stats.work+allowance;
                std::shared_ptr<const CutState> next;
                auto process=[&](auto& batch,auto commit) {
                    record.discovery=batch.statistics;record.candidateCount=batch.candidates.size();
                    record.discoveryWork=batch.statistics.work;
                    stats.work+=batch.statistics.work;record.status=batch.status;record.message=batch.message;
                    if(!Cuts::usableLmBatch(batch.status) || batch.candidates.empty())return;
                    std::size_t used=0;
                    try{next=commit(batch,budget(familyEnd-stats.work),&used);}catch(...){record.commitWork=used;stats.work+=used;throw;}
                    record.commitWork=used;stats.work+=used;record.updates=batch.candidates.size();
                };
                try {
                    if(!round)round=std::make_shared<const CutRoundInput>(session.data(),lp,columns);
                    if(family==Cuts::CutFamily::Rcc) {
                        record.commitReserve=allowance/8;record.discoveryLimit=allowance-record.commitReserve;
                        auto options=o.rcc;options.maxNewCuts=std::min(options.maxNewCuts,o.maxUpdatesPerRound);
                        auto batch=separateRccCuts(session.data(),round->lp,round->columns,options,budget(record.discoveryLimit),round);
                        process(batch,[&](const auto& b,const auto& limit,std::size_t* used){return session.withSeparatedRccCuts(b,round->lp,round->columns,limit,used);});
                    } else {
                        auto options=o.lm;options.maxUpdates=std::min(options.maxUpdates,o.maxUpdatesPerRound);
                        Cuts::SeparationWork planning{budget(allowance)};
                        std::size_t preparation=0;
                        bool hasArc=options.memoryMode==Cuts::LmMemoryMode::Arc;
                        if(lp.cuts)for(const auto& c:lp.cuts->definitions)hasArc|=c.memoryMode==Cuts::LmMemoryMode::Arc;
                        const std::size_t startCount=options.perStart?1+session.data()->stage.externalStarts.size():1;
                        if(startCount>1)hasArc=true;
                        try{record.commitReserve=estimateLmCommitWork(lp,columns,options.maxUpdates,
                            hasArc?std::max(options.maxArcMemory,std::min(options.maxMemory,std::size_t(session.data()->n()))):
                                std::min(options.maxMemory,std::size_t(session.data()->n())),planning,&preparation,
                                options.maxStatesPerCustomer?std::size_t(session.data()->n()):0,startCount);}
                        catch(...){record.planningWork=planning.used;stats.work+=planning.used;throw;}
                        record.planningWork=planning.used;stats.work+=planning.used;
                        if(o.lm.maxBaseSize>3 && session.data()->n()>=4) {
                            // Fixed validation/commit costs must fit before spreading
                            // discretionary search over later rounds. Capped arithmetic
                            // also handles saturated estimates and very small budgets.
                            const auto available=familyEnd-stats.work;
                            const auto commit=std::min(available,record.commitReserve);
                            const auto fixed=commit+std::min(available-commit,preparation);
                            familyEnd=stats.work+fixed+(available-fixed)/(o.maxRounds-stats.rounds);
                        }
                        const auto left=familyEnd-stats.work;
                        record.discoveryLimit=left>record.commitReserve?left-record.commitReserve:0;
                        auto batch=separateLmSrcCuts(session.data(),round->lp,round->columns,options,budget(record.discoveryLimit),round);
                        process(batch,[&](const auto& b,const auto& limit,std::size_t* used){return session.withSeparatedLmSrcCuts(b,round->lp,round->columns,limit,used);});
                    }
                } catch(const Cuts::SeparationStop& e) {record.status=e.status;record.message="cut commit interrupted; batch discarded";}
                  catch(const std::bad_alloc&) {record.status=Cuts::SeparationStatus::ResourceLimit;record.message="cut commit allocation failed";}
                  catch(const std::exception& e) {record.status=Cuts::SeparationStatus::Error;record.message=e.what();}
                record.seconds=std::chrono::duration<double>(Clock::now()-begin).count();stats.seconds+=record.seconds;
                record.work=stats.work-workBefore;
                if(record.status==Cuts::SeparationStatus::SoftLimit){++stats.softStops;continue;}
                if(record.status==Cuts::SeparationStatus::Partial)++stats.softStops;
                if(record.status==Cuts::SeparationStatus::Skipped){++stats.skipped;continue;}
                if(!Cuts::usableLmBatch(record.status))
                    throw Stop{record.status==Cuts::SeparationStatus::TimeLimit?RootCgStatus::TimeLimit:
                        record.status==Cuts::SeparationStatus::ResourceLimit?RootCgStatus::ResourceLimit:RootCgStatus::Error,record.message};
                if(next) {
                    require(next!=lp.cuts && next->revision>record.oldRevision,"cut batch made no progress");
                    record.newRevision=next->revision;++stats.rounds;
                    for(const auto& c:next->definitions) {
                        const Cuts::CutDefinition* old=nullptr;
                        if(lp.cuts)for(const auto& v:lp.cuts->definitions)if(v.id==c.id){old=&v;break;}
                        if(!old){if(c.family==Cuts::CutFamily::Rcc)++stats.newRcc;else ++stats.newLm;}
                        else if(c.memory!=old->memory || c.arcMemory!=old->arcMemory || c.byStart!=old->byStart)++stats.memoryUpdates;
                    }
                    return next;
                }
            }
            stats.stopReason=stats.work>=o.maxWorkPerNode?CutStopReason::WorkLimit:CutStopReason::NoUsableCandidate;
            return {};
        }
    }
}
