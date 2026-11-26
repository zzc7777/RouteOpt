/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Resource propagation, exact dominance and predecessor recovery adapted from
 * pricing_functors.hpp, dominance.hpp, write_columns_from_pricing.hpp.
 * DVRP: start-specific resources, independent sink, optional ng/RCC/lm-SRC, stable indices.
 * Stage validation mirrors the independent production RMP boundary. */
#include "pricing_internal.hpp"
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include <iterator>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    using namespace PricingDetail;
    struct DVRP_PricingController::Impl {
        PreparedStage data;
        SearchWorkspace workspace;
        std::optional<BucketGraph> graph;
        std::size_t graphBucketCount{};
        Impl(std::shared_ptr<const StageData> s,const BranchContext& c):data(std::move(s),c){}
    };
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s):DVRP_PricingController(s,BranchContext{}){}
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s,const BranchContext& c)
        :DVRP_PricingController(std::make_shared<const StageData>(s),c){}
    DVRP_PricingController::DVRP_PricingController(std::shared_ptr<const StageData> s,const BranchContext& c)
        :impl_(std::make_unique<Impl>(std::move(s),c)){}
    void DVRP_PricingController::bindNg(std::shared_ptr<const NgState> state) {
        if(state)validateNgState(*state,*impl_->data.shared);
        impl_->data.ng=std::move(state);
    }
    void DVRP_PricingController::bindCuts(std::shared_ptr<const CutState> state) {
        if(state)validateCutState(*state,*impl_->data.shared);
        impl_->data.cuts=std::move(state);
    }
    void DVRP_PricingController::bindContext(const BranchContext& c) {
        impl_->data.context=normalizeBranches(impl_->data.stage,c);
    }
    DVRP_PricingController::~DVRP_PricingController()=default;
    PricingResult DVRP_PricingController::price(const RmpDuals& d,const PricingOptions& o) const {
        const auto began=Clock::now();
        PricingResult r;r.stageId=impl_->data.stage.stageId;r.modelRevision=d.modelRevision;r.phase=d.phase;r.backend=o.backend;
        r.context=impl_->data.context;r.level=o.level;r.stamp=d.stamp;r.cuts=impl_->data.cuts;
        try {
            auto require=[](bool ok,const char* why){if(!ok)throw std::invalid_argument(why);};
            require(o.backend==PricingBackend::PlainLabeling || o.backend==PricingBackend::BucketGraph,"unknown pricing backend");
            require(std::isfinite(o.timeLimitSeconds) && o.timeLimitSeconds>=0,"invalid time limit");
            require(o.backend!=PricingBackend::BucketGraph || o.bucketCount>0,"bucketCount must be positive");
            require(o.maxNegativeRoutesPerStart>0,"negative route batch size must be positive");
            require(o.level==PricingLevel::Exact || o.level==PricingLevel::Light || o.level==PricingLevel::Heavy,"unknown pricing level");
            if(o.level!=PricingLevel::Exact)
                require(std::isfinite(o.heuristicTimeLimitSeconds)&&o.heuristicTimeLimitSeconds>=0,"invalid heuristic time quota");
            require(d.phase==RmpPhase::Feasibility || d.phase==RmpPhase::Cost,"invalid RMP phase");
            const auto& data=impl_->data;const auto& s=data.stage;
            require(d.stageId==s.stageId,"dual stage mismatch");
            validateCutDuals(data.cuts,d);
            require(!data.cuts || data.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            require(data.ng==d.ng && d.stamp.ngRevision==(data.ng?data.ng->revision:0),"dual ng domain mismatch");
            if(data.ng) {
                const auto rows=ngBranchRows(data.context);
                require(rows.size()==d.branches.size(),"branch dual count mismatch");
                for(const auto& a:rows)require(d.branches.contains(a)&&std::isfinite(d.branches.at(a)),"missing branch dual");
            } else require(d.branches.empty(),"branch dual without ng mode");
            require(d.context==data.context,"dual node/branch context mismatch");
            require(d.customers.size()==s.customers.size() && d.externalStarts.size()==s.externalStarts.size(),"dual key count mismatch");
            for(const auto& c:s.customers)require(d.customers.contains(c.id)&&std::isfinite(d.customers.at(c.id)),"missing/nonfinite customer dual");
            for(const auto& k:s.externalStarts)require(d.externalStarts.contains(k.startKey)&&std::isfinite(d.externalStarts.at(k.startKey)),"missing/nonfinite external dual");
            Budget budget{began,o};budget.check();
            const RoundCosts costs(data,d,budget);
            bool quotaReached=false;
            auto solveStart=[&](const StartSpec& start) {
                Work w(data,start,d,budget,r.statistics,&impl_->workspace,&costs);
                try {
                if(o.backend==PricingBackend::PlainLabeling)runPlain(w);
                else {
                    const BucketGraph* graph=nullptr;std::optional<BucketGraph> fresh;
                    if(o.cacheBucketGraph && impl_->graph && impl_->graphBucketCount==o.bucketCount) {
                        const auto& g=*impl_->graph;
                        if(g.buckets.size()>o.maxGraphNodes || g.adjacencyEntries>o.maxGraphArcs)
                            throw Interrupted{PricingStatus::ResourceLimit,"cached graph exceeds current budget"};
                        ++r.statistics.graphCacheHits;
                        r.statistics.bucketNodes+=g.buckets.size();r.statistics.bucketArcs+=g.successorEntries;
                        r.statistics.dependencyArcs+=g.dependencyEntries;graph=&g;
                    } else {
                        fresh=buildBucketGraph(w);++r.statistics.graphBuilds;
                        if(o.cacheBucketGraph) {
                            impl_->graph=std::move(fresh);impl_->graphBucketCount=o.bucketCount;graph=&*impl_->graph;
                        } else graph=&*fresh;
                    }
                    budget.check();runBucket(w,*graph);
                }
                } catch(const HeuristicQuotaReached&) { quotaReached=true; }
                // Recovery obeys the hard deadline, NOT an exhausted soft search quota.
                auto answer=w.result();
                auto candidates=w.candidates(answer);
                r.candidates.insert(r.candidates.end(),std::make_move_iterator(candidates.begin()),std::make_move_iterator(candidates.end()));
                if(o.level==PricingLevel::Exact)r.starts.push_back(std::move(answer));
            };
            solveStart(s.originStart);
            for(const auto& start:s.externalStarts)solveStart(start);
            budget.check();
            if(o.level==PricingLevel::Exact){r.status=PricingStatus::Complete;r.message="all starts completely priced";}
            else {r.status=quotaReached?PricingStatus::HeuristicLimit:PricingStatus::HeuristicFinished;r.message="heuristic candidates only; no pricing certificate";}
        }catch(const HeuristicQuotaReached&){r.status=PricingStatus::HeuristicLimit;r.message="heuristic search quota; no pricing certificate";}
        catch(const Interrupted& e){r.status=e.status;r.message=e.message;}
        catch(const std::bad_alloc&){r.status=PricingStatus::ResourceLimit;r.message="pricing allocation failed";}
        catch(const std::exception& e){r.status=PricingStatus::Error;r.message=e.what();}
        if(r.status!=PricingStatus::Complete && r.status!=PricingStatus::HeuristicFinished && r.status!=PricingStatus::HeuristicLimit){r.starts.clear();r.candidates.clear();}
        r.seconds=std::chrono::duration<double>(Clock::now()-began).count();
        return r;
    }
}
