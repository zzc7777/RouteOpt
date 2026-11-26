/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP node refinement policies extracted from root_cg_controller.cpp.
 * No change to cut families, budgets, commit validation or ordering. */
#include "node_cg_internal.hpp"
#include "cut_controller.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    namespace NodeCgDetail {
        namespace {
            void require(bool ok, const char* why) {
                if(!ok)throw std::runtime_error(std::string("root CG: ")+why);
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
        if(progress.previousBound && (bound.lowerBound-*progress.previousBound)<=o.ng.minimumRelativeImprovement*std::max(1.,std::abs(*progress.previousBound)))progress.ordinaryStopped=true;
        const bool ordinary=!progress.ordinaryStopped && result.ngAugmentations<o.ng.maxAugmentationRounds && elapsed()<o.timeLimitSeconds*o.ng.augmentationTimeFraction;
        std::shared_ptr<const NgState> next;
        if(mandatory && result.ngMandatoryAugmentations>=o.ng.mandatoryRoundsBeforeFull) {
            next=fullNgState(*result.ng);++result.ngFullFallbacks;
        } else if(mandatory || ordinary)for(auto j:repeated) {
            remaining();next=strengthenNg(*result.ng,columns[j].route,mandatory?s.customers.size():o.ng.softMaxSize);
            if(next)break;
        }
        require(!mandatory || bool(next),"mandatory ng refinement made no progress");
        return {std::move(next),mandatory};
    }
        void validateCutOptions(const CutOptions& o) {
            require(o.mode==CutMode::Off || o.mode==CutMode::Rcc || o.mode==CutMode::LmSrc || o.mode==CutMode::Both,"unknown cut mode");
            require(o.scope==CutScope::RootOnly || o.scope==CutScope::EveryNode,"unknown cut scope");
            if(o.mode==CutMode::Off)return;
            require(std::isfinite(o.rcc.violationTolerance) && o.rcc.violationTolerance>0 &&
                std::isfinite(o.lm.violationTolerance) && o.lm.violationTolerance>0 &&
                std::isfinite(o.lm.supportTolerance) && o.lm.supportTolerance>=0,"invalid cut tolerance");
        }
        // Candidate discovery and atomic commit share a per-node work counter and hard deadline.
        // Only a verified lm checkpoint can survive a SOFT discovery interruption.
        // Every committed state must be repriced, regardless of discovery completeness.
        std::shared_ptr<const CutState> nextCuts(StageSolveSession& session,const RmpLpResult& lp,
            std::span<const RmpColumn> columns,const CutOptions& o,Clock::time_point deadline,RootCgResult& result) {
            auto& stats=result.cutStatistics;
            if(stats.rounds>=o.maxRounds || o.maxUpdatesPerRound==0 || stats.work>=o.maxWorkPerNode)return {};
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
                ++stats.calls;const auto begin=Clock::now();const auto workBefore=stats.work;
                const auto remaining=o.maxWorkPerNode-stats.work;
                // Keep work for the other family and later successful rounds.
                // High-order discovery must not consume the entire node budget.
                auto allowance=remaining-(attempt+1<families.size()?remaining/4:0);
                if(family==Cuts::CutFamily::LmSrc && o.lm.maxBaseSize>3 && session.data()->n()>=4)
                    allowance=std::min(allowance,remaining/(o.maxRounds-stats.rounds));
                const auto familyEnd=stats.work+allowance;
                std::shared_ptr<const CutState> next;
                auto process=[&](auto& batch,auto commit) {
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
                        try{record.commitReserve=estimateLmCommitWork(lp,columns,options.maxUpdates,
                            std::min(options.maxMemory,std::size_t(session.data()->n())),planning);}
                        catch(...){record.planningWork=planning.used;stats.work+=planning.used;throw;}
                        record.planningWork=planning.used;stats.work+=planning.used;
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
                        else if(c.memory!=old->memory)++stats.memoryUpdates;
                    }
                    return next;
                }
            }
            return {};
        }
    }
}
