#include "bp_controller.hpp"
#include "stage_reference.hpp"
#include "simulation_controller.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <sstream>
#include <iomanip>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
namespace RouteOpt::Application::DVRP::RootCgDetail {RootCgBound computeBound(const StageProblem&,const RmpLpResult&,const PricingResult&);void validateHeuristicResult(const StageProblem&,const RmpLpResult&,const PricingResult&,PricingBackend);}
namespace {
void check(bool x,const char* why){if(!x)throw std::runtime_error(why);}
void close(double x,double y){check(std::isfinite(x)&&std::isfinite(y)&&std::abs(x-y)<1e-6,"oracle objective mismatch");}
StageProblem sample(){StageProblem s;s.stageId=3;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};s.customers={{3,{10,0},1,0,80,0},{8,{10,0},1,0,80,0},{19,{10,0},1,0,80,0}};return s;}
void run(const std::string& name){
    if(name=="dynamic") {
        const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
            {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
        for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
        for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})
        for(int repeat=1;repeat<=3;++repeat)for(int profile=0;profile<2;++profile) {
            const bool enabled=(profile==0)==(repeat%2==0);BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=enabled;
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
                     <<" profile="<<(enabled?"on":"off")<<" repeat="<<repeat<<" seconds="<<r.seconds<<" distance=28 stages=3\n"<<log.str();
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
