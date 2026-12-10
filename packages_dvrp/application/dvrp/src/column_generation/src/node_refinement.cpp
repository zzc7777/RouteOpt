/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP node refinement policies extracted from root_cg_controller.cpp.
 * Legacy budgets unchanged; optional root-only adaptive scheduling and diagnostics. */
#include "node_cg_internal.hpp"
#include "cut_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    namespace NodeCgDetail {
        namespace {
            void require(bool ok, const char* why) {
                if(!ok)throw std::runtime_error(std::string("root CG: ")+why);
            }
            CutOptions effectiveCutOptions(const CutOptions& input,const RootCgResult& result) {
                auto o=input;
                // Restriction-free root, independent of its numeric node ID.
                if(input.rootSchedule.enabled && result.context.decisions.empty()) {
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
                    break;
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
            const auto selection=selectCandidate(s,result.context,lp,columns);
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
                std::vector<long double> lhs(definitions.size(),0);
                for(std::size_t j=0;j<columns.size();++j) {
                    work.check();const double weight=lp.lambda[j];
                    require(columns[j].id==j && std::isfinite(weight) && weight>=-TOLERANCE,"invalid activity column/weight");
                    if(weight==0)continue; // Never threshold away small or signed solver weights.
                    std::vector<int> local;local.reserve(columns[j].route.customerSequence.size());
                    for(int id:columns[j].route.customerSequence){work.check();local.push_back(session.data()->index.at(id));}
                    for(std::size_t i=0;i<definitions.size();++i) {
                        work.check();for(auto unused:local){(void)unused;work.check();}
                        lhs[i]+=static_cast<long double>(weight)*cutCoefficient(definitions[i],local);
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
                                before.memoryMode==c.memoryMode && before.arcMemory==c.arcMemory &&
                                before.rhs==c.rhs && before.numerator==c.numerator && before.denominator==c.denominator &&
                                before.multipliers==c.multipliers && old.inactiveClosures.contains(c.id))age=old.inactiveClosures.at(c.id);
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
        // Candidate discovery and atomic commit share a per-node work counter and hard deadline.
        // Only a verified lm checkpoint can survive a SOFT discovery interruption.
        // Every committed state must be repriced, regardless of discovery completeness.
        std::shared_ptr<const CutState> nextCuts(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& input,Clock::time_point deadline,RootCgResult& result,
            double absoluteGapTolerance,double relativeGapTolerance) {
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
                    if(family==Cuts::CutFamily::Rcc) {
                        record.commitReserve=allowance/8;record.discoveryLimit=allowance-record.commitReserve;
                        auto options=o.rcc;options.maxNewCuts=std::min(options.maxNewCuts,o.maxUpdatesPerRound);
                        auto batch=separateRccCuts(session.data(),lp,columns,options,budget(record.discoveryLimit));
                        process(batch,[&](const auto& b,const auto& limit,std::size_t* used){return session.withSeparatedRccCuts(b,lp,columns,limit,used);});
                    } else {
                        auto options=o.lm;options.maxUpdates=std::min(options.maxUpdates,o.maxUpdatesPerRound);
                        Cuts::SeparationWork planning{budget(allowance)};
                        std::size_t preparation=0;
                        bool hasArc=options.memoryMode==Cuts::LmMemoryMode::Arc;
                        if(lp.cuts)for(const auto& c:lp.cuts->definitions)hasArc|=c.memoryMode==Cuts::LmMemoryMode::Arc;
                        try{record.commitReserve=estimateLmCommitWork(lp,columns,options.maxUpdates,
                            hasArc?std::max(options.maxArcMemory,std::min(options.maxMemory,std::size_t(session.data()->n()))):
                                std::min(options.maxMemory,std::size_t(session.data()->n())),planning,&preparation,
                                options.maxStatesPerCustomer?std::size_t(session.data()->n()):0);}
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
                        auto batch=separateLmSrcCuts(session.data(),lp,columns,options,budget(record.discoveryLimit));
                        process(batch,[&](const auto& b,const auto& limit,std::size_t* used){return session.withSeparatedLmSrcCuts(b,lp,columns,limit,used);});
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
                        else if(c.memory!=old->memory || c.arcMemory!=old->arcMemory)++stats.memoryUpdates;
                    }
                    return next;
                }
            }
            stats.stopReason=stats.work>=o.maxWorkPerNode?CutStopReason::WorkLimit:CutStopReason::NoUsableCandidate;
            return {};
        }
    }
}
