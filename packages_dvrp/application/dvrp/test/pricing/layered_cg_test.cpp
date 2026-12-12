#include "bp_controller.hpp"
#include "stage_reference.hpp"
#include "simulation_controller.hpp"
#include "../cuts/cut_test_support.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <sstream>
#include <iomanip>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
namespace RouteOpt::Application::DVRP::RootCgDetail {RootCgBound computeBound(const StageProblem&,const RmpLpResult&,const PricingResult&);void validateHeuristicResult(const StageProblem&,const RmpLpResult&,const PricingResult&,PricingBackend);
std::string heuristicEscalationReason(bool,PricingStatus,std::size_t,std::size_t,std::size_t);}
namespace {
void check(bool x,const char* why){if(!x)throw std::runtime_error(why);}
void close(double x,double y){check(std::isfinite(x)&&std::isfinite(y)&&std::abs(x-y)<1e-6,"oracle objective mismatch");}
StageProblem sample(){StageProblem s;s.stageId=3;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};s.customers={{3,{10,0},1,0,80,0},{8,{10,0},1,0,80,0},{19,{10,0},1,0,80,0}};return s;}
void auditEarlyTrace(const RootCgResult& r,const RootCgOptions& o,bool fullMode=true){
    auto expected=PricingLevel::Light;std::size_t productive=0,softProductive=0;std::optional<double> firstExact;
    bool deferred=false;
    for(const auto& it:r.iterations){
        if(it.pricingStatus){
            check(it.pricingLevel==expected,"heuristic level did not follow the recorded policy");
            check(it.pricingStartedSeconds.has_value(),"pricing start time not recorded");
            if(it.pricingLevel==PricingLevel::Exact){
                if(!firstExact)firstExact=it.pricingStartedSeconds;
                check(it.heuristicCandidates==0 && it.heuristicEscalationReason.empty(),"EXACT uses heuristic scheduling fields");
                check(!it.pricingStatistics || it.pricingStatistics->heuristicBatchStops==0,"EXACT stopped at heuristic batch");
                const bool restart=deferred && it.pricingStatus==PricingStatus::Complete && it.addedColumns;
                check(it.heuristicRestartedAfterExact==restart,"deferred heuristic cycle not consumed by actual complete EXACT supply");
                check(it.heuristicRestartReason==(restart?"productive-soft-limit-deferred":""),"restart reason mismatch");
                if(restart){expected=PricingLevel::Light;productive=softProductive=0;deferred=false;}
            }else{
                check(!it.heuristicRestartedAfterExact && it.heuristicRestartReason.empty(),"heuristic call restarts itself");
                check(!it.bound && it.minimumReducedCosts.empty(),"heuristic iteration published exact proof");
                if(it.addedColumns && o.earlySupply.enabled){++productive;if(*it.pricingStatus==PricingStatus::HeuristicLimit)++softProductive;}
                check(it.heuristicProductiveRounds==productive,"productive counter not isolated/reset");
                check(it.heuristicProductiveSoftLimitRounds==softProductive,"productive soft-limit counter not isolated/reset");
                check(it.heuristicCandidates>=it.addedColumns,"added more routes than returned candidates");
                std::string expectedReason;
                if(!it.addedColumns)expectedReason="no-new-columns";
                else if(!o.earlySupply.enabled && *it.pricingStatus==PricingStatus::HeuristicLimit)expectedReason="legacy-soft-limit";
                else if(o.earlySupply.enabled && *it.pricingStatus==PricingStatus::HeuristicLimit && softProductive>=o.earlySupply.maxProductiveSoftLimitRoundsPerLevel)expectedReason="productive-soft-limit-round-limit";
                check(it.heuristicEscalationReason==expectedReason,"upgrade does not depend on actual progress");
                if(o.earlySupply.restartAfterExact && fullMode && it.phase==RmpPhase::Cost &&
                   expectedReason=="productive-soft-limit-round-limit")deferred=true;
                if(!expectedReason.empty()){expected=expected==PricingLevel::Light?PricingLevel::Heavy:PricingLevel::Exact;productive=softProductive=0;}
                if(!o.earlySupply.enabled || !o.earlySupply.stopAfterBatch)
                    check(!it.pricingStatistics || it.pricingStatistics->heuristicBatchStops==0,"disabled batch early exit still used");
            }
        }
        if(it.action=="enter cost phase" || it.action.find("rebuild")!=std::string::npos ||
            it.action.find("ng refinement")!=std::string::npos || it.action.find("ng augmentation")!=std::string::npos ||
            it.action=="clean zero nonbasic columns; reoptimize and reprice"){expected=PricingLevel::Light;productive=softProductive=0;deferred=false;}
    }
    check(firstExact==r.firstExactSeconds,"first EXACT timestamp is not the first invocation");
}
void earlyPolicy(){
    using RootCgDetail::heuristicEscalationReason;
    check(RootCgOptions(PricingBackend::PlainLabeling).earlySupply.maxProductiveSoftLimitRoundsPerLevel==32,"default productive soft-limit cap changed");
    check(!RootCgOptions(PricingBackend::PlainLabeling).earlySupply.stopAfterBatch,"batch early exit unexpectedly enabled by default");
    check(!RootCgOptions(PricingBackend::PlainLabeling).earlySupply.restartAfterExact,"restart unexpectedly enabled by default");
    for(auto status:{PricingStatus::HeuristicFinished,PricingStatus::HeuristicLimit}){
        check(heuristicEscalationReason(true,status,0,0,32)=="no-new-columns","duplicate-only/empty batch must upgrade");
        for(std::size_t productive=1;productive<32;++productive)
            check(heuristicEscalationReason(true,status,1,productive,32).empty(),"productive soft-limit upgraded prematurely");
        check(heuristicEscalationReason(true,status,1,32,32)==(status==PricingStatus::HeuristicLimit?"productive-soft-limit-round-limit":""),"normal supply was capped or soft retry cap ignored");
        check(heuristicEscalationReason(false,status,1,0,32)==(status==PricingStatus::HeuristicLimit?"legacy-soft-limit":""),"off switch did not restore legacy behavior");
    }
    for(std::size_t soft:{0,1,31,32,64})check(heuristicEscalationReason(true,PricingStatus::HeuristicFinished,1,soft,32).empty(),"normal completed supply triggers soft cap");
    std::size_t softContinuations=0,capUpgrades=0,phaseResets=0,cutRebuilds=0,ngRebuilds=0,twoRoundUpgrades=0;
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(bool enabled:{false,true})for(bool batchStop:{false,true})
    for(std::size_t cap:{1,2,32}){
        auto s=sample();s.externalStarts={{3,StartKind::External,99,{10,0},0,2}};
        RootCgOptions o(backend);o.useHeuristicPricing=true;o.earlySupply.enabled=enabled;o.earlySupply.stopAfterBatch=batchStop;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=cap;
        o.addInitialRoutes=false;o.lightMaxLabels=o.heavyMaxLabels=3;o.pricing.maxNegativeRoutesPerStart=16;
        o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;
        auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::LpConverged,r.message.c_str());
        close(*r.snapshot->lp.routeCost,*solveFullLp(enumerateStage(s)).routeCost);auditEarlyTrace(r,o);
        for(const auto& it:r.iterations){
            softContinuations+=it.pricingStatus==PricingStatus::HeuristicLimit && it.addedColumns && it.heuristicEscalationReason.empty();
            capUpgrades+=it.heuristicEscalationReason=="productive-soft-limit-round-limit";
            phaseResets+=it.action=="enter cost phase";
        }
    }
    // Actual cut-domain rebuilds must reset the same local schedule, not only Phase changes.
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        auto s=sample();RootCgOptions o(backend);o.useHeuristicPricing=true;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;
        o.cuts.mode=CutMode::LmSrc;o.cuts.scope=CutScope::EveryNode;o.pricing.maxNegativeRoutesPerStart=1;
        auto r=DVRP_RootCgController{}.solve(s,{0,BranchStrategy::StartDirectedArc,{}},o);
        check(r.status==RootCgStatus::LpConverged,r.message.c_str());close(*r.snapshot->lp.routeCost,40);auditEarlyTrace(r,o);
        for(const auto& it:r.iterations)cutRebuilds+=it.action=="commit cuts and rebuild Phase-I";
        o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=0;
        check(DVRP_RootCgController{}.solve(s,o).status==RootCgStatus::Error,"zero productive-round cap accepted");
    }
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        RootCgOptions o(backend);o.useHeuristicPricing=true;o.addInitialRoutes=false;
        o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=2;o.pricing.maxNegativeRoutesPerStart=16;
        auto constrained=sample();constrained.customers.push_back({25,{10,0},1,0,80,0});constrained.customers.push_back({31,{10,0},1,0,80,0});
        for(std::size_t quota:{8,10,12,16}){
            o.lightMaxLabels=o.heavyMaxLabels=quota;o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;
            auto actual=DVRP_RootCgController{}.solve(constrained,o);check(actual.status==RootCgStatus::LpConverged,actual.message.c_str());auditEarlyTrace(actual,o);
            close(*actual.snapshot->lp.routeCost,*solveFullLp(enumerateStage(constrained)).routeCost);
            for(const auto& it:actual.iterations)twoRoundUpgrades+=it.heuristicEscalationReason=="productive-soft-limit-round-limit" && it.heuristicProductiveSoftLimitRounds==2;
        }
        // Regression for C201: normal useful supply must not upgrade after 32
        // calls. Forty mandatory singleton columns have an analytical full LP.
        auto many=sample();many.customers.clear();many.originStart.remainingCapacity=1;
        for(int j=1;j<=40;++j)many.customers.push_back({j,{10,0},1,0,80,0});
        o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;o.earlySupply.stopAfterBatch=true;o.pricing.maxNegativeRoutesPerStart=1;
        o.lightMaxLabels=o.heavyMaxLabels=5000;
        auto normal=DVRP_RootCgController{}.solve(many,o);check(normal.status==RootCgStatus::LpConverged,normal.message.c_str());auditEarlyTrace(normal,o);close(*normal.snapshot->lp.routeCost,800);
        std::size_t longest=0;for(const auto& it:normal.iterations)if(it.pricingStatus==PricingStatus::HeuristicFinished && it.addedColumns){
            longest=std::max(longest,it.heuristicProductiveRounds);check(it.heuristicEscalationReason.empty() && it.heuristicProductiveSoftLimitRounds==0,"normal supply wrongly forced upgrade");}
        check(longest>=40,"normal >32-call regression not exercised");
        o.earlySupply.stopAfterBatch=false;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=2;
        // Seed a non-elementary ng LP with a nonbinary undirected flow. Full-memory
        // fallback removes these routes and rebuilds a new Phase-I in the SAME node.
        auto s=CutTest::sample();s.externalStarts.clear();s.customers.push_back({17,{10,0},1,0,90,0});
        s.originStart.remainingCapacity=4;for(auto& c:s.customers)c.location={10,0};
        StageSolveSession session(s);auto ng=makeNgState(session.data(),1);
        NodeState node{{0,BranchStrategy::StartUndirectedEdge,{}},session.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng};
        o.ng.enabled=true;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;o.ng.mandatoryRoundsBeforeFull=0;
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message.c_str());auditEarlyTrace(r,o);
        close(*r.snapshot->lp.routeCost,20);check(r.ngFullFallbacks && r.ngFilteredColumns,"actual ng rebuild fixture did not run");
        for(const auto& it:r.iterations)ngRebuilds+=it.action=="mandatory ng refinement";
    }
    std::cout<<"soft continuations="<<softContinuations<<" cap upgrades="<<capUpgrades<<" phase resets="<<phaseResets<<" cut rebuilds="<<cutRebuilds
             <<" ng rebuilds="<<ngRebuilds<<" two-productive-soft-limit upgrades="<<twoRoundUpgrades<<'\n';
    check(softContinuations && capUpgrades && phaseResets && cutRebuilds && ngRebuilds && twoRoundUpgrades,"early policy wiring fixture missed a transition");
}
bool hasAlternatingSoftSupply(const RootCgResult& r){
    std::size_t state=0,firstSoftCount=0;PricingLevel level=PricingLevel::Light;
    for(const auto& it:r.iterations){
        if(it.pricingStatus && it.pricingLevel!=PricingLevel::Exact && it.addedColumns){
            if(it.pricingLevel!=level){state=0;level=it.pricingLevel;}
            if(*it.pricingStatus==PricingStatus::HeuristicLimit){
                if(state==2){check(it.heuristicProductiveSoftLimitRounds==firstSoftCount+1,"normal useful supply erased prior soft-limit progress");return true;}
                state=1;firstSoftCount=it.heuristicProductiveSoftLimitRounds;
            }else if(*it.pricingStatus==PricingStatus::HeuristicFinished && state){
                check(it.heuristicProductiveSoftLimitRounds==firstSoftCount,"Finished changed accumulated soft-limit count");state=2;
            }
        }
        if(!it.heuristicEscalationReason.empty() || it.action=="enter cost phase" || it.action.find("rebuild")!=std::string::npos ||
            it.action.find("ng refinement")!=std::string::npos || it.action.find("ng augmentation")!=std::string::npos)state=0;
    }return false;
}
void alternatingSoftSupply(){
    // Fixed-data search, not timing injection: every trial uses an unchanged
    // stage and options for the entire real NodeSolver call. The first matching
    // fixture is printed so the deterministic regression can be narrowed later.
    std::mt19937 rng(20261130);bool observed=false;
    for(int trial=0;trial<32 && !observed;++trial){
        auto s=sample();s.customers.clear();s.originStart.remainingCapacity=4;
        for(int j=0;j<5;++j)s.customers.push_back({3+7*j,{double(1+rng()%12),double(rng()%6)},1,0,90,0});
        s.externalStarts={{3,StartKind::External,91,{double(rng()%8),double(rng()%8)},double(rng()%4),2},
                          {17,StartKind::External,92,{double(rng()%8),double(rng()%8)},double(rng()%4),3}};
        const auto oracle=solveFullLp(enumerateStage(s));check(oracle.routeCost.has_value(),"alternating fixture full LP infeasible");
        for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(bool stop:{false,true})
        for(std::size_t quota:{8,12,20}){
            if(observed)break;
            RootCgOptions o(backend);o.useHeuristicPricing=true;o.addInitialRoutes=false;o.earlySupply.stopAfterBatch=stop;
            o.pricing.maxNegativeRoutesPerStart=2;o.lightMaxLabels=o.heavyMaxLabels=quota;
            o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;
            const auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::LpConverged,r.message.c_str());
            auditEarlyTrace(r,o);close(*r.snapshot->lp.routeCost,*oracle.routeCost);
            if(hasAlternatingSoftSupply(r)){
                observed=true;std::cout<<"alternating supply seed=20261130 trial="<<trial<<" backend="<<int(backend)<<" batchStop="<<stop<<" quota="<<quota<<'\n';
                for(const auto& c:s.customers)std::cout<<"alternating customer "<<c.id<<' '<<c.location.x<<' '<<c.location.y<<'\n';
                for(const auto& k:s.externalStarts)std::cout<<"alternating start "<<k.startKey<<' '<<k.location.x<<' '<<k.location.y<<' '<<k.startTime<<' '<<k.remainingCapacity<<'\n';
            }
        }
    }
    check(observed,"real productive soft-Finished-soft sequence was not exercised");
}
void auditBp(const StageProblem& s,const EnumeratedStage& all,const MipReferenceResult& mip,const BpResult& r){
    if(mip.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,"independent full MIP infeasibility mismatch");return;}
    check(r.status==BpStatus::Optimal && r.upperBound && r.lowerBound && r.incumbent,r.message.c_str());
    close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-6,"early supply invalidated BP lower bound");
    std::map<int,int> clients,starts;double cost=0;for(const auto& c:s.customers)clients[c.id]=0;for(const auto& k:s.externalStarts)starts[k.startKey]=0;
    for(const auto& route:r.incumbent->routes){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return x.route.startKey==route.startKey && x.route.customerSequence==route.customerSequence;});
        check(it!=all.routes().end(),"integer witness outside independent elementary universe");cost+=it->cost;
        for(int id:route.customerSequence)++clients.at(id);if(route.startKey)++starts.at(route.startKey);}
    for(auto [id,n]:clients)check(n==1,"customer coverage");for(auto [id,n]:starts)check(n==1,"external choice coverage");close(cost,*mip.routeCost);
}
void earlyMatrix(){
    auto s=CutTest::sample();std::size_t calls=0,witnesses=0;
    const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    for(auto strategy:CutTest::strategies)for(bool relaxed:{false,true})for(bool cutsOn:{false,true}){
        auto data=std::make_shared<const StageData>(s);auto ng=relaxed?makeNgState(data,1):nullptr;
        RouteOpt::Cuts::CutId id=1;auto cuts=cutsOn?appendRccCuts(data,{},{{3,5,8}},id):nullptr;
        if(cutsOn)cuts=appendLmSrcCuts(data,cuts,{{{3,5,8},{3,5,8}},{{3},{3,5}}},id);
        for(bool use:{false,true}){
            const int key=(strategy==BranchStrategy::AggregatedDirectedArc||strategy==BranchStrategy::AggregatedUndirectedEdge)?-1:3;
            BranchContext ctx=normalizeBranches(s,{1,strategy,{ArcDecision{{key,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,5}},use}}});
            auto routes=CutTest::universe(s,ctx,ng);DVRP_PricingController engine(data,ctx);engine.bindNg(ng);engine.bindCuts(cuts);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(auto backend:CutTest::backends){
                RmpDuals d;d.stageId=s.stageId;d.modelRevision=1;d.phase=phase;d.context=ctx;d.ng=ng;d.cuts=cuts;d.stamp={1,ng?ng->revision:0,cuts?cuts->revision:0};
                for(const auto& c:s.customers)d.customers[c.id]=30;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=12;
                if(ng)for(const auto& a:ngBranchRows(ctx))d.branches[a]=4;
                if(cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=-3;
                for(auto level:{PricingLevel::Light,PricingLevel::Heavy})for(std::size_t batch:{1,16})for(bool batchStop:{false,true}){
                    PricingOptions o;o.backend=backend;o.level=level;o.heuristicEarlySupply=batchStop;o.maxNegativeRoutesPerStart=batch;o.heuristicTimeLimitSeconds=30;
                    const auto p=engine.price(d,o);++calls;
                    check(p.status==PricingStatus::HeuristicFinished || p.status==PricingStatus::HeuristicLimit,p.message.c_str());check(p.starts.empty(),"mixed-domain heuristic proof");
                    std::map<int,std::size_t> count;std::set<std::pair<int,std::vector<int>>> seen;
                    for(const auto& candidate:p.candidates){
                        check(++count[candidate.route.startKey]<=batch,"mixed-domain batch overflow");
                        check(seen.emplace(candidate.route.startKey,candidate.route.customerSequence).second,"duplicate mixed-domain column");
                        auto found=std::find_if(routes.begin(),routes.end(),[&](const auto& x){return x.route.startKey==candidate.route.startKey && x.route.customerSequence==candidate.route.customerSequence;});
                        check(found!=routes.end(),"mixed-domain candidate outside independent domain");close(found->cost,candidate.cost);close(CutTest::mixedRc(*found,d),candidate.reducedCost);++witnesses;
                        check(candidate.reducedCost<-1e-5,"early supply returned a nonnegative candidate");
                    }
                }
                PricingOptions exact;exact.backend=backend;exact.heuristicEarlySupply=true;exact.heuristicMaxLabels=0;exact.heuristicTimeLimitSeconds=0;
                const auto proof=engine.price(d,exact);check(proof.status==PricingStatus::Complete,proof.message.c_str());
                check(proof.statistics.heuristicBatchStops==0,"mixed-domain EXACT used early stop");
                for(const auto& start:proof.starts){double best=1e100;for(const auto& route:routes)if(route.route.startKey==start.startKey)best=std::min(best,CutTest::mixedRc(route,d));
                    check(start.hasFeasibleRoute==(best<1e99),"mixed-domain exact route existence");if(start.hasFeasibleRoute)close(*start.minimumReducedCost,best);}
            }
        }
        for(auto backend:CutTest::backends)for(bool enabled:{false,true})for(bool batchStop:{false,true}){
            BpOptions o(strategy,backend);o.nodeCg.ng.enabled=relaxed;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=cutsOn?CutMode::Both:CutMode::Off;
            o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.earlySupply.enabled=enabled;o.nodeCg.earlySupply.stopAfterBatch=batchStop;
            auditBp(s,all,mip,DVRP_BpController{}.solve(s,o));
        }
    }
    // Node/phase counters must not inherit through a shared serial session.
    StageSolveSession session(s);RootCgOptions o(PricingBackend::BucketGraph);o.useHeuristicPricing=true;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;o.pricing.maxNegativeRoutesPerStart=1;
    auto parent=DVRP_NodeSolver{}.solve(session,NodeState{{0,BranchStrategy::RyanFoster,{}}},o);auditEarlyTrace(parent,o);
    for(bool together:{true,false}){
        NodeState child{{7,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::ExternalStart,3},{RfElementKind::Customer,5},together}}}};
        child.seedRoutes=parent.inheritableRoutes;
        auto inherited=DVRP_NodeSolver{}.solve(session,child,o);auto cold=DVRP_RootCgController{}.solve(s,child.context,o);
        auditEarlyTrace(inherited,o);auditEarlyTrace(cold,o);check(inherited.status==cold.status,"brother solve changed feasibility");
        if(inherited.status==RootCgStatus::LpConverged)close(*inherited.snapshot->lp.routeCost,*cold.snapshot->lp.routeCost);
    }
    check(calls==1024 && witnesses>0,"mixed early-supply matrix coverage");
    std::cout<<"mixed pricing calls="<<calls<<" independent candidates="<<witnesses<<" BP comparisons=128\n";
}
void earlyRandom(){
    std::mt19937 rng(20261130);std::size_t solves=0;
    for(int t=0;t<32;++t){auto s=CutTest::randomStage(rng,t);const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        try{for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge})
            for(auto backend:CutTest::backends)for(bool enabled:{false,true})for(bool batchStop:{false,true}){
                BpOptions o(strategy,backend);o.nodeCg.earlySupply.enabled=enabled;o.nodeCg.pricing.maxNegativeRoutesPerStart=t%2?1:16;
                o.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel=t%3?32:1;o.nodeCg.earlySupply.stopAfterBatch=batchStop;
                if(strategy!=BranchStrategy::RyanFoster){o.nodeCg.ng.enabled=t%2;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=t%3?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;}
                auditBp(s,all,mip,DVRP_BpController{}.solve(s,o));++solves;
            }}catch(const std::exception& e){CutTest::save(s,t,e.what(),20261130);throw;}
    }
    check(solves==1280,"random early-supply matrix incomplete");std::cout<<"seed=20261130 independent MIP BP solves="<<solves<<'\n';
}
void restartPolicy(){
    auto crowded=sample();crowded.customers.push_back({25,{10,0},1,0,80,0});crowded.customers.push_back({31,{10,0},1,0,80,0});
    auto mixed=crowded;mixed.originStart.remainingCapacity=4;
    mixed.customers[1].location={8,3};mixed.customers[2].location={7,5};mixed.customers[3].location={11,2};mixed.customers[4].location={6,4};
    mixed.externalStarts={{3,StartKind::External,91,{9,2},3,2},{17,StartKind::External,92,{4,1},1,3}};
    std::size_t calls=0,restarts=0,closures=0,phaseOneCalls=0,probes=0,stops=0,rebuilds=0;
    auto noRestart=[](const RootCgResult& r){for(const auto& it:r.iterations)check(!it.heuristicRestartedAfterExact && it.heuristicRestartReason.empty(),"disabled/out-of-scope restart");};
    for(const auto& stage:{crowded,mixed}){
        const auto oracle=solveFullLp(enumerateStage(stage));check(oracle.routeCost.has_value(),"restart full LP unexpectedly infeasible");
        for(auto backend:CutTest::backends)for(std::size_t quota:{8,12,20}){
            RootCgOptions o(backend);o.useHeuristicPricing=true;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;
            o.lightMaxLabels=o.heavyMaxLabels=quota;o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;o.pricing.maxNegativeRoutesPerStart=1;
            for(bool enabled:{false,true}){
                o.earlySupply.restartAfterExact=enabled;
                const auto result=DVRP_RootCgController{}.solve(stage,o);++calls;
                check(result.status==RootCgStatus::LpConverged,result.message.c_str());close(*result.snapshot->lp.routeCost,*oracle.routeCost);auditEarlyTrace(result,o);
                for(const auto& it:result.iterations){restarts+=it.heuristicRestartedAfterExact;closures+=it.bound.has_value();}
                if(!enabled)noRestart(result);
            }
        }
    }
    // No new columns is a normal escalation, not a deferred quota. Off and on
    // must have the same structural trace when quotas cannot be reached.
    for(auto backend:CutTest::backends)for(int kind=0;kind<3;++kind){
        RootCgOptions o(backend);o.useHeuristicPricing=true;o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=10000;
        o.lightMaxLabels=o.heavyMaxLabels=10000;o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;
        if(kind==1)o.earlySupply.enabled=false;
        if(kind==2)o.useHeuristicPricing=false;
        const auto legacy=DVRP_RootCgController{}.solve(crowded,o);
        o.earlySupply.restartAfterExact=true;const auto current=DVRP_RootCgController{}.solve(crowded,o);calls+=2;
        check(current.status==RootCgStatus::LpConverged && legacy.status==current.status,"legacy/on no-quota status");
        close(*legacy.snapshot->lp.routeCost,*current.snapshot->lp.routeCost);noRestart(current);
        check(legacy.iterations.size()==current.iterations.size(),"restart changed a nondeferred schedule");
        for(std::size_t j=0;j<current.iterations.size();++j){const auto& a=legacy.iterations[j];const auto& b=current.iterations[j];
            check(a.phase==b.phase && a.pricingLevel==b.pricingLevel && a.pricingStatus==b.pricingStatus && a.addedColumns==b.addedColumns &&
                  a.heuristicEscalationReason==b.heuristicEscalationReason && a.action==b.action,"nondeferred structural trace changed");}
    }
    for(auto backend:CutTest::backends){
        RootCgOptions o(backend);o.useHeuristicPricing=true;o.addInitialRoutes=false;o.earlySupply.restartAfterExact=true;
        o.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;o.lightMaxLabels=o.heavyMaxLabels=8;
        o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=30;o.pricing.maxNegativeRoutesPerStart=1;
        auto result=DVRP_RootCgController{}.solve(crowded,o);++calls;check(result.status==RootCgStatus::LpConverged,result.message.c_str());auditEarlyTrace(result,o);
        close(*result.snapshot->lp.routeCost,*solveFullLp(enumerateStage(crowded)).routeCost);
        for(const auto& it:result.iterations)if(it.phase==RmpPhase::Feasibility && it.pricingStatus){++phaseOneCalls;check(!it.heuristicRestartedAfterExact,"Phase-I restarted");}
        StageSolveSession session(crowded);const NodeState node{{0,BranchStrategy::StartDirectedArc,{}}};
        const auto probe=DVRP_NodeSolver{}.solve(session,node,o,DVRP_NodeSolver::Mode::HeuristicProbe);++probes;
        check(probe.status==RootCgStatus::HeuristicProbeFinished,"branch probe did not stop before EXACT");noRestart(probe);auditEarlyTrace(probe,o,false);
        for(const auto& it:probe.iterations)check(!it.bound,"probe supplied an exact proof");
        // Real application-level hard budgets; they are not claims about a
        // particular solver library's internal timeout behavior.
        for(int limit=0;limit<3;++limit){auto limited=o;
            if(limit==0)limited.timeLimitSeconds=0;
            if(limit==1)limited.maxIterations=0;
            if(limit==2)limited.pricing.timeLimitSeconds=0;
            const auto stopped=DVRP_RootCgController{}.solve(crowded,limited);++stops;
            check(stopped.status!=RootCgStatus::LpConverged && stopped.status!=RootCgStatus::LpInfeasible,"restart bypassed hard budget");noRestart(stopped);
        }
        // A completed exact closure can rebuild a cut/ng domain. Any deferred
        // flag belongs to the previous domain, just like its dual and counters.
        o.addInitialRoutes=true;o.cuts.mode=CutMode::LmSrc;o.cuts.scope=CutScope::EveryNode;o.cuts.rootSchedule.enabled=true;
        result=DVRP_RootCgController{}.solve(sample(),{0,BranchStrategy::StartDirectedArc,{}},o);++calls;
        check(result.status==RootCgStatus::LpConverged,result.message.c_str());close(*result.snapshot->lp.routeCost,40);auditEarlyTrace(result,o);
        for(const auto& it:result.iterations)rebuilds+=it.action=="commit cuts and rebuild Phase-I";
        auto s=CutTest::sample();s.externalStarts.clear();s.customers.push_back({17,{10,0},1,0,90,0});
        s.originStart.remainingCapacity=4;for(auto& c:s.customers)c.location={10,0};
        StageSolveSession ngSession(s);auto ng=makeNgState(ngSession.data(),1);
        NodeState ngNode{{0,BranchStrategy::StartUndirectedEdge,{}},ngSession.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng};
        o.cuts.mode=CutMode::Off;o.ng.enabled=true;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;o.ng.mandatoryRoundsBeforeFull=0;
        result=DVRP_NodeSolver{}.solve(ngSession,ngNode,o);++calls;
        check(result.status==RootCgStatus::LpConverged,result.message.c_str());close(*result.snapshot->lp.routeCost,20);auditEarlyTrace(result,o);
        check(result.ngFullFallbacks && result.ngFilteredColumns,"restart ng domain rebuild not exercised");
        for(const auto& it:result.iterations)rebuilds+=it.action=="mandatory ng refinement";
    }
    check(restarts && closures && phaseOneCalls && probes && stops && rebuilds,"restart fixture missed required transition");
    std::cout<<"restart_lp_calls="<<calls<<" actual_restarts="<<restarts<<" closures="<<closures<<" PhaseI_calls="<<phaseOneCalls
             <<" probes="<<probes<<" hard_stops="<<stops<<" domain_rebuilds="<<rebuilds<<'\n';
}
void restartBp(){
    auto s=sample();s.customers.push_back({25,{10,0},1,0,80,0});s.customers.push_back({31,{10,0},1,0,80,0});
    const std::vector<StageProblem> cases{s,CutTest::sample()};std::size_t calls=0,restarts=0;
    for(const auto& stage:cases){const auto all=enumerateStage(stage);const auto expected=solveFullMip(all);
        for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::AggregatedUndirectedEdge})
        for(auto backend:CutTest::backends)for(bool restart:{false,true}){
            BpOptions o(strategy,backend);o.nodeCg.earlySupply.restartAfterExact=restart;
            o.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;o.nodeCg.lightMaxLabels=o.nodeCg.heavyMaxLabels=8;
            o.nodeCg.lightTimeLimitSeconds=o.nodeCg.heavyTimeLimitSeconds=30;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
            if(strategy!=BranchStrategy::RyanFoster){o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
                o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.bidirectionalBucketBounds=true;
                o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.cuts.rootSchedule.enabled=true;}
            const auto result=DVRP_BpController{}.solve(stage,o);auditBp(stage,all,expected,result);++calls;
            for(const auto& node:result.nodes)for(const auto& it:node.iterations){restarts+=it.heuristicRestartedAfterExact;
                if(it.heuristicRestartedAfterExact)check(restart && it.phase==RmpPhase::Cost && it.pricingLevel==PricingLevel::Exact &&
                    it.pricingStatus==PricingStatus::Complete && it.addedColumns &&
                    it.columnsAfter==it.columnsBefore+it.addedColumns &&
                    it.heuristicRestartReason=="productive-soft-limit-deferred" &&
                    it.minimumReducedCosts.size()==stage.externalStarts.size()+1 &&
                    it.bound && it.bound->phase==RmpPhase::Cost && it.bound->modelRevision==it.modelRevision &&
                    it.bound->minimumReducedCost<0,"BP restart lacks real exact supply and its corrected bound");}
        }
    }
    check(restarts>0,"BP did not exercise the deferred restart");
    std::cout<<"restart_bp_independent_mip="<<calls<<" actual_restarts="<<restarts<<'\n';
}
void exactBatch(){
    check(!RootCgOptions(PricingBackend::PlainLabeling).exactMaxNegativeRoutesPerStart,
          "standalone CG no longer inherits the common batch");
    std::size_t lpChecks=0,bpChecks=0,pricingChecks=0,witnesses=0,dynamicChecks=0,phaseOne=0;
    std::size_t levels[3]{},largerBatches=0,splitNodes=0,inheritedColumns=0;
    auto trace=[&](const std::vector<RootCgIteration>& iterations,const RootCgOptions& o,std::size_t starts){
        for(const auto& it:iterations){
            if(!it.pricingStartedSeconds){check(!it.pricingBatchSize,"nonpricing iteration recorded a batch");continue;}
            const auto expected=it.pricingLevel==PricingLevel::Exact?
                o.exactMaxNegativeRoutesPerStart.value_or(o.pricing.maxNegativeRoutesPerStart):o.pricing.maxNegativeRoutesPerStart;
            check(it.pricingBatchSize==expected,"actual per-level batch was not applied");
            ++levels[it.pricingLevel==PricingLevel::Light?0:it.pricingLevel==PricingLevel::Heavy?1:2];
            check(it.addedColumns<=starts*expected,"CG added more than the per-start batch");
            if(it.pricingLevel==PricingLevel::Exact){
                phaseOne+=it.phase==RmpPhase::Feasibility;
                check(!it.pricingStatistics || !it.pricingStatistics->heuristicBatchStops,"exact batch caused heuristic early stop");
                largerBatches+=it.addedColumns>starts*o.pricing.maxNegativeRoutesPerStart;
            }else check(!it.bound && it.minimumReducedCosts.empty(),"heuristic batch supplied exact evidence");
        }
    };
    const std::vector<std::optional<std::size_t>> batches{std::nullopt,1,16,1000};
    for(const auto& stage:{sample(),CutTest::sample()}){
        const auto all=enumerateStage(stage);const auto expectedLp=solveFullLp(all);const auto expectedMip=solveFullMip(all);
        check(expectedLp.routeCost.has_value(),"batch fixture full LP incomplete");
        for(auto backend:CutTest::backends)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})
        for(const auto batch:batches){
            RootCgOptions o(backend);o.pricing.direction=direction;o.useHeuristicPricing=true;o.addInitialRoutes=false;
            o.pricing.maxNegativeRoutesPerStart=1;o.exactMaxNegativeRoutesPerStart=batch;
            // Force both heuristic tiers to yield without columns, so Phase-I
            // and Cost both exercise the actual Exact override in the same node.
            o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=0;
            const auto r=DVRP_RootCgController{}.solve(stage,{0,BranchStrategy::StartDirectedArc,{}},o);++lpChecks;
            check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound,r.message.c_str());
            close(*r.snapshot->lp.routeCost,*expectedLp.routeCost);check(r.snapshot->bound->lowerBound<=*expectedLp.routeCost+1e-7,"batch invalid LP bound");
            trace(r.iterations,o,1+stage.externalStarts.size());
            check(o.pricing.maxNegativeRoutesPerStart==1 && o.exactMaxNegativeRoutesPerStart==batch,"CG mutated caller batch configuration");
        }
        for(auto strategy:CutTest::strategies)for(auto backend:CutTest::backends)
        for(bool relaxed:{false,true})for(bool arcMemory:{false,true})for(const auto batch:{std::size_t(1),std::size_t(1000)}){
            BpOptions o(strategy,backend);o.nodeCg.exactMaxNegativeRoutesPerStart=batch;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
            o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.bidirectionalBucketBounds=true;
            o.nodeCg.ng.enabled=relaxed;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;
            o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.cuts.lm.memoryMode=
                arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
            o.inheritParentRoutes=arcMemory;o.nodeCg.pricing.shareBackwardLabels=!arcMemory;
            const auto r=DVRP_BpController{}.solve(stage,o);auditBp(stage,all,expectedMip,r);++bpChecks;
            for(const auto& node:r.nodes)trace(node.iterations,o.nodeCg,1+stage.externalStarts.size());
        }
    }
    // A no-cut fractional root proves that inheritance is actually exercised,
    // rather than merely setting an option on a root-integral fixture.
    const auto fractional=sample();const auto all=enumerateStage(fractional);const auto mip=solveFullMip(all);
    close(*solveFullLp(all).routeCost,30);close(*mip.routeCost,40);
    for(auto strategy:CutTest::strategies)for(auto backend:CutTest::backends)for(bool inherit:{false,true}){
        BpOptions o(strategy,backend);o.inheritParentRoutes=inherit;o.nodeCg.useHeuristicPricing=false;
        o.nodeCg.pricing.maxNegativeRoutesPerStart=1;o.nodeCg.exactMaxNegativeRoutesPerStart=1000;
        o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        const auto r=DVRP_BpController{}.solve(fractional,o);auditBp(fractional,all,mip,r);++bpChecks;
        splitNodes+=r.nodesSplit;if(inherit)inheritedColumns+=r.inheritedColumns;else check(!r.inheritedColumns,"disabled inheritance used columns");
        for(const auto& node:r.nodes)trace(node.iterations,o.nodeCg,1);
    }
    // Fixed duals independently check minima and every supplied route for both
    // phases, ng domains, node/arc cut memories and both pricing directions.
    const auto stage=CutTest::sample();
    for(auto strategy:CutTest::strategies)for(bool relaxed:{false,true})for(bool arcMemory:{false,true}){
        StageSolveSession session(stage);auto ng=relaxed?makeNgState(session.data(),1):nullptr;
        auto specs=CutTest::lmSpecs(stage);
        if(arcMemory)for(auto& spec:specs){spec.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;spec.memory.clear();
            for(std::size_t a=0;a<stage.customers.size();++a)for(std::size_t b=a+1;b<stage.customers.size();++b)
                spec.arcMemory.emplace_back(stage.customers[a].id,stage.customers[b].id);}
        auto cuts=session.withRccCuts(CutTest::allSets(stage));cuts=session.withLmSrcCuts(specs,cuts);
        const auto context=normalizeBranches(stage,{7,strategy,{ArcDecision{{CutTest::aggregate(strategy)?-1:3,CutTest::C(3),CutTest::C(5)},false}}});
        const auto routes=CutTest::universe(stage,context,ng);
        DVRP_PricingController pricing(session.data(),context);pricing.bindNg(ng);pricing.bindCuts(cuts);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(auto backend:CutTest::backends)
        for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}){
            RmpDuals d;d.stageId=stage.stageId;d.modelRevision=1;d.phase=phase;d.context=context;d.ng=ng;d.cuts=cuts;
            d.stamp={1,ng?ng->revision:0,cuts->revision};
            for(const auto& c:stage.customers)d.customers[c.id]=30;for(const auto& k:stage.externalStarts)d.externalStarts[k.startKey]=12;
            if(ng)for(const auto& a:ngBranchRows(context))d.branches[a]=4;
            for(const auto& c:cuts->definitions)d.cutDuals[c.id]=-3;
            for(std::size_t batch:{1,16,1000}){
                PricingOptions o;o.backend=backend;o.direction=direction;o.maxNegativeRoutesPerStart=batch;o.bidirectionalBucketBounds=true;
                const auto result=pricing.price(d,o);++pricingChecks;
                check(result.status==PricingStatus::Complete,result.message.c_str());check(!result.statistics.heuristicBatchStops,"EXACT batch truncated search");
                for(const auto& start:result.starts){double best=1e100;for(const auto& r:routes)if(r.route.startKey==start.startKey)best=std::min(best,CutTest::mixedRc(r,d));
                    check(start.hasFeasibleRoute==(best<1e99),"batch changed route existence");if(start.hasFeasibleRoute)close(*start.minimumReducedCost,best);}
                std::map<int,std::size_t> perStart;std::set<std::pair<int,std::vector<int>>> seen;
                for(const auto& candidate:result.candidates){check(++perStart[candidate.route.startKey]<=batch,"fixed dual batch overflow");
                    check(seen.emplace(candidate.route.startKey,candidate.route.customerSequence).second,"duplicate exact candidate");
                    const auto found=std::find_if(routes.begin(),routes.end(),[&](const auto& r){return r.route.startKey==candidate.route.startKey&&r.route.customerSequence==candidate.route.customerSequence;});
                    check(found!=routes.end(),"exact candidate outside independent domain");close(found->cost,candidate.cost);close(CutTest::mixedRc(*found,d),candidate.reducedCost);
                    check(candidate.reducedCost<-1e-5,"nonnegative exact supply");++witnesses;}
            }
        }
    }
    for(auto backend:CutTest::backends){
        RootCgOptions o(backend);o.exactMaxNegativeRoutesPerStart=0;
        check(DVRP_RootCgController{}.solve(sample(),o).status==RootCgStatus::Error,"zero C++ EXACT batch accepted");
        o.exactMaxNegativeRoutesPerStart=1000;o.addInitialRoutes=false;o.pricing.timeLimitSeconds=0;
        const auto stopped=DVRP_RootCgController{}.solve(sample(),o);
        check(stopped.status==RootCgStatus::TimeLimit && (!stopped.snapshot || !stopped.snapshot->bound),"exact override bypassed hard interruption");
    }
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
        {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto strategy:CutTest::strategies)for(auto backend:CutTest::backends)for(std::size_t batch:{1,1000}){
        BpOptions o(strategy,backend);o.nodeCg.exactMaxNegativeRoutesPerStart=batch;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
        o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
        o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;
        const auto r=DVRP_SimulationController{}.run(DynamicController(input,100,"exact_batch_dynamic"),o);++dynamicChecks;
        check(r.status==SimulationStatus::Completed && r.stages.size()==3 && r.solves.size()==3,"batch dynamic incomplete");close(r.finalState.cumulativeActualDistance,28);
        for(std::size_t j=0;j<r.stages.size();++j){const auto& execution=r.stages[j];const auto routes=enumerateStage(execution.problem);const auto expected=solveFullMip(routes);
            check(execution.executed && expected.routeCost && r.solves[j].upperBound,"batch dynamic missing accepted witness");
            close(*r.solves[j].upperBound,*expected.routeCost);CutTest::auditRoutes(routes,execution.solution.routes,*expected.routeCost);
            close(execution.actualDistanceToNextEvent,j==2?18:5);}
        o.timeLimitSeconds=0;const auto stopped=DVRP_SimulationController{}.run(DynamicController(input,100,"exact_batch_stop"),o);
        check(stopped.status!=SimulationStatus::Completed && !stopped.stages.empty() && !stopped.stages.front().executed,"batch timeout dispatched vehicles");
        close(stopped.finalState.cumulativeActualDistance,0);
    }
    check(levels[0]&&levels[1]&&levels[2]&&phaseOne&&largerBatches&&splitNodes&&inheritedColumns&&witnesses,
          "exact batch matrix missed actual levels, Phase-I, larger supply, tree or inheritance");
    std::cout<<"exact_batch_full_lp="<<lpChecks<<" bp_mip="<<bpChecks<<" fixed_dual="<<pricingChecks<<" witnesses="<<witnesses
             <<" dynamic="<<dynamicChecks<<" phase_one="<<phaseOne<<" larger_batches="<<largerBatches<<" inherited="<<inheritedColumns<<'\n';
}
void bidirectionalDomains(){
    const auto stage=CutTest::sample();std::size_t calls=0,witnesses=0;
    for(auto strategy:CutTest::strategies)for(bool arcMemory:{false,true}){
        StageSolveSession session(stage);const auto ng=makeNgState(session.data(),1);
        auto specs=CutTest::lmSpecs(stage);
        if(arcMemory)for(auto& spec:specs){spec.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;spec.memory.clear();
            for(std::size_t a=0;a<stage.customers.size();++a)for(std::size_t b=a+1;b<stage.customers.size();++b)
                spec.arcMemory.emplace_back(stage.customers[a].id,stage.customers[b].id);}
        auto cuts=session.withRccCuts(CutTest::allSets(stage));cuts=session.withLmSrcCuts(specs,cuts);
        const auto context=normalizeBranches(stage,{47,strategy,
            {ArcDecision{projectArc(3,CutTest::C(3),CutTest::C(5),strategy),true},
             ArcDecision{projectArc(42,CutTest::S,CutTest::D,strategy),false}}});
        const auto routes=CutTest::universe(stage,context,ng);
        RmpDuals raw;raw.stageId=stage.stageId;raw.modelRevision=1;raw.phase=RmpPhase::Cost;
        raw.context=context;raw.ng=ng;raw.cuts=cuts;raw.stamp={1,ng->revision,cuts->revision};
        for(const auto& c:stage.customers)raw.customers[c.id]=100;
        for(const auto& k:stage.externalStarts)raw.externalStarts[k.startKey]=100;
        for(const auto& arc:ngBranchRows(context))raw.branches[arc]=4;
        for(const auto& cut:cuts->definitions)raw.cutDuals[cut.id]=-3;
        for(auto backend:CutTest::backends){
            DVRP_PricingController controller(session.data(),context);controller.bindNg(ng);controller.bindCuts(cuts);
            for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){
                auto search=raw;search.heuristicOnly=true;
                for(auto& [id,value]:search.customers)value+=2;
                PricingOptions options;options.backend=backend;options.direction=PricingDirection::Bidirectional;
                options.bidirectionalHeuristics=true;options.bidirectionalBucketBounds=true;
                options.level=level;options.maxNegativeRoutesPerStart=16;
                options.heuristicTimeLimitSeconds=30;options.heuristicMaxLabels=2000;
                const auto result=controller.price(search,options);++calls;
                check((result.status==PricingStatus::HeuristicFinished||result.status==PricingStatus::HeuristicLimit)
                      &&result.direction==PricingDirection::Bidirectional&&result.starts.empty(),result.message.c_str());
                check(result.heuristicOnly,"search-only dual identity lost");
                std::set<std::pair<int,std::vector<int>>> seen;
                for(const auto& candidate:result.candidates){
                    check(seen.emplace(candidate.route.startKey,candidate.route.customerSequence).second,"duplicate bidirectional heuristic route");
                    const auto found=std::find_if(routes.begin(),routes.end(),[&](const auto& r){
                        return r.route.startKey==candidate.route.startKey&&r.route.customerSequence==candidate.route.customerSequence;});
                    check(found!=routes.end(),"bidirectional heuristic route violates independent ng/branch/resource domain");
                    close(found->cost,candidate.cost);close(CutTest::mixedRc(*found,search),candidate.reducedCost);
                    check(candidate.reducedCost<-1e-5&&CutTest::mixedRc(*found,raw)<-1e-5,
                          "independent raw-dual recheck rejected the supplied negative route");++witnesses;
                }
                // Search-only prices cannot be turned into an EXACT certificate.
                options.level=PricingLevel::Exact;const auto rejected=controller.price(search,options);
                check(rejected.status==PricingStatus::Error&&rejected.starts.empty()&&rejected.candidates.empty(),
                      "search-only bidirectional duals supplied exact evidence");
            }
            PricingOptions exact;exact.backend=backend;exact.direction=PricingDirection::Bidirectional;
            exact.bidirectionalBucketBounds=true;const auto result=controller.price(raw,exact);
            check(result.status==PricingStatus::Complete,result.message.c_str());
            for(const auto& start:result.starts){double best=1e100;
                for(const auto& route:routes)if(route.route.startKey==start.startKey)best=std::min(best,CutTest::mixedRc(route,raw));
                check(start.hasFeasibleRoute==(best<1e99),"post-heuristic ng route existence polluted");
                if(start.hasFeasibleRoute)close(*start.minimumReducedCost,best);
            }
        }
    }
    check(calls==32&&witnesses>0,"four-arc/Node-Arc/ng bidirectional checks vacuous");
    std::cout<<"bidirectional heuristic domain calls="<<calls<<" independent negative route audits="<<witnesses<<'\n';
}
void bidirectionalFlow(){
    std::size_t biCalls=0,phaseOneCalls=0,proved=0,bpSolves=0;
    auto trace=[&](const std::vector<RootCgIteration>& iterations){
        std::size_t joined=0;
        for(const auto& iteration:iterations)if(iteration.pricingStatus&&iteration.pricingLevel!=PricingLevel::Exact){
            check(!iteration.bound&&iteration.minimumReducedCosts.empty(),"bidirectional heuristic entered lower-bound ledger");
            if(iteration.phase==RmpPhase::Cost){check(iteration.pricingDirection==PricingDirection::Bidirectional,"Cost heuristic was silently downgraded to forward");++biCalls;}
            else {check(iteration.pricingDirection==PricingDirection::Forward,"Phase-I direction changed");++phaseOneCalls;}
            if(iteration.pricingStatistics)joined+=iteration.pricingStatistics->heuristicJoinedNegativeCandidates;
        }
        return joined;
    };
    for(const auto& stage:{sample(),CutTest::sample()}){
        const auto all=enumerateStage(stage);const auto lp=solveFullLp(all);const auto mip=solveFullMip(all);
        for(auto backend:CutTest::backends){
            RootCgOptions options(backend);options.pricing.direction=PricingDirection::Bidirectional;
            options.pricing.bidirectionalHeuristics=true;options.pricing.bidirectionalBucketBounds=true;
            options.useHeuristicPricing=true;options.addInitialRoutes=false;options.pricing.maxNegativeRoutesPerStart=16;
            options.lightMaxLabels=options.heavyMaxLabels=12;
            options.lightTimeLimitSeconds=options.heavyTimeLimitSeconds=10;
            options.stabilization.enabled=true;
            const auto root=DVRP_RootCgController{}.solve(stage,{0,BranchStrategy::StartDirectedArc,{}},options);
            check(root.status==RootCgStatus::LpConverged&&root.snapshot&&root.snapshot->bound,root.message.c_str());
            close(*root.snapshot->lp.routeCost,*lp.routeCost);
            check(root.snapshot->bound->lowerBound<=*lp.routeCost+1e-6,"heuristic changed certified root LP bound");
            trace(root.iterations);++proved;
            // Empty heuristic supply must progress through HEAVY to an exact
            // closure, never turn a soft quota into an infeasibility decision.
            auto zero=options;zero.lightTimeLimitSeconds=zero.heavyTimeLimitSeconds=0;
            const auto fallback=DVRP_RootCgController{}.solve(stage,{0,BranchStrategy::StartDirectedArc,{}},zero);
            check(fallback.status==RootCgStatus::LpConverged&&fallback.snapshot,"empty bidirectional heuristic suppressed exact fallback");
            close(*fallback.snapshot->lp.routeCost,*lp.routeCost);trace(fallback.iterations);
            BpOptions bp(BranchStrategy::StartDirectedArc,backend);bp.nodeCg=options;
            bp.nodeCg.ng.enabled=true;bp.nodeCg.ng.initialSize=1;
            bp.nodeCg.cuts.mode=CutMode::Both;bp.nodeCg.cuts.scope=CutScope::EveryNode;
            bp.nodeCg.cuts.lm.memoryMode=backend==PricingBackend::PlainLabeling?RouteOpt::Cuts::LmMemoryMode::Node:RouteOpt::Cuts::LmMemoryMode::Arc;
            const auto solved=DVRP_BpController{}.solve(stage,bp);auditBp(stage,all,mip,solved);++bpSolves;
            std::size_t joined=0;for(const auto& node:solved.nodes)joined+=trace(node.iterations);
            check(joined==solved.pricingStatistics.heuristicJoinedNegativeCandidates,"BP lost joined heuristic candidate statistics");
            std::size_t duplicates=0,rcDuplicates=0;
            for(const auto& node:solved.nodes)for(const auto& iteration:node.iterations)
                if(iteration.pricingStatistics){duplicates+=iteration.pricingStatistics->joinDuplicateCandidates;
                    rcDuplicates+=iteration.pricingStatistics->heuristicRcDuplicateCandidates;}
            check(duplicates==solved.pricingStatistics.joinDuplicateCandidates,"BP lost joined duplicate statistics");
            check(rcDuplicates==solved.pricingStatistics.heuristicRcDuplicateCandidates,"BP lost heuristic rc diversity statistics");
        }
    }
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
        {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto backend:CutTest::backends){
        BpOptions options(BranchStrategy::StartDirectedArc,backend);
        options.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        options.nodeCg.pricing.bidirectionalHeuristics=true;
        options.nodeCg.ng.enabled=true;options.nodeCg.ng.initialSize=1;
        const auto run=DVRP_SimulationController{}.run(DynamicController(input,100,"bidirectional_heuristic_events"),options);
        check(run.status==SimulationStatus::Completed&&run.stages.size()==3,"bidirectional heuristic dynamic closure failed");
        close(run.finalState.cumulativeActualDistance,28);
        for(std::size_t j=0;j<run.stages.size();++j){
            const auto all=enumerateStage(run.stages[j].problem);const auto expected=solveFullMip(all);
            check(expected.routeCost&&run.solves[j].upperBound,"dynamic reference missing");
            close(*run.solves[j].upperBound,*expected.routeCost);
            CutTest::auditRoutes(all,run.stages[j].solution.routes,*expected.routeCost);
            close(run.stages[j].actualDistanceToNextEvent,j==2?18:5);
        }
        options.timeLimitSeconds=0;
        const auto stopped=DVRP_SimulationController{}.run(DynamicController(input,100,"bidirectional_heuristic_stop"),options);
        check(stopped.status!=SimulationStatus::Completed&&!stopped.stages.empty()&&!stopped.stages[0].executed,
              "hard timeout dispatched an unfinished heuristic solution");
        close(stopped.finalState.cumulativeActualDistance,0);
    }
    check(biCalls>0&&phaseOneCalls>0&&proved==4&&bpSolves==4,"bidirectional CG/Phase-I/BP coverage missing");
    std::cout<<"bidirectional Cost heuristic calls="<<biCalls<<" forward Phase-I calls="<<phaseOneCalls
             <<" independent full LP="<<proved<<" BP/full MIP="<<bpSolves<<" dynamic distance=28\n";
}
void run(const std::string& name){
    if(name=="bidirectional_domains"){bidirectionalDomains();return;}
    if(name=="bidirectional_flow"){bidirectionalFlow();return;}
    if(name=="exact_batch"){exactBatch();return;}
    if(name=="restart_policy"){restartPolicy();return;}
    if(name=="restart_bp"){restartBp();return;}
    if(name=="early_policy"){earlyPolicy();alternatingSoftSupply();return;}
    if(name=="early_matrix"){earlyMatrix();return;}
    if(name=="early_random"){earlyRandom();return;}
    if(name=="dynamic") {
        const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
            {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
        for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
        for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})
        for(int repeat=1;repeat<=3;++repeat)for(int profile=0;profile<2;++profile)for(bool early:{false,true})for(bool batchStop:{false,true}) {
            const bool enabled=(profile==0)==(repeat%2==0);BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=enabled;
            o.nodeCg.earlySupply.enabled=early;o.nodeCg.earlySupply.stopAfterBatch=batchStop;
            std::ostringstream log;auto r=DVRP_SimulationController{}.run(DynamicController(input,100,"three_events"),o,&log);
            // The production simulation is timed first. Independent full LP/MIP checks are outside it.
            check(r.status==SimulationStatus::Completed&&r.stages.size()==3&&r.solves.size()==3,"dynamic run incomplete");
            close(r.finalState.cumulativeActualDistance,28);check(r.finalState.servedCustomerIds.size()==3,"missing completed customers");
            for(std::size_t j=0;j<3;++j){const auto& stage=r.stages[j];check(stage.executed,"unexecuted plan");
                auto all=enumerateStage(stage.problem);auto mip=solveFullMip(all);check(mip.routeCost&&r.solves[j].upperBound,"dynamic oracle incomplete");close(*mip.routeCost,*r.solves[j].upperBound);
                double cost=0;std::map<int,int> customers,starts;for(const auto& c:stage.problem.customers)customers[c.id]=0;for(const auto& k:stage.problem.externalStarts)starts[k.startKey]=0;
                for(const auto& route:stage.solution.routes){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return x.route.startKey==route.startKey&&x.route.customerSequence==route.customerSequence;});
                    check(it!=all.routes().end(),"dynamic route outside oracle universe");cost+=it->cost;for(int id:route.customerSequence)++customers.at(id);if(route.startKey)++starts.at(route.startKey);}
                for(auto [id,n]:customers)check(n==1,"dynamic customer coverage");for(auto [id,n]:starts)check(n==1,"dynamic start coverage");close(cost,*mip.routeCost);
                close(stage.actualDistanceToNextEvent,j==2?18:5);
                if(j){check(stage.problem.externalStarts.size()==1&&stage.problem.externalStarts[0].startKey==1,"lost vehicle identity");close(stage.problem.externalStarts[0].startTime,30);close(stage.problem.externalStarts[0].remainingCapacity,90);}
            }
            for(const auto& v:r.finalState.vehicles)check(v.phase==VehiclePhase::Finished,"vehicle not returned");
            std::cout<<std::setprecision(16)<<"DYNAMIC mode="<<(strategy==BranchStrategy::RyanFoster?"rf":"arc")<<'-'<<(backend==PricingBackend::PlainLabeling?"plain":"bucket")
                     <<" profile="<<(enabled?"on":"off")<<" early="<<(early?"on":"off")<<" batchStop="<<batchStop<<" repeat="<<repeat<<" seconds="<<r.seconds<<" distance=28 stages=3\n"<<log.str();
        }return;
    }
    if(name=="proof"){
        auto s=sample();DVRP_RmpController rmp(s);rmp.addInitialRoutes();auto lp=rmp.solveLp();if(lp.phase==RmpPhase::Feasibility){rmp.enterCostPhase();lp=rmp.solveLp();}
        PricingOptions p;p.level=PricingLevel::Light;auto result=DVRP_PricingController(s).price(*lp.duals,p);
        bool rejected=false;try{RootCgDetail::computeBound(s,lp,result);}catch(const std::exception&){rejected=true;}check(rejected,"heuristic used as lower bound");
        result.status=PricingStatus::Complete;rejected=false;try{RootCgDetail::computeBound(s,lp,result);}catch(const std::exception&){rejected=true;}check(rejected,"level tag ignored");
        result.status=PricingStatus::HeuristicFinished;
        check(!result.candidates.empty(),"duplicate-candidate fixture must supply a negative route");
        result.candidates.push_back(result.candidates.front());rejected=false;try{RootCgDetail::validateHeuristicResult(s,lp,result,p.backend);}catch(const std::exception&){rejected=true;}check(rejected,"duplicate heuristic candidates accepted");
        for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(bool initial:{false,true}){
            RootCgOptions o(backend);o.useHeuristicPricing=true;o.addInitialRoutes=initial;o.lightTimeLimitSeconds=o.heavyTimeLimitSeconds=0;
            auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::LpConverged,"quota fallback failed");close(*r.snapshot->lp.routeCost,30);
            bool light=false,heavy=false,exact=false;for(const auto& it:r.iterations)if(it.pricingStatus){
                light|=it.pricingLevel==PricingLevel::Light;heavy|=it.pricingLevel==PricingLevel::Heavy;exact|=it.pricingLevel==PricingLevel::Exact;
                if(it.pricingLevel!=PricingLevel::Exact)check(!it.bound&&it.minimumReducedCosts.empty(),"heuristic iteration has proof");}
            check(light&&heavy&&exact,"tiers not wired");
            o.timeLimitSeconds=0;r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::TimeLimit,"hard budget bypassed");
            o.timeLimitSeconds=60;o.maxIterations=2;r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::IterationLimit,"heuristic bypassed iteration limit");
        }return;
    }
    std::mt19937 rng(20261111);std::size_t count=0,heuristicCalls=0;
    for(int t=0;t<(name=="random"?100:1);++t){auto s=sample();
        if(name=="random") {s.customers.clear();s.originStart.remainingCapacity=1+rng()%4;
            for(unsigned j=0,n=rng()%6;j<n;++j)s.customers.push_back({int(3+7*j),{double(rng()%10),double(rng()%8)},double(rng()%2),double(rng()%5),double(8+rng()%60),double(rng()%3)});
            for(unsigned j=0,n=rng()%4;j<n;++j)s.externalStarts.push_back({int(3+19*j),StartKind::External,int(70+j),{double(rng()%8),double(rng()%8)},double(rng()%7),double(rng()%(unsigned(s.originStart.remainingCapacity)+1))});
        }else check(name=="fixtures","unknown case");
        const auto all=enumerateStage(s);const auto mip=solveFullMip(all);const auto lp=solveFullLp(all);
        for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})for(bool enabled:{false,true}){
            BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=enabled;
            auto r=DVRP_BpController{}.solve(s,o);++count;heuristicCalls+=r.lightPricingCalls+r.heavyPricingCalls;
            check(r.pricingCalls==r.lightPricingCalls+r.heavyPricingCalls+r.exactPricingCalls,"call accounting");
            if(!enabled)check(r.lightPricingCalls+r.heavyPricingCalls==0,"off switch ignored");
            if(mip.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,"oracle infeasible");continue;}
            check(r.status==BpStatus::Optimal&&r.incumbent&&r.upperBound&&r.lowerBound,"BP not optimal");close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-8,"invalid lower bound");
            if(lp.routeCost&&r.nodes.front().lpObjective)close(*lp.routeCost,*r.nodes.front().lpObjective);
            std::map<int,int> cover,starts;double cost=0;for(const auto& c:s.customers)cover[c.id]=0;for(const auto& k:s.externalStarts)starts[k.startKey]=0;
            for(const auto& route:r.incumbent->routes){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return x.route.startKey==route.startKey&&x.route.customerSequence==route.customerSequence;});
                check(it!=all.routes().end(),"integer route not in independent universe");cost+=it->cost;for(int id:route.customerSequence)++cover.at(id);if(route.startKey)++starts.at(route.startKey);}
            for(auto [id,n]:cover)check(n==1,"customer coverage");for(auto [id,n]:starts)check(n==1,"external coverage");close(cost,*mip.routeCost);
        }
    }check(heuristicCalls>0,"heuristic never used");std::cout<<"independent LP/MIP checked BP solves="<<count<<" heuristic calls="<<heuristicCalls<<'\n';
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");run(argv[1]);return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
