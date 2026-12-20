#include "cut_test_support.hpp"
#include "root_cg_controller.hpp"
#include "bp_controller.hpp"
#include "node_cg_internal.hpp"
#include "solver.hpp"
#include <iostream>
using namespace CutTest;
using namespace RouteOpt;
namespace RouteOpt::Application::DVRP::RootCgDetail {
    RootCgBound computeBound(const StageProblem&,const RmpLpResult&,const PricingResult&);
    void validatePricingResult(const StageProblem&,const RmpLpResult&,const PricingResult&,PricingBackend);
}
namespace RouteOpt::Application::DVRP::RmpDetail {double feasibleCutDual(double);}
namespace {
std::size_t cgCalls=0;
std::shared_ptr<const CutState> commitWithCheckedAllowance(StageSolveSession& session,const LmSrcCutBatch& batch,
    const RmpLpResult& lp,std::span<const RmpColumn> columns) {
    Cuts::SeparationWork planning;
    const auto reserve=estimateLmCommitWork(lp,columns,batch.candidates.size(),batch.options.maxMemory,planning);
    Cuts::SeparationBudget limit;limit.maxWork=reserve;std::size_t used=0;
    auto next=session.withSeparatedLmSrcCuts(batch,lp,columns,limit,&used);
    check(used<=reserve && planning.used==columns.size()+1,"lm commit exceeded structural reserve");
    return next;
}
void api(int code){check(code==0,"oracle CPLEX API code="+std::to_string(code));}
struct Owner{Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}};
std::optional<double> full(const StageProblem& s,const BranchContext& ctx,const std::shared_ptr<const NgState>& ng,
    const Sets& sets,bool phaseOne=false,const CutState* mixed=nullptr) {
    const auto routes=universe(s,ctx,ng);
    const std::size_t ne=s.customers.size()+s.externalStarts.size()+(ng?ctx.decisions.size():0);
    const int nr=int(ne+sets.size()+(mixed?mixed->definitions.size():0));if(!nr)return 0;
    Owner owner;auto& solver=owner.s;api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvFeasibilityTol(1e-8,true));api(solver.setEnvTimeLimit(30));
    api(solver.newModel("independent_rcc_full_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));api(solver.setModelSense(SOLVER_MIN_SENSE));
    std::vector<double> rhsValues(s.customers.size()+s.externalStarts.size(),1);
    if(ng)for(const auto& d:ctx.decisions)rhsValues.push_back(std::get<ArcDecision>(d).use?1:0);
    for(const auto& set:sets)rhsValues.push_back(rhs(s,set));
    if(mixed)for(const auto& c:mixed->definitions)rhsValues.push_back(c.rhs);
    std::vector<char>senses(nr,'E');for(std::size_t j=ne;j<senses.size();++j)senses[j]='L';
    std::vector<int>zero(nr);api(solver.addConstraints(nr,0,zero.data(),nullptr,nullptr,senses.data(),rhsValues.data(),nullptr));
    std::vector<int>beg,ind;std::vector<double>val,cost;
    for(const auto& r:routes) {
        beg.push_back(int(ind.size()));cost.push_back(phaseOne?0:r.cost);int row=0;
        auto add=[&](int coefficient){if(coefficient){ind.push_back(row);val.push_back(coefficient);}++row;};
        for(const auto& c:s.customers)add(covers(r.route,c.id));
        for(const auto& k:s.externalStarts)add(r.route.startKey==k.startKey);
        if(ng)for(const auto& d:ctx.decisions)add(coefficient(r.route,std::get<ArcDecision>(d),ctx.strategy));
        for(const auto& set:sets)add(internal(r.route,set));
        if(mixed)for(const auto& c:mixed->definitions)add(oracleCut(r.route,*mixed,c));
    }
    if(phaseOne)for(std::size_t h=0;h<ne;++h){beg.push_back(int(ind.size()));ind.push_back(int(h));val.push_back(1);cost.push_back(1);}
    const int nc=int(cost.size());std::vector<double>lo(nc),hi(nc,SOLVER_INFINITY);
    if(nc)api(solver.addVars(nc,int(ind.size()),beg.data(),ind.data(),val.data(),cost.data(),lo.data(),hi.data(),nullptr,nullptr));
    api(solver.updateModel());api(solver.optimize());int raw=0;api(solver.getStatus(&raw));const auto status=Solver::classifyStatus(raw,false);
    if(status.termination==SolverTermination::Infeasible)return {};
    check(status.termination==SolverTermination::Optimal,"oracle did not prove LP optimal");double objective=0;api(solver.getObjVal(&objective));return objective;
}
double coefficientAt(const RmpModelSnapshot& s,int column,int row) {for(auto [h,v]:s.columns.at(column).coefficients)if(h==row)return v;return 0;}
void matrix() {
    {
        using NodeCgDetail::startInArcMemory;
        using Axis=BidirectionalSplitResource;
        using Memory=Cuts::LmMemoryMode;
        check(!startInArcMemory(Memory::Node,true,8.,Axis::Capacity) &&
              startInArcMemory(Memory::Node,true,8.01,Axis::Capacity),"capacity memory threshold");
        check(!startInArcMemory(Memory::Node,true,30.,Axis::Time) &&
              startInArcMemory(Memory::Node,true,30.01,Axis::Time),"time memory threshold");
        check(!startInArcMemory(Memory::Node,false,40.,Axis::Capacity) &&
              startInArcMemory(Memory::Arc,false,1.,Axis::Time),"child/explicit memory choice");
    }
    {
        const auto sample=fractional();StageSolveSession session(sample);
        auto m=session.makeRmp({},{});m->addInitialRoutes();
        close(session.averageRouteLength(),10);
        session.observeRouteLength(m->columns());
        close(session.averageRouteLength(),1);
        m->addRoutes({{0,{3,5}},{0,{3,8}},{0,{5,8}}});
        session.observeRouteLength(m->columns());
        close(session.averageRouteLength(),1.25);
    }
    close(RmpDetail::feasibleCutDual(7.9936057773011271e-15),0);
    check(RmpDetail::feasibleCutDual(-1e-15)==-1e-15,"small negative dual was discarded");
    bool rejectedPositive=false;try{RmpDetail::feasibleCutDual(1e-3);}catch(...){rejectedPositive=true;}check(rejectedPositive,"material positive dual accepted");
    auto s=fractional();StageSolveSession session(s);auto cuts=session.withRccCuts({{3,5,8}});RmpOptions o;o.cuts=cuts;
    auto model=session.makeRmp({},o);model->addInitialRoutes();auto snapshot=model->inspectModel();
    check(snapshot.rows.size()==4 && snapshot.columns.size()==6,"cut incorrectly added an artificial column");
    check(snapshot.senses.back()=='L' && snapshot.rhs.back()==1 && snapshot.rows.back().cutId==cuts->definitions[0].id,"mixed row metadata");
    for(int j=0;j<3;++j)check(snapshot.columns[j].coefficients==std::vector<std::pair<int,double>>{{j,1}},"artificial touches cut");
    check(snapshot.columns[3].routeId==0 && model->columns()[0].lpColumn==3,"real column offset uses total row count");
    auto phase=model->solveLp();check(phase.status==RmpLpStatus::OptimalRmp,phase.message);close(*phase.artificialSum,0);
    check(phase.artificial.size()==4 && phase.artificial[3]==0,"artificial-by-row compatibility");model->enterCostPhase();
    model->addRoutes({{0,{3,5}},{0,{3,8}},{0,{5,8}}});auto lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);close(*lp.objective,40);
    snapshot=model->inspectModel();for(int j=6;j<9;++j)close(coefficientAt(snapshot,j,3),1);
    check(lp.duals->cutDuals.size()==1 && lp.duals->cutDuals.begin()->second<0,"negative cut dual not exercised");
    auto& pricing=session.pricing();pricing.bindCuts(cuts);auto priced=pricing.price(*lp.duals,{});check(priced.status==PricingStatus::Complete,priced.message);
    auto b=RootCgDetail::computeBound(s,lp,priced);check(b.rowCount==3,"cut counted as mass equality");close(b.dualSum,40);check(b.lowerBound<=40 && b.lowerBound>39.999,"weighted dual bound");
    // RC101: adding a strictly zero dual does not add any RC arithmetic.
    // A tiny nonzero price must still be included in the rounding guard.
    auto extra=session.withRccCuts({{3,5}},cuts);
    auto augmented=lp;
    augmented.cuts=augmented.duals->cuts=extra;
    augmented.stamp.cutRevision=augmented.duals->stamp.cutRevision=extra->revision;
    pricing.bindCuts(extra);
    auto guard=[&](double y) {
        augmented.duals->cutDuals[extra->definitions.back().id]=y;
        const auto checkPrice=pricing.price(*augmented.duals,{});
        return RootCgDetail::computeBound(s,augmented,checkPrice).rcRoundingGuard;
    };
    check(guard(-0.)==b.rcRoundingGuard,"zero cut inflated rc correction");
    check(guard(-1e-15)>b.rcRoundingGuard,"tiny nonzero price excluded from correction");
    pricing.bindCuts(cuts);
    auto stale=priced;stale.cuts=std::make_shared<const CutState>(*cuts);bool rejected=false;
    try{RootCgDetail::validatePricingResult(s,lp,stale,PricingBackend::PlainLabeling);}catch(...){rejected=true;}check(rejected,"same version different cut object accepted");
    // Non-elementary coefficients greater than RHS must enter the matrix, not be silently filtered.
    auto relaxed=sample();relaxed.externalStarts.clear();relaxed.originStart.remainingCapacity=3;
    StageSolveSession more(relaxed);o.cuts=more.withRccCuts({{3,5}});o.ng=makeNgState(more.data(),1);
    auto rmp=more.makeRmp({},o);auto ids=rmp->addRoutes({{0,{3,5,3}},{0,{8}}});auto raw=rmp->inspectModel();
    close(coefficientAt(raw,rmp->columns().at(ids[0]).lpColumn,3),2);
    auto p1=rmp->solveLp();check(p1.status==RmpLpStatus::OptimalRmp,p1.message);
    // Row RHS is 1, so a column of coefficient 2 may still have positive LP weight <= 1/2.
    check(p1.lambda[0]>0 && p1.lambda[0]<=.5+1e-7,"large-coefficient fractional column incorrectly removed");
}
void numericalFixture() {
    // Persisted seed 20261118 trial 50: redundant RCCs can yield a +8e-15 CPLEX dual.
    StageProblem s;s.stageId=73;s.fixedCostAfterTau=.85;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};
    s.customers={{3,{3,2},0,0,44,1},{10,{6,3},1,2,27,0},{17,{2,5},1,2,19,2},{24,{9,3},0,0,29,0},{31,{4,3},1,0,24,0}};
    const auto sets=allSets(s);
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}) {
        RootCgOptions o(backend);o.manualRccSets=sets;o.ng.enabled=ng;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
        auto r=DVRP_RootCgController{}.solve(s,{9,strategy,{}},o);check(r.status==RootCgStatus::LpConverged,r.message);
        auto expected=full(s,r.context,r.ng,sets);check(expected.has_value(),"numerical regression oracle infeasible");
        close(*r.snapshot->lp.objective,*expected);check(r.snapshot->bound->lowerBound<=*expected,"projected dual bound invalid");
    }
}
void fixtures() {
    auto s=fractional();s.fixedCostAfterTau=7;
    for(auto backend:backends) {
        RootCgOptions o(backend);auto base=DVRP_RootCgController{}.solve(s,o);check(base.status==RootCgStatus::LpConverged,base.message);close(*base.snapshot->lp.objective,30);
        o.manualRccSets={{3,5,8}};auto r=DVRP_RootCgController{}.solve(s,o);++cgCalls;
        check(r.status==RootCgStatus::LpConverged && r.cuts,r.message);close(*r.snapshot->lp.objective,40);close(*r.snapshot->bound->totalRmpObjective,47);
        auto expected=full(s,{},nullptr,o.manualRccSets);check(expected.has_value(),"full cut LP infeasible");close(*expected,*r.snapshot->lp.objective);
        o.useHeuristicPricing=true;auto h=DVRP_RootCgController{}.solve(s,o);check(h.status==RootCgStatus::LpConverged,h.message);close(*h.snapshot->lp.objective,40);
        for(const auto& it:h.iterations)check(it.requestedLpMethod==RmpLpMethod::Configured,"unrequested LP schedule");
        // Keep the LP fractional (30, IP=40): the manual RCC above closes the
        // integer gap and may legitimately stop before the level entry check.
        auto scheduled=o;scheduled.routeoptSchedule=true;scheduled.manualRccSets.clear();
        const auto aligned=DVRP_RootCgController{}.solve(s,scheduled);
        check(aligned.status==RootCgStatus::LpConverged,aligned.message);close(*aligned.snapshot->lp.objective,30);
        int barriers=0,primals=0;
        for(const auto& it:aligned.iterations) {
            if(it.phase==RmpPhase::Feasibility)check(it.requestedLpMethod==RmpLpMethod::Configured,"Phase-I method override");
            barriers+=it.requestedLpMethod==RmpLpMethod::Barrier;
            primals+=it.requestedLpMethod==RmpLpMethod::Primal;
        }
        check(barriers>=3 && primals>0,"missing level entry or column reoptimization");
        scheduled.softBox=true;
        const auto boxed=DVRP_RootCgController{}.solve(s,scheduled);
        check(boxed.status==RootCgStatus::LpConverged && !boxed.snapshot->lp.softBoxActive,boxed.message);
        close(*boxed.snapshot->lp.objective,30);
        bool rechecked=false,exact=false;
        for(const auto& it:boxed.iterations) {
            if(it.action=="reoptimize before checking HEAVY perturbations")rechecked=true;
            if(it.phase==RmpPhase::Cost && it.pricingStatus && it.pricingLevel==PricingLevel::Exact) {
                check(rechecked && !it.softBoxActive,"EXACT used perturbed objective");exact=true;
            }
            if(it.softBoxActive)check(!it.bound,"softbox leaked a node proof");
        }
        check(exact,"missing unperturbed exact pass");
        auto after=scheduled;after.cuts.mode=CutMode::Both;after.cuts.routeoptSchedule=true;
        const auto added=DVRP_RootCgController{}.solve(s,after);
        // Here the RCC closes the integer gap, unlike the no-cut fixture
        // above. Require both independent witnesses; do not assume an LP stamp.
        check(added.status==RootCgStatus::IntegerGapClosed && added.retainedLowerBound &&
              added.incumbent && added.pruningUpperBound && added.cutStatistics.newRcc>0,added.message);
        close(*added.retainedLowerBound,40);close(*added.pruningUpperBound,40);
        close(added.incumbent->routeCost,40);
        bool validated=false;
        for(std::size_t i=1;i<added.iterations.size();++i) {
            const auto& v=added.iterations[i-1];
            if(v.action!="validate new cuts; reoptimize pricing entry")continue;
            check(v.requestedLpMethod==RmpLpMethod::Dual && !v.pricingStatus &&
                  added.iterations[i].requestedLpMethod==RmpLpMethod::Barrier,
                  "cut validation and new pricing LP methods were conflated");
            validated=true;
        }
        check(validated,"missing dual-simplex cut validation");
        for(auto& c:s.customers)c.dueDate=0;auto infeasible=DVRP_RootCgController{}.solve(s,o);
        check(infeasible.status==RootCgStatus::LpInfeasible && infeasible.snapshot->bound->phase==RmpPhase::Feasibility,infeasible.message);
        check(!infeasible.snapshot->bound->totalLowerBound && !infeasible.retainedLowerBound,"Phase-I proof used as distance lower bound");
        const auto phase=full(s,{},nullptr,o.manualRccSets,true);check(phase && *phase>0,"independent phase-I contradiction");
        check(infeasible.snapshot->bound->lowerBound<=*phase+1e-7,"invalid feasibility bound");s=fractional();s.fixedCostAfterTau=7;
    }
}
void phaseOne() {
    // A=-10, B=0, C=10. The real triangle needs all three pairs at 1/2.
    // With perturbations AB=BC=.6 is feasible; AC has positive RC and is
    // cleaned. Tightening the box or clearing it must reopen Phase-I.
    for(bool shrink:{false,true}) {
        auto triangle=fractional();triangle.customers[0].location={-10,0};triangle.customers[1].location={0,0};
        DVRP_RmpController box(triangle);
        const std::vector<StageRoute> pairs{{0,{3,5}},{0,{5,8}},{0,{3,8}}};
        box.addRoutes(pairs);
        auto lp=box.solveLp();close(*lp.artificialSum,0);box.enterCostPhase();lp=box.solveLp();close(*lp.objective,40);
        auto center=*lp.duals;center.customers={{3,0},{5,1.5},{8,0}};
        box.setSoftBox(center,1.,.4);lp=box.solveLp();
        check(lp.status==RmpLpStatus::OptimalRmp && lp.softBoxActive,lp.message);
        check(box.routeOptColumnCount()==10 && box.lpColumnCount()==12,"wrong auxiliary block count");
        check(box.cleanColumnsRouteOpt(lp,.5)==1,"expected AC to leave the perturbed LP");
        if(shrink)box.shrinkSoftBox();else box.clearSoftBox();
        lp=box.solveLp(30,RmpLpMethod::Primal);
        check(lp.status==RmpLpStatus::OptimalRmp && lp.phase==RmpPhase::Feasibility &&
              !lp.softBoxActive && *lp.artificialSum>0,"lost Phase-I after softbox cleanup: "+lp.message);
        box.addRoutes(pairs);lp=box.solveLp();close(*lp.artificialSum,0);
        box.enterCostPhase();lp=box.solveLp();close(*lp.objective,40);
    }
    auto s=fractional();StageSolveSession session(s);RmpOptions o;o.cuts=session.withRccCuts({{3,5,8}});
    auto rmp=session.makeRmp({},o);rmp->addRoutes({{0,{3,5}},{0,{3,8}},{0,{5,8}}});
    auto p=rmp->solveLp();check(p.status==RmpLpStatus::OptimalRmp,p.message);close(*p.artificialSum,1);
    check(p.duals->cutDuals.begin()->second<0,"Phase-I cut dual not exercised");
    auto& pricing=session.pricing();pricing.bindCuts(o.cuts);auto priced=pricing.price(*p.duals,{});
    check(priced.status==PricingStatus::Complete&&!priced.candidates.empty(),priced.message);
    auto bound=RootCgDetail::computeBound(s,p,priced);check(bound.lowerBound<=0 && !bound.totalLowerBound,"restricted Phase-I misreported complete infeasibility/distance");
    std::vector<StageRoute> routes;for(const auto& r:priced.candidates)routes.push_back(r.route);rmp->addRoutes(routes);
    rmp->addInitialRoutes();p=rmp->solveLp();close(*p.artificialSum,0);rmp->enterCostPhase();p=rmp->solveLp();close(*p.objective,40);
}
void random() {
    std::mt19937 rng(20261118);
    for(int t=0;t<100;++t) {
        const auto s=randomStage(rng,t);const auto sets=allSets(s);const auto all=enumerateStage(s);
        const auto integerOracle=solveFullMip(all); // Original v4 model, no production cuts/filtering.
        try{for(auto strategy:strategies) {
            BranchContext ctx{9,strategy,{}};const auto choices=candidates(all,strategy);
            for(int j=0;j<t%4 && !choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;ctx.decisions.push_back(a);}ctx=normalizeBranches(s,ctx);
            for(bool ng:{false,true})for(auto backend:backends) {
                RootCgOptions o(backend);o.manualRccSets=sets;o.ng.enabled=ng;o.ng.initialSize=1+t%2;o.ng.maxAugmentationRounds=0;
                o.useHeuristicPricing=t%2;o.pricing.maxNegativeRoutesPerStart=t%3?16:1;
                auto r=DVRP_RootCgController{}.solve(s,ctx,o);++cgCalls;
                auto expected=full(s,ctx,r.ng,sets);
                if(expected) {
                    check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound,r.message);
                    close(*r.snapshot->lp.objective,*expected,"full cut LP differs from CG");
                    check(r.snapshot->bound->lowerBound<=*expected+1e-7,"cut CG bound exceeds full LP");
                    if(ctx.decisions.empty() && integerOracle.routeCost)
                        check(r.snapshot->bound->lowerBound<=*integerOracle.routeCost+1e-7,"root cut bound exceeds independent integer optimum");
                    if(r.cuts)check(r.snapshot->lp.cuts==r.cuts && r.snapshot->bound->cuts==r.cuts,"lost cut snapshot");
                } else check(r.status==RootCgStatus::LpInfeasible,r.message);
            }
        }}catch(const std::exception& e){save(s,t,e.what());throw std::runtime_error("trial="+std::to_string(t)+" "+e.what());}
    }
}
void lifecycle() {
    auto s=sample();std::shared_ptr<const SolverResourceStatistics> resources;
    for(int trial=0;trial<6;++trial) {
        StageSolveSession session(s);resources=session.resources();auto parent=session.withRccCuts({{3,5}});
        for(auto backend:backends)for(auto strategy:strategies) {
            RootCgOptions o(backend);o.ng.enabled=true;o.ng.initialSize=1;
            NodeState root{{0,strategy,{}},{},nullptr,parent};auto r=DVRP_NodeSolver{}.solve(session,root,o);check(r.status==RootCgStatus::LpConverged,r.message);
            for(bool side:{true,false,true}) {
                auto ctx=normalizeBranches(s,{4,strategy,{ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},side}}});
                auto extra=side?session.withRccCuts({{3,5,8}},parent):parent;
                NodeState node{ctx,r.inheritableRoutes,r.ng,extra};auto warm=DVRP_NodeSolver{}.solve(session,node,o);
                node.seedRoutes.clear();auto cold=DVRP_NodeSolver{}.solve(session,node,o);check(warm.status==cold.status,"sibling warm/cold status");
                if(warm.status==RootCgStatus::LpConverged)close(*warm.snapshot->lp.objective,*cold.snapshot->lp.objective);
                check(parent->definitions.size()==1 && parent->revision==1,"sibling mutates parent cut state");
            }
            check(resources->modelsCreated==resources->modelsDestroyed,"active model leaked");
        }
    }
    check(resources->environmentsCreated==resources->environmentsDestroyed && resources->modelsCreated==resources->modelsDestroyed,"session resource leak");
}
void limits() {
    auto s=fractional();RootCgOptions o(PricingBackend::BucketGraph);o.manualRccSets={{3,5,8}};
    auto base=DVRP_RootCgController{}.solve(s,o);check(base.status==RootCgStatus::LpConverged,base.message);
    for(std::size_t limit=0;limit<base.iterations.size();++limit) {
        o.maxIterations=limit;auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::IterationLimit,"iteration limit ignored");
        if(r.retainedLowerBound)check(*r.retainedLowerBound<=40,"interrupted scalar bound invalid");
        if(r.snapshot&&r.snapshot->bound && r.snapshot->bound->phase==RmpPhase::Cost)check(r.snapshot->bound->lowerBound<=40,"interrupted bound invalid");
    }
    o.maxIterations=10000;o.timeLimitSeconds=0;check(DVRP_RootCgController{}.solve(s,o).status==RootCgStatus::TimeLimit,"zero time limit");
    o.timeLimitSeconds=60;o.pricing.maxLabels=0;auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::ResourceLimit,"label limit");
    o.pricing.maxLabels=200000;o.pricing.maxGraphNodes=0;check(DVRP_RootCgController{}.solve(s,o).status==RootCgStatus::ResourceLimit,"graph limit");
    o.pricing.maxGraphNodes=100000;check(DVRP_RootCgController{}.solve(s,o).status==RootCgStatus::LpConverged,"retry after failure");
    check(DVRP_RootCgController{}.solve(s,{1,BranchStrategy::RyanFoster,{}},o).status==RootCgStatus::Error,"RF cuts silently accepted");
    StageSolveSession session(s);auto before=session.resources()->modelsCreated;
    auto corrupt=std::make_shared<CutState>(*session.withRccCuts({{3,5,8}}));corrupt->definitions[0].rhs=-1;
    RmpOptions bad;bad.cuts=corrupt;bool rejected=false;try{session.makeRmp({},bad);}catch(...){rejected=true;}
    check(rejected && session.resources()->modelsCreated==before,"bad cut constructed solver model");
    auto foreign=session.withRccCuts({{3,5}});StageSolveSession another(s);
    NodeState node{{},{},nullptr,foreign};check(DVRP_NodeSolver{}.solve(another,node,RootCgOptions(PricingBackend::PlainLabeling)).status==RootCgStatus::Error,"same stage ID accepted foreign state");
    StageSolveSession tiny(s,0);RootCgOptions options(PricingBackend::PlainLabeling);options.manualRccSets={{3,5,8}};
    check(DVRP_NodeSolver{}.solve(tiny,{},options).status==RootCgStatus::ResourceLimit,"catalog limit lost");
    BpOptions bp(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);bp.nodeCg.manualRccSets={{3,5,8}};
    check(DVRP_BpController{}.solve(s,bp).status==BpStatus::Error,"C0 falsely advertised full BP cuts integration");
}
void ngRebuild(bool lm=false) {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=4;s.customers.push_back({17,{10,0},1,0,90,0});
    for(auto& c:s.customers)c.location={10,0};
    for(auto backend:backends) {
        StageSolveSession session(s);auto cuts=session.withRccCuts({{3,8}});auto ng=makeNgState(session.data(),1);
        if(lm)cuts=session.withLmSrcCuts({{{3},{3}}},cuts);
        NodeState node{{0,BranchStrategy::StartDirectedArc,{}},session.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng,cuts};
        RootCgOptions o(backend);o.addInitialRoutes=false;o.ng.enabled=true;o.ng.initialSize=1;o.ng.augmentationTimeFraction=1;o.ng.minimumRelativeImprovement=0;
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        check(r.ngAugmentations>0 && r.ngFilteredColumns>0,"ng rebuild with cuts not exercised");
        check(r.cuts==cuts && r.snapshot->lp.cuts==cuts && r.snapshot->lp.stamp.cutRevision==cuts->revision,"ng rebuild dropped cuts");
        auto expected=full(s,node.context,r.ng,{},false,cuts.get());check(expected.has_value(),"ng rebuild oracle infeasible");close(*r.snapshot->lp.objective,*expected);
        const auto change=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& i){return i.action=="selective ng augmentation";});
        check(change!=r.iterations.end(),"ng change log absent");o.maxIterations=change->iteration;
        auto stop=DVRP_NodeSolver{}.solve(session,node,o);check(stop.status==RootCgStatus::IterationLimit && !stop.snapshot && stop.retainedLowerBound && *stop.retainedLowerBound<=*expected,"rebuild interruption evidence invalid");
        check(cuts->revision==(lm?2:1) && ng->revision==1,"parent state mutated");
    }
}
void automatic() {
    auto s=fractional();s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}) {
        StageSolveSession session(s);NodeState node;node.context={1,strategy,{}};
        RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
        auto before=DVRP_NodeSolver{}.solve(session,node,o);check(before.status==RootCgStatus::LpConverged,before.message);close(*before.snapshot->lp.objective,30);
        auto& snap=*before.snapshot;
        auto batch=separateRccCuts(session.data(),snap.lp,snap.columns);
        check(batch.status==Cuts::SeparationStatus::Complete && !batch.candidates.empty(),batch.message);
        const auto round=std::make_shared<const CutRoundInput>(session.data(),snap.lp,snap.columns);
        auto same=separateRccCuts(session.data(),round->lp,round->columns,{},{},round);
        check(same.statistics.work==batch.statistics.work && same.status==batch.status &&
              same.candidates.size()==batch.candidates.size() && same.sourceColumns.empty(),"shared RCC input mismatch");
        auto wrong=separateRccCuts(session.data(),snap.lp,snap.columns,{},{},round);
        check(wrong.status==Cuts::SeparationStatus::Error,"foreign LP accepted by cut cache");
        auto plainLm=separateLmSrcCuts(session.data(),snap.lp,snap.columns);
        auto sharedLm=separateLmSrcCuts(session.data(),round->lp,round->columns,{},{},round);
        check(sharedLm.statistics.work==plainLm.statistics.work && sharedLm.status==plainLm.status &&
              sharedLm.candidates.size()==plainLm.candidates.size(),"shared lm input mismatch");
        bool refused=false;
        try{session.withSeparatedRccCuts(same,snap.lp,snap.columns);}catch(const std::invalid_argument&){refused=true;}
        check(refused,"foreign commit accepted by cut cache");
        auto sharedCuts=session.withSeparatedRccCuts(same,round->lp,round->columns);
        check(sharedCuts && sharedCuts->definitions.size()==batch.candidates.size(),"shared RCC commit mismatch");
        Cuts::SeparationBudget limited;limited.maxWork=batch.statistics.work-1;
        check(separateRccCuts(session.data(),round->lp,round->columns,{},limited,round).status==
            Cuts::SeparationStatus::SoftLimit,"cached separation bypassed logical work limit");
        auto cuts=session.withSeparatedRccCuts(batch,snap.lp,snap.columns);
        check(!node.cuts && cuts->revision==1,"batch mutated parent state");
        node.cuts=cuts;node.ng=before.ng;node.seedRoutes=before.inheritableRoutes;
        auto after=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
        check(after.status==RootCgStatus::LpConverged,after.message);close(*after.snapshot->lp.objective,40);
        auto expected=full(s,node.context,after.ng,{{3,5,8}});check(expected.has_value(),"full cut LP infeasible");close(*expected,*after.snapshot->lp.objective);
        check(after.snapshot->bound->lowerBound<=*expected && after.snapshot->lp.stamp.modelGeneration!=snap.lp.stamp.modelGeneration,"stale closure/model reused");
        const auto again=separateRccCuts(session.data(),after.snapshot->lp,after.snapshot->columns);
        check(again.status==Cuts::SeparationStatus::Complete && again.candidates.empty(),again.message);
        auto reject=[&](const RccCutBatch& b,const RmpLpResult& lp,const std::vector<RmpColumn>& columns){bool rejected=false;try{session.withSeparatedRccCuts(b,lp,columns);}catch(...){rejected=true;}check(rejected,"stale/corrupt batch committed");};
        reject(batch,after.snapshot->lp,after.snapshot->columns);
        auto changed=batch;changed.candidates[0].rhs+=1;reject(changed,snap.lp,snap.columns);
        auto staleLp=snap.lp;++staleLp.modelRevision;reject(batch,staleLp,snap.columns);
        staleLp=snap.lp;++staleLp.context.nodeId;reject(batch,staleLp,snap.columns);
        staleLp=snap.lp;staleLp.lambda[0]+=.1;reject(batch,staleLp,snap.columns);
        auto foreign=separateRccCuts(std::make_shared<const StageData>(s),snap.lp,snap.columns);reject(foreign,snap.lp,snap.columns);
        Cuts::SeparationBudget expired;expired.deadline=std::chrono::steady_clock::now();bool cancelled=false;
        try{session.withSeparatedRccCuts(batch,snap.lp,snap.columns,expired);}catch(const Cuts::SeparationStop& stop){cancelled=stop.status==Cuts::SeparationStatus::TimeLimit;}check(cancelled,"commit ignored hard deadline");
        // Same old batch is still safe for a sibling; fresh IDs, no publication on failed commit.
        const auto sibling=session.withSeparatedRccCuts(batch,snap.lp,snap.columns);check(sibling!=cuts && sibling->definitions[0].id!=cuts->definitions[0].id,"cut IDs reused across siblings");
        Cuts::SeparationBudget soft;soft.maxWork=0;auto stop=separateRccCuts(session.data(),snap.lp,snap.columns,{},soft);check(stop.status==Cuts::SeparationStatus::SoftLimit && stop.candidates.empty(),"soft stop returned candidate");
        auto phase=snap.lp;phase.phase=RmpPhase::Feasibility;check(separateRccCuts(session.data(),phase,snap.columns).status==Cuts::SeparationStatus::Error,"Phase-I separator accepted");
        auto tiny=snap.lp;auto zero=std::find(tiny.lambda.begin(),tiny.lambda.end(),0.);check(zero!=tiny.lambda.end(),"missing zero weight for numeric fixture");*zero=-1e-12;
        auto numeric=separateRccCuts(session.data(),tiny,snap.columns);check(numeric.status==Cuts::SeparationStatus::Complete && numeric.statistics.projectedWeights==1,numeric.message);
        check(!numeric.candidates.empty(),"tiny weight projection lost triangle violation");
        for(const auto& cut:numeric.candidates){std::vector<int> set;for(int i:cut.customers)set.push_back(s.customers[i-1].id);double lhs=0;for(std::size_t j=0;j<snap.columns.size();++j)lhs+=tiny.lambda[j]*internal(snap.columns[j].route,set);close(lhs-cut.rhs,cut.violation);}
        *zero=-1e-3;check(separateRccCuts(session.data(),tiny,snap.columns).status==Cuts::SeparationStatus::Error,"materially negative weight accepted");
        o.maxIterations=1;auto incomplete=DVRP_NodeSolver{}.solve(session,node,o);check(incomplete.status==RootCgStatus::IterationLimit,"new cut reported old closure");
    }
}
void automaticRandom() {
    std::mt19937 rng(20261119);std::size_t batches=0,skipped=0;
    for(int trial=0;trial<100;++trial) {
        auto s=randomStage(rng,trial);for(auto& c:s.customers)if(c.demand==0)c.demand=1;
        // Force a useful capacity gap in a subset while preserving the original independent oracle.
        if(trial%5==0){s=fractional();s.stageId=trial;s.externalStarts.push_back({3,StartKind::External,99,{0,0},10,0});}
        const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        try{for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}) {
            StageSolveSession session(s);NodeState node;node.context={trial+1u,strategy,{}};
            const auto choices=candidates(all,strategy);
            if(trial%5!=0 && trial%3 && !choices.empty()){auto a=choices[trial%choices.size()];a.use=trial%2;node.context.decisions.push_back(a);}
            node.context=normalizeBranches(s,node.context);
            RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=1+trial%2;o.ng.maxAugmentationRounds=0;
            auto base=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
            if(base.status==RootCgStatus::LpInfeasible){check(!full(s,node.context,base.ng,{}),"base infeasibility conflict");continue;}
            check(base.status==RootCgStatus::LpConverged,base.message);
            const auto expectedBase=full(s,node.context,base.ng,{});check(expectedBase.has_value(),"base oracle infeasible");close(*expectedBase,*base.snapshot->lp.objective);
            auto batch=separateRccCuts(session.data(),base.snapshot->lp,base.snapshot->columns);
            if(batch.status==Cuts::SeparationStatus::Skipped){++skipped;continue;}
            check(batch.status==Cuts::SeparationStatus::Complete,batch.message);if(batch.candidates.empty())continue;++batches;
            Sets sets;for(const auto& cut:batch.candidates){sets.emplace_back();for(int i:cut.customers)sets.back().push_back(s.customers.at(i-1).id);
                double lhs=0;for(std::size_t j=0;j<base.snapshot->columns.size();++j)lhs+=base.snapshot->lp.lambda[j]*internal(base.snapshot->columns[j].route,sets.back());
                check(cut.rhs==rhs(s,sets.back()),"independent automatic RHS");close(lhs-cut.rhs,cut.violation);}
            node.ng=base.ng;node.seedRoutes=base.inheritableRoutes;node.cuts=session.withSeparatedRccCuts(batch,base.snapshot->lp,base.snapshot->columns);
            auto after=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
            const auto expected=full(s,node.context,after.ng,sets);
            if(!expected)check(after.status==RootCgStatus::LpInfeasible,"cut LP infeasibility conflict");
            else {check(after.status==RootCgStatus::LpConverged,after.message);close(*after.snapshot->lp.objective,*expected);
                check(after.snapshot->bound->lowerBound<=*expected && *after.snapshot->lp.objective>=*expectedBase-1e-6,"automatic cut bound regression");
                if(node.context.decisions.empty() && mip.routeCost)check(after.snapshot->bound->lowerBound<=*mip.routeCost+1e-6,"RCC lower bound exceeds original MIP");}
        }}catch(const std::exception& e){save(s,trial,e.what(),20261119);throw;}
    }
    check(batches>=20*16,"automatic cut integration not exercised");std::cout<<"seed=20261119 stages=100 configurations=1600 batches="<<batches<<" skipped="<<skipped<<'\n';
}
void lmPerStartMatrix() {
    auto s=sample();
    s.customers.push_back({17,{2,0},1,0,90,0});
    s.externalStarts.back().remainingCapacity=3;
    StageSolveSession session(s);
    Cuts::LmSrcSpec spec;
    spec.customers={8,3,5};
    spec.byStart[0].memory={3,5,8};
    spec.byStart[3].memory={17,8,5,3};
    spec.byStart[42]={Cuts::LmMemoryMode::Arc,{},{{17,3}}};
    const auto old=session.withLmSrcCuts({spec});
    RmpOptions options;options.cuts=old;
    auto model=session.makeRmp({},options);
    model->addInitialRoutes();
    const std::vector<StageRoute> initial{{0,{3,17,5}},{3,{3,17,5}},{42,{3,17,5}}};
    const std::vector<StageRoute> later{{0,{5,17,3}},{3,{5,17,3}},{42,{5,17,3}}};
    const auto first=model->addRoutes(initial);
    // Read actual solver coefficients, not cached CutDefinition evaluations.
    auto verify=[&](const auto& ids,int last) {
        const auto raw=model->inspectModel();
        check(raw.rows.size()==7 && raw.rows.back().cutId==old->definitions.front().id,
              "per-start rules must share one row and CutId");
        const int row=raw.rows.back().lpRow;
        close(coefficientAt(raw,model->columns().at(ids.at(0)).lpColumn,row),0);
        close(coefficientAt(raw,model->columns().at(ids.at(1)).lpColumn,row),1);
        close(coefficientAt(raw,model->columns().at(ids.at(2)).lpColumn,row),last);
    };
    verify(first,0);
    auto toCost=[](DVRP_RmpController& rmp) {
        const auto phaseI=rmp.solveLp();
        check(phaseI.status==RmpLpStatus::OptimalRmp,phaseI.message);
        close(phaseI.artificialSum.value(),0);
        rmp.enterCostPhase();
    };
    toCost(*model);
    // Extend ONLY key 42. The original arc must survive the union.
    spec.byStart.at(42).arcMemory={{5,17}};
    const auto updated=session.withLmSrcCuts({spec},old);
    check(updated->revision==old->revision+1 && old->definitions.front().byStart.at(42).arcMemory.size()==1,
          "per-start update mutated the parent");
    check(model->updateDomain({},updated)==0,"per-start update dropped a route");
    verify(first,1);
    const auto second=model->addRoutes(later);
    verify(second,1);
    options.cuts=updated;
    auto fresh=session.makeRmp({},options);
    fresh->addInitialRoutes();fresh->addRoutes(initial);fresh->addRoutes(later);toCost(*fresh);
    const auto warm=model->inspectModel(),cold=fresh->inspectModel();
    check(warm.columns.size()==cold.columns.size(),"updated model differs from fresh column count");
    for(std::size_t j=0;j<warm.columns.size();++j)
        check(warm.columns[j].coefficients==cold.columns[j].coefficients,"per-start matrix differs from fresh model");
    const auto a=model->solveLp(),b=fresh->solveLp();
    check(a.status==RmpLpStatus::OptimalRmp && b.status==RmpLpStatus::OptimalRmp,"per-start reoptimization failed");
    close(a.objective.value(),b.objective.value());
    model->updateDomain({},old);
    verify(first,0);verify(second,0); // Existing nonzero entries must actually be cleared.
}
void lmMatrix() {
    lmPerStartMatrix();
    auto s=fractional();StageSolveSession session(s);
    auto cuts=session.withLmSrcCuts({{{3,5,8},{3,5,8}}});RmpOptions o;o.cuts=cuts;
    auto model=session.makeRmp({},o);model->addRoutes({{0,{3,5}},{0,{3,8}},{0,{5,8}}});
    auto raw=model->inspectModel();check(raw.rows.size()==4 && raw.columns.size()==6,"lm artificial row count");
    for(int j=0;j<3;++j)check(raw.columns[j].coefficients==std::vector<std::pair<int,double>>{{j,1}},"lm artificial touches inequality");
    for(int j=3;j<6;++j)close(coefficientAt(raw,j,3),1);
    auto lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);close(*lp.artificialSum,1);
    check(lp.duals->cutDuals.begin()->second<0,"lm Phase-I dual not exercised");
    auto& p=session.pricing();p.bindCuts(cuts);
    for(auto backend:backends) {PricingOptions po;po.backend=backend;auto r=p.price(*lp.duals,po);check(r.status==PricingStatus::Complete && !r.candidates.empty(),r.message);
        auto bound=RootCgDetail::computeBound(s,lp,r);check(bound.lowerBound<=0 && !bound.totalLowerBound,"lm Phase-I false distance proof");}
    model->addInitialRoutes();lp=model->solveLp();close(*lp.artificialSum,0);model->enterCostPhase();lp=model->solveLp();close(*lp.objective,40);
    // Same base is legal for RCC and lm-SRC; separate IDs, separate quotas.
    auto both=session.withRccCuts({{3,5,8}},cuts);check(both->definitions.size()==2 && both->definitions[0].id!=both->definitions[1].id,"cross-family deduplication");
    auto expected=full(s,{},nullptr,{},false,both.get());close(*expected,40);
    StageSolveSession onlyRcc(s);NodeState root;root.cuts=onlyRcc.withRccCuts({{3}});
    auto before=DVRP_NodeSolver{}.solve(onlyRcc,root,RootCgOptions(PricingBackend::PlainLabeling));check(before.status==RootCgStatus::LpConverged,before.message);
    Cuts::LmSrcSeparationOptions cap;cap.maxActiveCuts=1;
    auto batch=separateLmSrcCuts(onlyRcc.data(),before.snapshot->lp,before.snapshot->columns,cap);
    check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==1,"RCC consumed lm quota");
    auto merged=commitWithCheckedAllowance(onlyRcc,batch,before.snapshot->lp,before.snapshot->columns);check(merged->definitions.size()==2,"mixed batch commit");
    // Conversely, a dormant lm-1SRC must not consume the one-RCC quota.
    StageSolveSession onlyLm(s);root.cuts=onlyLm.withLmSrcCuts({{{3},{3}}});
    before=DVRP_NodeSolver{}.solve(onlyLm,root,RootCgOptions(PricingBackend::PlainLabeling));check(before.status==RootCgStatus::LpConverged,before.message);
    Cuts::RccSeparationOptions rc;rc.maxActiveCuts=1;
    auto rcc=separateRccCuts(onlyLm.data(),before.snapshot->lp,before.snapshot->columns,rc);
    check(rcc.status==Cuts::SeparationStatus::Complete && rcc.candidates.size()==1,"lm consumed RCC quota");
    check(onlyLm.withSeparatedRccCuts(rcc,before.snapshot->lp,before.snapshot->columns)->definitions.size()==2,"mixed RCC commit");
}
void lmMemoryUpdate() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=5;
    s.customers.push_back({17,{10,0},0,0,90,0});s.customers.push_back({24,{10,0},0,0,90,0});
    for(auto& c:s.customers){c.location={10,0};c.demand=0;}
    for(auto backend:backends) {
        StageSolveSession session(s);auto old=session.withLmSrcCuts({{{3},{3,5}}});auto ng=makeNgState(session.data(),1);
        RmpOptions mo;mo.cuts=old;mo.ng=ng;auto model=session.makeRmp({},mo);
        model->addRoutes({{0,{3,8,3}},{0,{8}},{0,{5}},{0,{17}},{0,{24}}});
        auto lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);close(*lp.artificialSum,0);
        model->enterCostPhase();lp=model->solveLp();close(lp.lambda[0],.5);
        Cuts::LmSrcSeparationOptions legacy;legacy.maxBaseSize=3;legacy.optimizeMemory=false;
        auto batch=separateLmSrcCuts(session.data(),lp,model->columns(),legacy);check(batch.status==Cuts::SeparationStatus::Complete,batch.message);
        check(batch.candidates.size()==1 && batch.candidates[0].definition.id==old->definitions[0].id,"active 1SRC memory update missing");
        auto next=commitWithCheckedAllowance(session,batch,lp,model->columns());
        check(next->revision==old->revision+1 && next->definitions[0].id==old->definitions[0].id,"update identity/revision");
        check(next->definitions[0].memory==std::vector<int>({1,2,3}) && old->definitions[0].memory==std::vector<int>({1,2}),"memory not monotone/parent mutated");
        check(oracleCut(model->columns()[0].route,*old,old->definitions[0])==0 && oracleCut(model->columns()[0].route,*next,next->definitions[0])==1,"old column did not change coefficient");
        auto& pricing=session.pricing();pricing.bindNg(ng);pricing.bindCuts(next);
        check(pricing.price(*lp.duals,{}).status==PricingStatus::Error,"stale memory dual accepted");
        RootCgOptions opts(backend);opts.ng.enabled=true;opts.ng.maxAugmentationRounds=0;
        NodeState node{{},session.remember(model->columns()),ng,next};
        auto warm=DVRP_NodeSolver{}.solve(session,node,opts);++cgCalls;check(warm.status==RootCgStatus::LpConverged,warm.message);
        auto expected=full(s,{},warm.ng,{},false,next.get());check(expected.has_value(),"updated oracle infeasible");close(*warm.snapshot->lp.objective,*expected);
        for(std::size_t j=0;j<warm.snapshot->columns.size();++j)if(oracleCut(warm.snapshot->columns[j].route,*next,next->definitions[0]))close(warm.snapshot->lp.lambda[j],0);
        node.seedRoutes.clear();auto cold=DVRP_NodeSolver{}.solve(session,node,opts);close(*cold.snapshot->lp.objective,*expected);
        node.cuts=old;auto sibling=DVRP_NodeSolver{}.solve(session,node,opts);check(sibling.status==RootCgStatus::LpConverged,sibling.message);
        close(*sibling.snapshot->lp.objective,*full(s,{},sibling.ng,{},false,old.get()));
        opts.pricing.maxLabels=0;auto stop=DVRP_NodeSolver{}.solve(session,node,opts);check(stop.status==RootCgStatus::ResourceLimit,"lm resource interruption");
        opts.pricing.maxLabels=200000;check(DVRP_NodeSolver{}.solve(session,node,opts).status==RootCgStatus::LpConverged,"lm retry after interruption");
        auto bad=std::make_shared<CutState>(*old);bad->definitions[0].memory.clear();mo.cuts=bad;bool rejected=false;
        try{session.makeRmp({},mo);}catch(...){rejected=true;}check(rejected,"invalid lm memory constructed model");
    }
}
void lmAutomatic() {
    auto s=fractional();s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}) {
        StageSolveSession session(s);NodeState node;node.context={1,strategy,{}};
        RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
        auto base=DVRP_NodeSolver{}.solve(session,node,o);check(base.status==RootCgStatus::LpConverged,base.message);close(*base.snapshot->lp.objective,30);
        const auto& snap=*base.snapshot;auto batch=separateLmSrcCuts(session.data(),snap.lp,snap.columns);
        check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==1,batch.message);
        node.cuts=commitWithCheckedAllowance(session,batch,snap.lp,snap.columns);node.seedRoutes=base.inheritableRoutes;node.ng=base.ng;
        auto after=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;check(after.status==RootCgStatus::LpConverged,after.message);close(*after.snapshot->lp.objective,40);
        close(*full(s,node.context,after.ng,{},false,node.cuts.get()),40);
        check(after.snapshot->bound->lowerBound<=40 && after.snapshot->bound->lowerBound>39.999,"lm weighted bound");
        check(after.snapshot->lp.stamp.modelGeneration!=snap.lp.stamp.modelGeneration,"memory/cut rebuild reused proof");
        auto reject=[&](const LmSrcCutBatch& b,const RmpLpResult& lp,const std::vector<RmpColumn>& columns){bool rejected=false;
            try{session.withSeparatedLmSrcCuts(b,lp,columns);}catch(...){rejected=true;}check(rejected,"corrupt/stale lm batch accepted");};
        reject(batch,after.snapshot->lp,after.snapshot->columns);
        auto bad=batch;bad.candidates[0].definition.memory={1};reject(bad,snap.lp,snap.columns);
        bad=batch;bad.candidates[0].definition.rhs=0;reject(bad,snap.lp,snap.columns);
        bad=batch;bad.candidates[0].definition.id=99;reject(bad,snap.lp,snap.columns);
        auto lp=snap.lp;lp.phase=RmpPhase::Feasibility;reject(batch,lp,snap.columns);
        lp=snap.lp;++lp.context.nodeId;reject(batch,lp,snap.columns);
        lp=snap.lp;lp.lambda[0]+=.1;reject(batch,lp,snap.columns);
        auto columns=snap.columns;columns[0].cost+=1;reject(batch,snap.lp,columns);
        StageSolveSession foreign(s);bool refused=false;try{foreign.withSeparatedLmSrcCuts(batch,snap.lp,snap.columns);}catch(...){refused=true;}check(refused,"same stage ID foreign lm batch");
        Cuts::SeparationBudget soft;soft.maxWork=0;auto stop=separateLmSrcCuts(session.data(),snap.lp,snap.columns,{},soft);check(stop.status==Cuts::SeparationStatus::SoftLimit && stop.candidates.empty(),"lm soft failure publishes batch");
        soft.deadline=std::chrono::steady_clock::now();refused=false;try{session.withSeparatedLmSrcCuts(batch,snap.lp,snap.columns,soft);}catch(const Cuts::SeparationStop& e){refused=e.status==Cuts::SeparationStatus::TimeLimit;}check(refused,"lm commit deadline");
        auto sibling=session.withSeparatedLmSrcCuts(batch,snap.lp,snap.columns);check(sibling->definitions[0].id!=node.cuts->definitions[0].id,"lm ID reused");
        lp=snap.lp;auto zero=std::find(lp.lambda.begin(),lp.lambda.end(),0.);check(zero!=lp.lambda.end(),"numeric zero missing");*zero=-1e-12;
        auto tiny=separateLmSrcCuts(session.data(),lp,snap.columns);check(tiny.status==Cuts::SeparationStatus::Complete && !tiny.candidates.empty(),tiny.message);
        for(const auto& c:tiny.candidates){CutState view;view.data=session.data();double lhs=0;for(std::size_t j=0;j<snap.columns.size();++j)lhs+=lp.lambda[j]*oracleCut(snap.columns[j].route,view,c.definition);close(lhs-c.definition.rhs,c.violation);}
        *zero=-1e-3;check(separateLmSrcCuts(session.data(),lp,snap.columns).status==Cuts::SeparationStatus::Error,"lm accepted negative LP weight");
        o.maxIterations=1;auto interrupted=DVRP_NodeSolver{}.solve(session,node,o);check(interrupted.status==RootCgStatus::IterationLimit,"new lm reported old closure");
        check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"lm node model leak");
    }
}
void lmPartial() {
    auto s=fractional();s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    StageSolveSession session(s);NodeState node;node.context={1,BranchStrategy::StartDirectedArc,{}};
    RootCgOptions options(PricingBackend::PlainLabeling);
    auto base=DVRP_NodeSolver{}.solve(session,node,options);check(base.status==RootCgStatus::LpConverged,base.message);
    const auto& snap=*base.snapshot;auto complete=separateLmSrcCuts(session.data(),snap.lp,snap.columns);
    check(complete.status==Cuts::SeparationStatus::Complete && complete.candidates.size()==1,complete.message);
    std::optional<LmSrcCutBatch> partial;std::size_t prefixes=0;
    for(std::size_t cap=0;cap<complete.statistics.work;++cap) {
        Cuts::SeparationBudget budget;budget.maxWork=cap;
        auto b=separateLmSrcCuts(session.data(),snap.lp,snap.columns,{},budget);
        check(b.statistics.work<=cap,"lm snapshot exceeded work cap");
        if(b.status!=Cuts::SeparationStatus::Partial && b.status!=Cuts::SeparationStatus::Complete){check(b.status==Cuts::SeparationStatus::SoftLimit && !b.data && b.candidates.empty(),"invalid incomplete snapshot");continue;}
        prefixes+=b.status==Cuts::SeparationStatus::Partial;check(b.data==session.data() && b.sourceColumns.size()==snap.columns.size() && b.sourceLp.lambda==snap.lp.lambda,"Partial lost owned provenance");
        for(const auto& c:b.candidates){CutState view;view.data=session.data();long double lhs=0;
            for(std::size_t j=0;j<snap.columns.size();++j)lhs+=snap.lp.lambda[j]*oracleCut(snap.columns[j].route,view,c.definition);
            close(double(lhs)-c.definition.rhs,c.violation);}
        auto committed=session.withSeparatedLmSrcCuts(b,snap.lp,snap.columns);
        check(committed && committed->definitions.size()==1 && !snap.lp.cuts,"partial commit mutated old snapshot");if(b.status==Cuts::SeparationStatus::Partial)partial=b;
    }
    check(prefixes>0 && partial.has_value(),"Partial never reaches application boundary");
    auto rejects=[&](auto b,auto lp,auto columns){bool failed=false;try{session.withSeparatedLmSrcCuts(b,lp,columns);}catch(const std::exception&){failed=true;}check(failed,"corrupt Partial batch accepted");};
    auto stale=snap.lp;++stale.modelRevision;rejects(*partial,stale,snap.columns);
    auto changed=snap.columns;changed[0].cost+=1;rejects(*partial,snap.lp,changed);
    auto bad=*partial;bad.candidates[0].definition.rhs=2;rejects(bad,snap.lp,snap.columns);
    bad=*partial;bad.status=Cuts::SeparationStatus::TimeLimit;rejects(bad,snap.lp,snap.columns);
    Cuts::SeparationBudget deadline;deadline.deadline=std::chrono::steady_clock::now();bool stopped=false;
    try{session.withSeparatedLmSrcCuts(*partial,snap.lp,snap.columns,deadline);}catch(const Cuts::SeparationStop& e){stopped=e.status==Cuts::SeparationStatus::TimeLimit;}check(stopped,"Partial bypassed hard deadline");
    std::size_t commitWork=0;auto good=session.withSeparatedLmSrcCuts(*partial,snap.lp,snap.columns,{},&commitWork);
    for(std::size_t cap=0;cap<commitWork;++cap){Cuts::SeparationBudget b;b.maxWork=cap;std::size_t used=0;bool failed=false;
        try{session.withSeparatedLmSrcCuts(*partial,snap.lp,snap.columns,b,&used);}catch(const Cuts::SeparationStop& e){failed=e.status==Cuts::SeparationStatus::SoftLimit;}
        check(failed && used<=cap && !snap.lp.cuts,"failed commit published state/reset work");}
    node.cuts=good;node.seedRoutes=base.inheritableRoutes;auto after=DVRP_NodeSolver{}.solve(session,node,options);
    check(after.status==RootCgStatus::LpConverged,after.message);close(*after.snapshot->lp.objective,40);
    close(*full(s,node.context,after.ng,{},false,good.get()),40);
    check(after.snapshot->lp.stamp.modelGeneration!=snap.lp.stamp.modelGeneration,"Partial reused old closure proof");
    std::cout<<"snapshot_prefixes="<<complete.statistics.work<<" verified_partials="<<prefixes<<" commit_prefixes="<<commitWork<<'\n';
}
void lmSparseCommit();
void lmReserve() {
    Cuts::SeparationWork empty;RmpLpResult blank;
    check(estimateLmCommitWork(blank,{},0,0,empty)==3 && empty.used==1,"empty commit estimate");
    Cuts::SeparationWork overflow;
    check(estimateLmCommitWork(blank,{},std::numeric_limits<std::size_t>::max(),std::numeric_limits<std::size_t>::max(),overflow)==std::numeric_limits<std::size_t>::max(),"commit estimate wraps around");
    Cuts::SeparationWork stopped;stopped.budget.maxWork=0;bool refused=false;
    try{estimateLmCommitWork(blank,{},8,32,stopped);}catch(const Cuts::SeparationStop&){refused=true;}check(refused,"estimate ignores work budget");
    stopped.budget.maxWork=100;stopped.budget.deadline=std::chrono::steady_clock::now();refused=false;
    try{estimateLmCommitWork(blank,{},8,32,stopped);}catch(const Cuts::SeparationStop& e){refused=e.status==Cuts::SeparationStatus::TimeLimit;}check(refused,"estimate ignores deadline");
    auto s=fractional();s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    std::size_t cases=0;
    for(bool relaxed:{false,true})for(int padding:{0,10,250}) {
        StageSolveSession session(s);NodeState node;node.cuts=session.withLmSrcCuts({{{3},{3}}});
        RootCgOptions o(PricingBackend::PlainLabeling);o.ng.enabled=relaxed;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        auto lp=r.snapshot->lp;auto columns=r.snapshot->columns;
        const auto sampleColumn=columns.front();for(int j=0;j<padding;++j){auto c=sampleColumn;c.id=columns.size();c.lpColumn+=1000+j;columns.push_back(c);lp.lambda.push_back(0);}
        auto batch=separateLmSrcCuts(session.data(),lp,columns);check(!batch.candidates.empty(),"reserve fixture did not separate");
        auto next=commitWithCheckedAllowance(session,batch,lp,columns);check(next->definitions.size()>node.cuts->definitions.size(),"reserved commit did not publish");++cases;
        auto corrupt=batch;corrupt.candidates[0].definition.rhs+=100;refused=false;
        try{commitWithCheckedAllowance(session,corrupt,lp,columns);}catch(const std::exception&){refused=true;}check(refused,"reserve bypasses independent validation");
    }
    std::cout<<"reserve_pool_cases="<<cases<<'\n';
    lmSparseCommit();
}
void lmSparseCommit() {
    auto s=fractional();s.customers.push_back({44,{0,0},0,0,100,0});
    s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    StageSolveSession session(s);NodeState node;
    RootCgOptions o(PricingBackend::PlainLabeling);
    auto root=DVRP_NodeSolver{}.solve(session,node,o);check(root.status==RootCgStatus::LpConverged,root.message);
    auto lp=root.snapshot->lp;auto columns=root.snapshot->columns;
    auto batch=separateLmSrcCuts(session.data(),lp,columns);check(!batch.candidates.empty(),"sparse fixture has no cut");
    CutState view;view.data=session.data();const auto candidate=batch.candidates.front();
    auto sample=std::find_if(columns.begin(),columns.end(),[&](const auto& c){return oracleCut(c.route,view,candidate.definition)>0;});
    check(sample!=columns.end(),"no contributing route");const auto copy=*sample;
    for(int j=0;j<2000;++j){auto c=copy;c.id=columns.size();c.lpColumn+=10000+j;columns.push_back(c);lp.lambda.push_back(0);}
    batch=separateLmSrcCuts(session.data(),lp,columns);check(!batch.candidates.empty(),"zero padding lost candidate");
    std::size_t used=0;auto committed=session.withSeparatedLmSrcCuts(batch,lp,columns,{},&used);
    check(committed && !lp.cuts,"sparse commit failed or mutated parent");
    std::size_t visits=0,nonzeroVisits=0;for(std::size_t j=0;j<columns.size();++j){visits+=columns[j].route.customerSequence.size();if(lp.lambda[j]!=0)nonzeroVisits+=columns[j].route.customerSequence.size();}
    Cuts::SeparationWork planning;std::size_t preparation=0;
    const auto reserve=estimateLmCommitWork(lp,columns,8,4,planning,&preparation);
    const auto legacy=3+2*columns.size()+visits+8*(6+visits+4);
    check(reserve<legacy && used<=reserve,"zero-weight visits still repeated per candidate");
    check(preparation==3+4*columns.size()+2*visits,"discovery preparation estimate changed");
    // A forged zero column must still fail full input validation, even with matching provenance.
    auto reject=[&](auto b,auto values,auto cols){bool failed=false;try{session.withSeparatedLmSrcCuts(b,values,cols);}catch(const std::exception&){failed=true;}check(failed,"invalid sparse batch accepted");};
    auto badColumns=columns;badColumns.back().cost+=1;auto bad=batch;bad.sourceColumns=badColumns;reject(bad,lp,badColumns);
    badColumns=columns;badColumns.back().route.customerSequence[0]=99999;bad=batch;bad.sourceColumns=badColumns;reject(bad,lp,badColumns);
    auto shortLp=lp;shortLp.lambda.pop_back();bad=batch;bad.sourceLp=shortLp;reject(bad,shortLp,columns);
    // Put the threshold between the exact signed violation and the value obtained
    // by discarding the tiny weight. Both signs must affect acceptance.
    for(double tiny:{-1e-10,1e-10}) {
        auto signedLp=lp;signedLp.lambda.back()=tiny;
        auto signedBatch=separateLmSrcCuts(session.data(),signedLp,columns);
        check(Cuts::usableLmBatch(signedBatch.status),signedBatch.message);
        signedBatch.candidates={candidate};long double exact=0,zero=0;
        for(std::size_t j=0;j<columns.size();++j){const int coefficient=oracleCut(columns[j].route,view,candidate.definition);exact+=static_cast<long double>(signedLp.lambda[j])*coefficient;zero+=static_cast<long double>(lp.lambda[j])*coefficient;}
        signedBatch.options.violationTolerance=double((exact+zero)/2-candidate.definition.rhs);
        if(tiny<0)reject(signedBatch,signedLp,columns);
        else check(bool(session.withSeparatedLmSrcCuts(signedBatch,signedLp,columns)),"tiny positive weight was discarded");
    }
    // Three rounds must share SEARCH work, not divide away fixed input/commit costs.
    CutOptions options;options.mode=CutMode::LmSrc;options.maxRounds=3;
    options.maxWorkPerNode=2*reserve+4*columns.size()+2*visits+1000;
    RootCgResult result;auto next=NodeCgDetail::nextCuts(session,lp,columns,options,std::chrono::steady_clock::now()+std::chrono::seconds(30),result);
    check(next && result.cutStatistics.newLm>0,"round slicing starved sparse large-pool separation");
    check(result.cutStatistics.work<=options.maxWorkPerNode,"sparse scheduling exceeded total budget");
    for(const auto& record:result.cutRounds){check(record.work==record.planningWork+record.discoveryWork+record.commitWork,"sparse work ledger mismatch");check(record.commitWork<=record.commitReserve,"sparse commit exceeded reserve");}
    close(*full(s,{},nullptr,{},false,next.get()),40);
    // Exact boundary, cancellation then retry preserve atomic publication.
    Cuts::SeparationBudget limit;limit.maxWork=used-1;bool stopped=false;
    try{session.withSeparatedLmSrcCuts(batch,lp,columns,limit);}catch(const Cuts::SeparationStop&){stopped=true;}
    check(stopped && !lp.cuts,"sparse cancelled commit published state");limit.maxWork=used;
    check(bool(session.withSeparatedLmSrcCuts(batch,lp,columns,limit)),"sparse exact work boundary/retry failed");
    std::cout<<"sparse_columns="<<columns.size()<<" visits="<<visits<<" nonzero_visits="<<nonzeroVisits<<" old_reserve="<<legacy<<" new_reserve="<<reserve<<" actual_commit="<<used<<'\n';
}
void lmRandom() {
    std::mt19937 rng(20261120);std::size_t separated=0;
    for(int t=0;t<100;++t) {
        auto s=randomStage(rng,t);if(t%5==0){s=fractional();s.stageId=t;}
        const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        try{for(auto strategy:strategies) {
            BranchContext ctx{t+1u,strategy,{}};const auto choices=candidates(all,strategy);
            if(t%5 && !choices.empty())for(int j=0;j<t%3;++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;ctx.decisions.push_back(a);}ctx=normalizeBranches(s,ctx);
            for(auto backend:backends)for(bool ng:{false,true}) {
                StageSolveSession session(s);NodeState node;node.context=ctx;
                // Include both families. Triangle trials start without 3SRC so automatic separation must fire.
                auto specs=t%5?lmSpecs(s,t):std::vector<Cuts::LmSrcSpec>{{{3},{3}}};
                if(t%5)node.cuts=session.withRccCuts(allSets(s));node.cuts=session.withLmSrcCuts(specs,node.cuts);
                RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=1+t%2;o.ng.maxAugmentationRounds=0;
                o.useHeuristicPricing=t%2;o.pricing.maxNegativeRoutesPerStart=t%3?16:1;
                auto r=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
                auto expected=full(s,ctx,r.ng,{},false,node.cuts.get());
                if(!expected){check(r.status==RootCgStatus::LpInfeasible,r.message);continue;}
                check(r.status==RootCgStatus::LpConverged,r.message);close(*r.snapshot->lp.objective,*expected,"lm full LP vs CG");
                check(r.snapshot->bound->lowerBound<=*expected+1e-7,"lm invalid LP bound");
                if(ctx.decisions.empty() && mip.routeCost)check(r.snapshot->bound->lowerBound<=*mip.routeCost+1e-7,"lm cut excludes integer optimum");
                auto batch=separateLmSrcCuts(session.data(),r.snapshot->lp,r.snapshot->columns);
                check(batch.status==Cuts::SeparationStatus::Complete,batch.message);
                if(batch.candidates.empty())continue;++separated;
                for(const auto& c:batch.candidates){CutState view;view.data=session.data();long double lhs=0;for(std::size_t j=0;j<r.snapshot->columns.size();++j)lhs+=r.snapshot->lp.lambda[j]*oracleCut(r.snapshot->columns[j].route,view,c.definition);
                    close(double(lhs)-c.definition.rhs,c.violation);}
                node.cuts=commitWithCheckedAllowance(session,batch,r.snapshot->lp,r.snapshot->columns);node.ng=r.ng;node.seedRoutes=r.inheritableRoutes;
                auto after=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;auto afterFull=full(s,ctx,after.ng,{},false,node.cuts.get());
                if(!afterFull)check(after.status==RootCgStatus::LpInfeasible,after.message);
                else {check(after.status==RootCgStatus::LpConverged,after.message);close(*after.snapshot->lp.objective,*afterFull);
                    check(*afterFull>=*expected-1e-6 && after.snapshot->bound->lowerBound<=*afterFull+1e-7,"lm strengthened bound invalid");
                    if(ctx.decisions.empty() && mip.routeCost)check(after.snapshot->bound->lowerBound<=*mip.routeCost+1e-7,"automatic lm exceeds IP");}
            }
        }}catch(const std::exception& e){save(s,t,e.what(),20261120);throw std::runtime_error("lm trial="+std::to_string(t)+" "+e.what());}
    }
    check(separated>=320,"automatic lm integration not exercised");std::cout<<"seed=20261120 stages=100 configurations=1600 separated="<<separated<<'\n';
}
void rank1Automatic() {
    // An odd 5-cycle satisfies every old 1/3SRC; its five-row half cut is violated.
    auto s=fractional();s.customers.push_back({17,{10,0},1,0,90,0});s.customers.push_back({24,{10,0},1,0,90,0});
    s.externalStarts.push_back({3,StartKind::External,99,{0,0},12,0});
    for(auto strategy:strategies)for(auto backend:backends)for(bool relaxed:{false,true}) {
        StageSolveSession session(s);BranchContext ctx{1,strategy,{}};
        RmpOptions ro;ro.ng=relaxed?makeNgState(session.data(),1):nullptr;
        auto model=session.makeRmp(ctx,ro);std::vector<StageRoute> cycle;
        for(int j=0;j<5;++j)cycle.push_back({0,{s.customers[j].id,s.customers[(j+1)%5].id}});
        cycle.push_back({3,{}});model->addRoutes(cycle);
        auto lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);close(*lp.artificialSum,0);
        model->enterCostPhase();lp=model->solveLp();close(*lp.objective,50);
        Cuts::LmSrcSeparationOptions legacy;legacy.maxBaseSize=3;legacy.optimizeMemory=false;
        auto old=separateLmSrcCuts(session.data(),lp,model->columns(),legacy);check(old.candidates.empty(),"5-cycle already cut by old family");
        auto options=legacy;options.maxBaseSize=5;options.optimizeMemory=true;
        auto batch=separateLmSrcCuts(session.data(),lp,model->columns(),options);
        check(batch.status==Cuts::SeparationStatus::Complete && !batch.candidates.empty(),"5-row cut not generated");
        bool uniform=false;for(const auto& c:batch.candidates){long double lhs=0;
            CutState view;view.data=session.data();for(std::size_t j=0;j<model->columns().size();++j)lhs+=lp.lambda[j]*oracleCut(model->columns()[j].route,view,c.definition);
            close(double(lhs-c.definition.rhs),c.violation);uniform|=c.definition.customers.size()==5 && c.definition.denominator==2;}
        check(uniform,"five-row half plan absent");auto cuts=commitWithCheckedAllowance(session,batch,lp,model->columns());
        RootCgOptions o(backend);o.ng.enabled=relaxed;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
        NodeState node{ctx,session.remember(model->columns()),ro.ng,cuts};
        auto after=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;check(after.status==RootCgStatus::LpConverged,after.message);
        close(*after.snapshot->lp.objective,60);close(*full(s,ctx,after.ng,{},false,cuts.get()),60);
        session.pricing().bindContext(ctx);session.pricing().bindNg(ro.ng);session.pricing().bindCuts(cuts);
        check(session.pricing().price(*lp.duals,{}).status==PricingStatus::Error,"weighted cut retained stale dual proof");
    }
}
void rank1Manual() {
    rank1Automatic();
    std::mt19937 rng(20261126);
    for(int t=0;t<20;++t){auto s=randomStage(rng,t);
        while(s.customers.size()<5){int j=int(s.customers.size());s.customers.push_back({100+j*7,{double(j+1),double(j%3)},1,0,50,0});}
        for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}){
            StageSolveSession session(s);auto specs=rank1Specs(s,t);auto cuts=session.withLmSrcCuts(specs);
            validateCutState(*cuts,*session.data());
            // Reverse both parallel arrays: mapping must retain the customer/weight association.
            auto reordered=specs;for(auto& spec:reordered){std::reverse(spec.customers.begin(),spec.customers.end());std::reverse(spec.multipliers.begin(),spec.multipliers.end());}
            auto unchanged=session.withLmSrcCuts(reordered,cuts);check(unchanged==cuts,"ID sorting detached multipliers/created duplicate");
            auto allMemory=reordered;for(auto& spec:allMemory){spec.memory.clear();for(const auto& c:s.customers)spec.memory.push_back(c.id);}
            auto extended=session.withLmSrcCuts(allMemory,cuts);
            check(extended->definitions.size()==cuts->definitions.size(),"weighted memory update creates new cut");
            for(std::size_t j=0;j<cuts->definitions.size();++j)check(cuts->definitions[j].id==extended->definitions[j].id,"weighted update changes CutId");
            RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=1;o.ng.maxAugmentationRounds=0;
            NodeState node;node.context={1,strategy,{}};node.cuts=t%2?extended:cuts;
            auto r=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
            const auto expected=full(s,node.context,r.ng,{},false,node.cuts.get());
            if(!expected)check(r.status==RootCgStatus::LpInfeasible,r.message);
            else{check(r.status==RootCgStatus::LpConverged,r.message);close(*r.snapshot->lp.objective,*expected,"weighted LP differs from independent full LP");
                check(r.snapshot->bound->lowerBound<=*expected+1e-7,"weighted bound invalid");}
        }}
    std::cout<<"seed=20261126 weighted_manual_stages=20 configurations=320\n";
}
}
int main(int argc,char** argv){try{const std::string c=argc>1?argv[1]:"";if(c=="lm_reserve")lmReserve();else if(c=="rank1_manual")rank1Manual();else if(c=="matrix")matrix();else if(c=="fixtures")fixtures();else if(c=="random")random();else if(c=="lifecycle")lifecycle();else if(c=="limits")limits();else if(c=="numeric")numericalFixture();else if(c=="phase_one")phaseOne();else if(c=="ng_rebuild")ngRebuild();else if(c=="automatic")automatic();else if(c=="automatic_random")automaticRandom();else if(c=="lm_matrix")lmMatrix();else if(c=="lm_memory")lmMemoryUpdate();else if(c=="lm_automatic")lmAutomatic();else if(c=="lm_random")lmRandom();else if(c=="lm_partial")lmPartial();else if(c=="lm_ng_rebuild")ngRebuild(true);else throw std::runtime_error("unknown case");std::cout<<"PASS "<<c<<" cg_calls="<<cgCalls<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
