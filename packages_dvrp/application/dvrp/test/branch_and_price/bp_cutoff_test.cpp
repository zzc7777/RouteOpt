// Cutoff is a search threshold, never an independently validated upper bound.
#include "bp_controller.hpp"
#include "stage_reference.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
namespace {
void check(bool x,const char* msg){if(!x)throw std::runtime_error(msg);}
StageProblem sample(){StageProblem s;s.stageId=1202;s.originStart={0,StartKind::Origin,0,{0,0},0,2};
    s.returnDepot={{0,0},100};s.fixedCostAfterTau=7;
    s.customers={{3,{10,0},1,0,90,0},{8,{10,0},1,0,90,0},{17,{10,0},1,0,90,0}};return s;}
void audit(const StageProblem& s,const BpResult& r,const EnumeratedStage& all,double optimum) {
    check(!r.lowerBound || *r.lowerBound<=optimum+1e-7,"cutoff changed certified LB");
    check(bool(r.upperBound)==bool(r.incumbent),"scalar cutoff became fake UB");
    if(r.incumbent){std::map<int,int> cover;double cost=0;
        for(const auto& route:r.incumbent->routes){bool found=false;
            for(const auto& e:all.routes())if(e.route.startKey==route.startKey&&e.route.customerSequence==route.customerSequence){cost+=e.cost;found=true;break;}
            check(found,"route missing from independent universe");for(int id:route.customerSequence)++cover[id];}
        for(const auto& c:s.customers)check(cover[c.id]==1,"cutoff witness coverage");
        check(std::abs(cost-*r.upperBound)<1e-7,"cutoff witness objective");
        check(std::abs(*r.totalUpperBound-cost-s.fixedCostAfterTau)<1e-7,"cutoff mixed fixed cost");}
    if(r.status==BpStatus::Optimal){check(r.incumbent&&std::abs(*r.upperBound-optimum)<1e-7,"false cutoff optimum");}
    if(r.status==BpStatus::CutoffReached)check(toStageSolution(r).status==SolveStatus::Error,"cutoff result dispatched");
}
}
int main(){try {
    const auto s=sample();const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    check(mip.solution.status==SolveStatus::Optimal&&mip.routeCost,"independent oracle incomplete");
    check(std::abs(*mip.routeCost-40)<1e-7,"fixture optimum");
    std::size_t runs=0;
    for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}) {
        BpOptions o(strategy,backend);
        auto base=DVRP_BpController{}.solve(s,o);audit(s,base,all,*mip.routeCost);
        check(base.status==BpStatus::Optimal&&!base.searchCutoff&&!base.cutoffPrunedNodes,"legacy path changed");
        for(double cutoff:{0.,29.,39.,40.,40.1,100.}) {
            o.searchCutoff=cutoff;auto r=DVRP_BpController{}.solve(s,o);++runs;audit(s,r,all,*mip.routeCost);
            check(r.status==BpStatus::Optimal||r.status==BpStatus::CutoffReached,"unexpected cutoff status");
            if(cutoff==0)check(r.status==BpStatus::CutoffReached&&!r.incumbent&&r.nodesSolved==0&&r.cutoffPrunedNodes==1,"zero cutoff fake solve");
            if(cutoff==29)check(r.status==BpStatus::CutoffReached&&r.incumbent&&r.cutoffPrunedNodes==1,"closed LP cutoff not exercised");
            if(cutoff>40)check(r.status==BpStatus::Optimal,"feasible threshold lost optimum");
        }
        o.searchCutoff=0;o.timeLimitSeconds=0;auto stopped=DVRP_BpController{}.solve(s,o);
        check(stopped.status==BpStatus::TimeLimit&&!stopped.incumbent,"hard stop hidden by cutoff");
        o.timeLimitSeconds=60;
        for(double invalid:{-1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
            o.searchCutoff=invalid;check(DVRP_BpController{}.solve(s,o).status==BpStatus::Error,"invalid cutoff accepted");}
        auto impossible=s;impossible.customers[0].dueDate=1;o.searchCutoff=100;
        auto inf=DVRP_BpController{}.solve(impossible,o);
        check(inf.status==BpStatus::Infeasible&&!inf.cutoffPrunedNodes,"genuine infeasibility lost");
    }
    std::cout<<"search cutoff variants="<<runs<<" independent optimum=40, fixed=7; passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
