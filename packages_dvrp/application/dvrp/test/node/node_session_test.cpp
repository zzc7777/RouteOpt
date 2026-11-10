#include "root_cg_controller.hpp"
#include "bp_controller.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
StageProblem sample(){StageProblem s;s.stageId=7;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};
    s.customers={{3,{10,0},1,0,90,0},{8,{10,0},1,0,90,0},{17,{10,0},1,0,90,0}};return s;}
int main(){try{
    {auto s=sample();s.customers.clear();for(int i=1;i<=1003;++i)s.customers.push_back({i,{1,0},1,0,90,0});
        DVRP_RmpController large(s);check(large.inspectModel().rows.size()==1003,"pricing bitset limit leaked into RMP");}
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        auto s=sample();std::shared_ptr<const SolverResourceStatistics> stats;
        {StageSolveSession session(s);stats=session.resources();RootCgOptions options(backend);
            NodeState root{{0,BranchStrategy::RyanFoster,{}},{}};
            auto r=DVRP_NodeSolver{}.solve(session,root,options);
            check(r.status==RootCgStatus::LpConverged && std::abs(*r.snapshot->lp.objective-30)<1e-6,"root");
            s.customers[0].location={99,99};check(session.data()->stage.customers[0].location.x==10,"snapshot aliases input");
            NodeState child{{1,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,8},false}}},r.inheritableRoutes};
            auto left=DVRP_NodeSolver{}.solve(session,child,options);
            check(left.status==RootCgStatus::LpConverged && left.inheritedColumns>0,"left did not inherit");
            child.context.nodeId=2;std::get<RfDecision>(child.context.decisions[0]).together=true;
            auto right=DVRP_NodeSolver{}.solve(session,child,options);
            check(right.status==RootCgStatus::LpConverged,"right");
            child.seedRoutes.clear();auto cold=DVRP_NodeSolver{}.solve(session,child,options);
            check(cold.status==RootCgStatus::LpConverged && std::abs(*cold.snapshot->lp.objective-*right.snapshot->lp.objective)<1e-6,"cold/warm mismatch");
            // Reuse the same numeric node identity with opposite complete decisions.
            std::get<RfDecision>(child.context.decisions[0]).together=false;
            auto again=DVRP_NodeSolver{}.solve(session,child,options);
            check(again.status==RootCgStatus::LpConverged && std::abs(*again.snapshot->lp.objective-*left.snapshot->lp.objective)<1e-6,"sibling contamination");
            options.pricing.maxLabels=0;auto stopped=DVRP_NodeSolver{}.solve(session,root,options);
            check(stopped.status==RootCgStatus::ResourceLimit,"label stop");
            options.pricing.maxLabels=200000;auto fresh=DVRP_NodeSolver{}.solve(session,root,options);
            check(fresh.status==RootCgStatus::LpConverged,"reentry after stop");
            check(stats->environmentsCreated==1 && stats->modelsCreated==stats->modelsDestroyed,"model ownership");
            check(stats->environmentsDestroyed==0,"premature environment free");
        }check(stats->environmentsDestroyed==1,"environment leak");
        StageSolveSession tiny(sample(),0);RootCgOptions options(backend);
        auto limited=DVRP_NodeSolver{}.solve(tiny,NodeState{},options);
        check(limited.status==RootCgStatus::ResourceLimit && tiny.routeCount()==0,"catalog cap atomicity");
        {
            StageSolveSession session(sample());
            // Pre-registration makes the stage RouteId differ from model-local column IDs.
            auto temporary=session.makeRmp({},{});temporary->addRoutes({{0,{8,17}}});
            const auto first=session.remember(temporary->columns());temporary.reset();
            NodeState root{{0,BranchStrategy::RyanFoster,{}},{}};
            auto parent=DVRP_NodeSolver{}.solve(session,root,options);
            bool different=false;
            for(std::size_t i=0;i<parent.inheritableRoutes.size();++i)
                different|=parent.inheritableRoutes[i]!=parent.snapshot->columns[i].id;
            check(different && first.front()==0,"catalog/model ID distinction not exercised");
            NodeState forbidden{{1,BranchStrategy::StartDirectedArc,{}},parent.inheritableRoutes};
            for(const auto& c:session.data()->stage.customers)
                forbidden.context.decisions.push_back(ArcDecision{{0,{ArcEndpointKind::Source,0},{ArcEndpointKind::Customer,c.id}},false});
            check(session.seeds(forbidden).empty(),"forbidden parent routes leaked");
            auto infeasible=DVRP_NodeSolver{}.solve(session,forbidden,options);
            check(infeasible.status==RootCgStatus::LpInfeasible && infeasible.inheritedColumns==0,"parent feasibility inherited");
            bool rejected=false;
            try{auto invalid=session.makeRmp({},RmpOptions{-1});}catch(const std::invalid_argument&){rejected=true;}
            check(rejected,"invalid constructor accepted");
            auto retry=DVRP_NodeSolver{}.solve(session,root,options);
            check(retry.status==RootCgStatus::LpConverged,"construction failure damaged environment");
        }
        {
            std::unique_ptr<DVRP_RmpController> model;
            std::shared_ptr<const SolverResourceStatistics> owner;
            {StageSolveSession session(sample());owner=session.resources();model=session.makeRmp({},{});}
            check(owner->environmentsDestroyed==0,"environment died before surviving model");
            model->addInitialRoutes();check(model->solveLp().status==RmpLpStatus::OptimalRmp,"surviving model invalid");
            model.reset();check(owner->modelsCreated==owner->modelsDestroyed && owner->environmentsDestroyed==1,"release order");
        }
        BpOptions bp(BranchStrategy::RyanFoster,backend);auto result=DVRP_BpController{}.solve(sample(),bp);
        check(result.status==BpStatus::Optimal && result.inheritedColumns>0,"BP inheritance not connected");
        check(result.solverResources.environmentsCreated==1 && result.solverResources.environmentsDestroyed==1 &&
              result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"BP resource balance");
    }
    std::cout<<"node sessions, seeds, siblings, stops and resources checked\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
