#include "root_cg_controller.hpp"
#include "bp_controller.hpp"
#include "bbt_controller.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
StageProblem sample(){StageProblem s;s.stageId=7;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};
    s.customers={{3,{10,0},1,0,90,0},{8,{10,0},1,0,90,0},{17,{10,0},1,0,90,0}};return s;}
void lifecycle() {
    // 7 customers on the same ray: every covering LP pays at least 14 for
    // customer 7, and a monotone visit to all customers costs exactly 14.
    // Exercise the real entry threshold (13,699 distinct nonempty sequences),
    // not just cleanColumnsRouteOpt() on a small model with no CG scheduler.
    {
        auto s=sample();s.originStart.remainingCapacity=7;s.customers.clear();
        for(int i=1;i<=7;++i)s.customers.push_back({i,{double(i),0},1,0,90,0});
        StageSolveSession session(s);
        std::vector<RmpColumn> pool;
        std::vector<int> path;
        std::function<void(int,int)> visit=[&](int last,int cost) {
            if(last)pool.push_back({pool.size(),{0,path},double(cost+last),0});
            for(int i=1;i<=7;++i)if(std::find(path.begin(),path.end(),i)==path.end()) {
                path.push_back(i);visit(i,cost+std::abs(i-last));path.pop_back();
            }
        };
        visit(0,0);
        NodeState root{{0,BranchStrategy::StartDirectedArc,{}},session.remember(pool)};
        RootCgOptions o(PricingBackend::PlainLabeling);
        o.routeoptColumnLifecycle=o.routeoptSchedule=true;
        const auto r=DVRP_NodeSolver{}.solve(session,root,o);
        check(r.status==RootCgStatus::IntegerGapClosed || r.status==RootCgStatus::LpConverged,r.message.c_str());
        check(r.snapshot && std::abs(*r.snapshot->lp.objective-14.)<1e-6,"cleanup changed ray LP");
        check(r.lpReuse.cleanupCalls && r.lpReuse.removedColumns,"entry cleanup skipped");
        const auto it=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& l){return l.removedColumns>0;});
        check(it!=r.iterations.end() && it->requestedLpMethod==RmpLpMethod::Primal &&
              !it->bound && it+1!=r.iterations.end() && (it+1)->modelRevision!=it->modelRevision,
              "cleanup must use refreshed prices and reoptimize before certification");
    }
    // More than 100 distinct registration operations fit a tiny LIVE catalog.
    // A queued sibling's original identity must survive all those collections.
    {
        StageSolveSession session(sample(),3);
        const std::vector<RmpColumn> columns{{0,{0,{3}},20,0},{1,{0,{8}},20,1},{2,{0,{17}},20,2}};
        const auto ids=session.remember(columns);
        using Tree=RouteOpt::Branching::DVRPBBT::BBTController<NodeState>;
        Tree tree;tree.addRoot(NodeState{{0,BranchStrategy::StartDirectedArc,{}},ids},0);tree.startNext();
        tree.replaceActive(NodeState{{1,BranchStrategy::StartDirectedArc,{}},{ids[0]}},
                           NodeState{{2,BranchStrategy::StartDirectedArc,{}},{ids[1]}});
        auto collect=[&] {
            std::vector<RouteId> pins;tree.forEachOpenNode([&](const auto& n){pins.insert(pins.end(),n.payload.seedRoutes.begin(),n.payload.seedRoutes.end());});
            return session.collectRoutes(pins);
        };
        check(collect()==1 && session.routeCount()==2,"queued references not retained");
        tree.startNext();check(collect()==0,"active reference reclaimed");tree.closeActive(false);
        check(collect()==1,"closed-node reference not reclaimed");
        NodeState sibling{{2,BranchStrategy::StartDirectedArc,{}},{ids[1]}};
        check(session.seeds(sibling).front().customerSequence==std::vector<int>{8},"sibling identity changed");
        bool stale=false;try{(void)session.seeds(NodeState{{},{ids[0]}});}catch(const std::out_of_range&){stale=true;}
        check(stale,"retired ID aliases a new route");
        auto previous=ids.back();
        for(int i=0;i<120;++i) {
            collect();const auto fresh=session.remember(std::span<const RmpColumn>(columns).first(1));
            check(fresh.front()>previous && session.routeCount()==2,"ID reused or catalog is cumulative");previous=fresh.front();
        }
        const auto count=session.routeCount();bool invalid=false;
        const std::vector<RouteId> bad{ids[1],previous+100};
        try{session.collectRoutes(bad);}catch(const std::invalid_argument&){invalid=true;}
        check(invalid && session.routeCount()==count,"invalid root set partially collected routes");
        const std::vector<RmpColumn> extra{{0,{0,{3,8}},20,0},{1,{0,{8,3}},20,1}};
        bool capped=false;try{(void)session.remember(extra);}catch(const RouteCatalogLimit&){capped=true;}
        check(capped && session.routeCount()==count,"live catalog cap lost atomicity");
        check(session.peakRouteCount()==3 && session.retiredRouteCount()>100,"collection metrics not connected");
    }
    // Cleanup around bounded perturbation columns must preserve costs, actual
    // solver column numbers, and the ability to regenerate a removed route.
    {
        auto s=sample();s.originStart.remainingCapacity=4;s.returnDepot.deadline=1000;
        s.customers={{3,{10,1},1,0,900,0},{8,{2,11},1,0,900,0},{17,{-7,4},1,0,900,0},{23,{4,-9},1,0,900,0}};
        std::vector<StageRoute> routes;std::vector<int> sequence;std::vector<bool> seen(4);
        std::function<void()> enumerate=[&] {
            if(!sequence.empty())routes.push_back({0,sequence});
            for(std::size_t i=0;i<seen.size();++i)if(!seen[i]) {
                seen[i]=true;sequence.push_back(s.customers[i].id);enumerate();sequence.pop_back();seen[i]=false;
            }
        };enumerate();
        DVRP_RmpController rmp(s);rmp.addRoutes(routes);auto first=rmp.solveLp();
        check(first.status==RmpLpStatus::OptimalRmp && *first.artificialSum<1e-6,"cleanup Phase-I");
        rmp.enterCostPhase();auto raw=rmp.solveLp();check(raw.status==RmpLpStatus::OptimalRmp,raw.message.c_str());const double optimum=*raw.objective;
        for(bool boxed:{false,true,false}) {
            rmp.addRoutes(routes);raw=rmp.solveLp();
            if(boxed){rmp.setSoftBox(*raw.duals,1,.1);raw=rmp.solveLp();}
            check(raw.status==RmpLpStatus::OptimalRmp,raw.message.c_str());const double expected=*raw.objective;
            const auto size=rmp.columns().size();const auto removed=rmp.cleanColumnsRouteOpt(raw);
            check(removed>0 && rmp.columns().size()+removed==size,"quantile cleanup not exercised");
            auto after=rmp.solveLp();check(after.status==RmpLpStatus::OptimalRmp,after.message.c_str());
            check(std::abs(*after.objective-expected)<1e-5,"positive-rc cleanup changed optimum");
            if(boxed){check(after.softBoxActive,"softbox columns deleted as routes");rmp.clearSoftBox();}
            rmp.addRoutes(routes);after=rmp.solveLp();check(after.status==RmpLpStatus::OptimalRmp,after.message.c_str());
            check(std::abs(*after.objective-optimum)<1e-5 && rmp.columns().size()==routes.size(),"regeneration or LP index mapping failed");
        }
    }
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}) {
        StageSolveSession session(sample(),64);RootCgOptions o(backend);o.routeoptColumnLifecycle=true;
        auto parent=DVRP_NodeSolver{}.solve(session,NodeState{{0,BranchStrategy::RyanFoster,{}},{}},o);
        check(parent.status==RootCgStatus::LpConverged && parent.snapshot && !parent.inheritableRoutes.empty(),"closed-node export absent");
        check(session.routeCount()==parent.snapshot->columns.size(),"temporary CG columns registered");
        BpOptions bp(BranchStrategy::RyanFoster,backend);bp.nodeCg.routeoptColumnLifecycle=true;
        auto result=DVRP_BpController{}.solve(sample(),bp);
        check(result.status==BpStatus::Optimal && result.upperBound && std::abs(*result.upperBound-40)<1e-6,"live catalog BP differs from hand optimum");
        check(result.inheritedColumns>0 && result.peakCatalogRoutes>0,"lifecycle bypassed inheritance");
    }
}
void alignment() {
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}) {
        StageSolveSession session(sample());RootCgOptions o(backend);
        o.ng.enabled=o.ng.adaptive.enabled=true;o.ng.initialSize=3;
        NodeState root{{73,BranchStrategy::StartDirectedArc,{}}};
        bool returned=false,notified=false;
        session.onIncumbent([&](const IntegerWitness& w){check(!returned,"incumbent delayed until node return");
            check(w.routeCost>0,"invalid ledger witness");notified=true;});
        const auto r=DVRP_NodeSolver{}.solve(session,root,o);returned=true;
        check(r.status==RootCgStatus::LpConverged && r.rootNode && r.rootNgPreprocessStarted,"root role inferred from numeric ID");
        check(notified && session.upperBound() && session.rootNgState()==RootNgRunState::Completed,"root/UB state not published");
        session.onIncumbent({});
        NodeState child=root;child.depth=1;child.ng=r.ng;child.seedRoutes=r.inheritableRoutes;
        for(int sibling:{2,1}) {child.context.nodeId=sibling;
            auto c=DVRP_NodeSolver{}.solve(session,child,o);
            check(c.status==RootCgStatus::LpConverged && !c.rootNode && !c.rootNgPreprocessStarted && c.ngReductions==0,"child repeated root preprocessing");}
        const auto again=DVRP_NodeSolver{}.solve(session,root,o);
        check(!again.rootNgPreprocessStarted,"same session restarted completed root preprocessing");
        auto global=validateIntegerRoutes(sample(),{},{{0,{3,8}},{0,{17}}});
        session.publishIncumbent(global,session.data().get());
        NodeState singles=child;singles.context.decisions.clear();singles.context.nodeId=200;
        for(int i:{3,8,17})for(int j:{3,8,17})if(i!=j)
            singles.context.decisions.push_back(ArcDecision{{0,{ArcEndpointKind::Customer,i},{ArcEndpointKind::Customer,j}},false});
        o.routeoptSchedule=true;check(!o.pricing.safeArcs.enabled,"safe-arcs test control");
        const auto pruned=DVRP_NodeSolver{}.solve(session,singles,o);
        check(pruned.status==RootCgStatus::IntegerGapClosed && pruned.pruningUpperBound && *pruned.pruningUpperBound==40,
            "sibling UB unavailable for full-pricing pruning with safeArcs off");
        check(pruned.incumbent && pruned.incumbent->routeCost==60,"sibling route was asserted feasible in restricted node");
        StageSolveSession next(sample());check(next.rootNgState()==RootNgRunState::NotStarted,"stage ng history leaked");
        check(next.beginRootNg(),"fresh stage root blocked");next.finishRootNg(false);
        check(next.rootNgState()==RootNgRunState::Interrupted,"interrupted root marked complete");
        check(next.beginRootNg(),"interrupted root cannot explicitly retry");next.finishRootNg(true);
        check(!next.beginRootNg(),"completed root started again");
        auto w=*session.incumbent();bool rejected=false;
        try{next.publishIncumbent(w,session.data().get());}catch(const std::invalid_argument&){rejected=true;}
        check(rejected && !next.upperBound(),"numeric stage ID reused stale witness");
        w.routeCost+=1;rejected=false;
        try{session.publishIncumbent(w,session.data().get());}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"altered witness entered ledger");
    }
}
int main(int argc,char** argv){try{
    if(argc==2 && std::string(argv[1])=="alignment"){alignment();std::cout<<"N1/N5 alignment checks passed\n";return 0;}
    if(argc==2 && std::string(argv[1])=="lifecycle"){lifecycle();std::cout<<"K5 lifecycle checks passed\n";return 0;}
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
