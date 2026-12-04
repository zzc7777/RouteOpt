// A06 solver integration. Complete elementary route enumeration/full MIP is
// independent of production pricing, fixing, CG closure, and integer recovery.
#include "../cuts/cut_test_support.hpp"
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include <iostream>
#include <limits>

using namespace CutTest;
namespace {
std::size_t runs{},builds{},removed{},fallbacks{},certificates{};
void audit(const StageProblem& s,const EnumeratedStage& all,const MipReferenceResult& mip,const BpResult& r,bool enabled) {
    ++runs;
    if(mip.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(mip.solution.status==SolveStatus::Optimal && mip.routeCost,"full-MIP oracle did not finish");
    check(r.status==BpStatus::Optimal && r.incumbent && r.upperBound && r.lowerBound,r.message);
    close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-6,"safe fixing invalidated global lower bound");
    auditRoutes(all,r.incumbent->routes,r.incumbent->routeCost);close(r.incumbent->totalPlannedCost,r.incumbent->routeCost+s.fixedCostAfterTau);
    std::size_t b=0,d=0,f=0,c=0,w=0,soft=0,j=0;double seconds=0;
    for(const auto& node:r.nodes)for(const auto& it:node.iterations)if(it.pricingStatistics){const auto& p=*it.pricingStatistics;
        b+=p.safeArcBuilds;d+=p.safeArcsRemoved;f+=p.safeArcFallbacks;c+=p.safeArcCertificates;w+=p.safeArcWork;soft+=p.safeArcSoftStops;j+=p.safeArcJumps;seconds+=p.safeArcSeconds;
        if(p.safeArcBuilds)check(it.phase==RmpPhase::Cost && !it.stabilizedPricing && r.backend==PricingBackend::BucketGraph,"gap fixing used the wrong phase/dual/backend");
        if(it.bound)check(it.pricingLevel==PricingLevel::Exact && it.pricingStatus==PricingStatus::Complete,"restricted candidate supplied a CG bound");}
    const auto& p=r.pricingStatistics;
    check(b==p.safeArcBuilds && d==p.safeArcsRemoved && f==p.safeArcFallbacks && c==p.safeArcCertificates
        && w==p.safeArcWork && soft==p.safeArcSoftStops && j==p.safeArcJumps,"BP safe-arc statistics differ from iteration sum");
    close(seconds,p.safeArcSeconds);
    if(!enabled)check(b+d+f+c+w+soft+j==0 && seconds==0,"disabled safe fixing had work");
    check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"A06 leaked solver models");
    builds+=b;removed+=d;fallbacks+=f;certificates+=c;
}
std::shared_ptr<const IntegerWitness> oracleWitness(const StageProblem& s,const MipReferenceResult& mip) {
    check(mip.solution.status==SolveStatus::Optimal && mip.routeCost,"missing oracle witness");
    // This is construction of the supplied value, not the independent oracle:
    // the caller still audits its route list against complete enumeration.
    return std::make_shared<const IntegerWitness>(validateIntegerRoutes(s,{},mip.solution.routes));
}
void matrix() {
    auto s=sample();s.customers.push_back({17,{8,3},1,0,90,1});s.fixedCostAfterTau=1000000;
    const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    for(auto strategy:strategies)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})
    for(bool ng:{false,true})for(bool cuts:{false,true})for(bool enabled:{false,true}){
        BpOptions o(strategy,PricingBackend::BucketGraph);o.nodeCg.pricing.safeArcs.enabled=enabled;
        o.nodeCg.pricing.direction=direction;o.nodeCg.pricing.bucketCount=5;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
        o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=cuts?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;
        o.nodeCg.poolMip.enabled=true;
        audit(s,all,mip,DVRP_BpController{}.solve(s,o),enabled);
    }
    // Excluded modes remain complete and do not activate a bucket filter.
    for(auto backend:backends){BpOptions o(BranchStrategy::RyanFoster,backend);o.nodeCg.pricing.safeArcs.enabled=true;
        auto r=DVRP_BpController{}.solve(s,o);audit(s,all,mip,r,true);check(!r.pricingStatistics.safeArcBuilds,"RF activated A06");}
    std::cout<<"fixed matrix runs="<<runs<<" builds="<<builds<<" removed="<<removed<<'\n';
    check(runs==66 && builds>0,"A06 integration matrix did not cover every configuration/activate building");
}
void random() {
    std::mt19937 rng(20261201);
    for(int trial=0;trial<24;++trial){auto s=randomStage(rng,trial);s.stageId=900+trial;const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        try{for(auto strategy:strategies)for(auto backend:backends)for(bool enabled:{false,true}){
            BpOptions o(strategy,backend);o.nodeCg.pricing.safeArcs.enabled=enabled;o.nodeCg.pricing.bucketCount=1+trial%7;
            o.nodeCg.pricing.maxNegativeRoutesPerStart=trial%2?1:8;o.nodeCg.pricing.direction=trial%2?PricingDirection::Bidirectional:PricingDirection::Forward;
            o.nodeCg.pricing.meetingFraction=double(trial%5)/4;o.nodeCg.pricing.balanceBidirectional=false;
            o.nodeCg.ng.enabled=trial%2;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=trial%3?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;
            o.nodeCg.stabilization.enabled=trial%3==0;o.nodeCg.poolMip.enabled=trial%3==1;
            // BP must discover its own UB; it does not expose a new startup-UB API.
            audit(s,all,mip,DVRP_BpController{}.solve(s,o),enabled);
        }}catch(const std::exception& e){save(s,trial,e.what(),20261201);throw;}
    }
    check(runs==384 && builds>0,"random A06/full-MIP matrix did not activate");
}
void incumbent() {
    auto s=fractional();s.fixedCostAfterTau=10000;const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    std::vector<StageRoute> routes;for(const auto& c:s.customers)routes.push_back({0,{c.id}});
    const auto base=validateIntegerRoutes(s,{},routes);auditRoutes(all,base.routes,base.routeCost);
    StageSolveSession session(s);NodeState node{{7,BranchStrategy::StartDirectedArc,{ArcDecision{{0,C(3),C(5)},true}}}};
    RootCgOptions o(PricingBackend::BucketGraph);o.pricing.safeArcs.enabled=true;o.stageIncumbent=std::make_shared<const IntegerWitness>(base);
    auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
    close(*r.snapshot->lp.routeCost,40); // The global witness is deliberately incompatible with this child.
    if(r.incumbent)auditRoutes(all,r.incumbent->routes,r.incumbent->routeCost,node.context);
    std::size_t attempted=0;for(const auto& it:r.iterations)if(it.pricingStatistics)attempted+=it.pricingStatistics->safeArcBuilds;
    check(attempted>0,"valid global witness was not usable at a different branch node");
    for(int bad=0;bad<6;++bad){auto altered=base;
        if(bad==0)++altered.stageId;
        if(bad==1)altered.routeCost-=1;
        if(bad==2)altered.totalPlannedCost+=1;
        if(bad==3)altered.routes.pop_back();
        if(bad==4)altered.routeCost=std::numeric_limits<double>::quiet_NaN();
        if(bad==5)altered.routes.front().customerSequence.push_back(altered.routes.front().customerSequence.front());
        auto options=o;options.stageIncumbent=std::make_shared<const IntegerWitness>(altered);
        const auto rejected=DVRP_NodeSolver{}.solve(session,node,options);
        check(rejected.status==RootCgStatus::Error,"forged/stale stage incumbent accepted");
        check(!rejected.snapshot || !rejected.snapshot->bound,"invalid incumbent obtained a proof");
    }
    // Reusing the same session after rejection cannot retain a stale UB/filter.
    o.stageIncumbent.reset();auto clean=DVRP_NodeSolver{}.solve(session,node,o);check(clean.status==RootCgStatus::LpConverged,clean.message);close(*clean.snapshot->lp.routeCost,40);
    auto no=o;no.pricing.safeArcs.enabled=false;auto control=DVRP_NodeSolver{}.solve(session,node,no);close(*clean.snapshot->lp.routeCost,*control.snapshot->lp.routeCost);
    check(mip.solution.status==SolveStatus::Optimal,"incumbent fixture oracle did not solve");
}
void dynamic() {
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    std::size_t simulations=0;
    for(auto strategy:strategies)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})for(bool enabled:{false,true}){
        BpOptions o(strategy,PricingBackend::BucketGraph);o.nodeCg.pricing.safeArcs.enabled=enabled;o.nodeCg.pricing.direction=direction;
        o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.poolMip.enabled=true;
        const auto r=DVRP_SimulationController{}.run(DynamicController(input,100,"safe_arc_three_events"),o);
        check(r.status==SimulationStatus::Completed && r.stages.size()==3 && r.solves.size()==3,r.message);close(r.finalState.cumulativeActualDistance,28);
        for(std::size_t i=0;i<3;++i){const auto& stage=r.stages[i];const auto all=enumerateStage(stage.problem);const auto mip=solveFullMip(all);
            const auto& solved=r.solves[i];check(solved.status==BpStatus::Optimal && solved.incumbent && solved.upperBound && solved.lowerBound,"dynamic stage has no integer proof");
            check(mip.solution.status==SolveStatus::Optimal && mip.routeCost,"dynamic independent MIP did not solve");
            close(*solved.upperBound,*mip.routeCost);check(*solved.lowerBound<=*mip.routeCost+1e-6,"dynamic safe-arc lower bound invalid");
            auditRoutes(all,solved.incumbent->routes,solved.incumbent->routeCost);
            if(!enabled)check(!solved.pricingStatistics.safeArcBuilds,"disabled dynamic filter activated");
            ++runs;check(stage.executed,"completed stage not executed");close(stage.actualDistanceToNextEvent,i==2?18:5);
            if(i){check(stage.problem.externalStarts.size()==1 && stage.problem.externalStarts[0].startKey==1,"safe fixing changed physical vehicle identity");close(stage.problem.externalStarts[0].startTime,30);}}
        ++simulations;
    }
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);o.nodeCg.pricing.safeArcs.enabled=true;
    const auto stopped=SimulationDetail::runWithSolver(DynamicController(input,100),o,[](const auto& stage,const auto& options){
        auto r=DVRP_BpController{}.solve(stage,options);check(r.status==BpStatus::Optimal && r.incumbent,"timeout injection needs genuine integer witness");r.status=BpStatus::TimeLimit;return r;});
    check(stopped.status==SimulationStatus::StoppedTimeLimit && stopped.stoppedBp && stopped.stoppedBp->incumbent,"timeout witness not retained");
    check(stopped.stages.size()==1 && !stopped.stages.front().executed && stopped.finalState.vehicles.empty(),"timeout dispatched a dynamic plan");close(stopped.finalState.cumulativeActualDistance,0);
    std::cout<<"three-event simulations="<<simulations<<" timeout-with-witness=1\n";
}
void limits() {
    auto s=fractional();const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    for(int mode=0;mode<6;++mode){BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);o.nodeCg.pricing.safeArcs.enabled=true;
        if(mode==0)o.timeLimitSeconds=0;if(mode==1)o.maxNodes=0;if(mode==2)o.nodeCg.maxIterations=1;
        if(mode==3)o.nodeCg.pricing.maxLabels=0;if(mode==4)o.maxCatalogRoutes=0;if(mode==5)o.nodeCg.pricing.timeLimitSeconds=0;
        const auto r=DVRP_BpController{}.solve(s,o);check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"controlled interruption produced a proof");
        if(r.incumbent)auditRoutes(all,r.incumbent->routes,r.incumbent->routeCost);
        check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"interruption leaked model");
    }
    BpOptions soft(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);soft.nodeCg.pricing.safeArcs.enabled=true;
    soft.nodeCg.pricing.safeArcs.maxWork=0;
    const auto r=DVRP_BpController{}.solve(s,soft);audit(s,all,mip,r,true);
    StageSolveSession session(s);NodeState node{{0,BranchStrategy::StartDirectedArc,{}}};
    soft.nodeCg.stageIncumbent=oracleWitness(s,mip);
    const auto direct=DVRP_NodeSolver{}.solve(session,node,soft.nodeCg);check(direct.status==RootCgStatus::LpConverged,direct.message);
    std::size_t abandoned=0;for(const auto& it:direct.iterations)if(it.pricingStatistics)abandoned+=it.pricingStatistics->safeArcSoftStops;
    check(abandoned>0,"zero soft work did not fall back safely");
}
}
int main(int argc,char** argv){try{check(argc==2,"expected A06 CG group");const std::string group=argv[1];
    if(group=="matrix")matrix();else if(group=="random")random();else if(group=="incumbent")incumbent();else if(group=="dynamic")dynamic();else if(group=="limits")limits();else throw std::runtime_error("unknown A06 CG group");
    std::cout<<"PASS safe-arc CG "<<group<<" runs="<<runs<<" builds="<<builds<<" removed="<<removed<<" certificates="<<certificates<<" fallbacks="<<fallbacks<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
