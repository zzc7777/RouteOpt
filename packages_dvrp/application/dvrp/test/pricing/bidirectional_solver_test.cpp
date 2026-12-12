// Full elementary LP/MIP and physical dynamic replay remain independent oracles.
#include "../cuts/cut_test_support.hpp"
#include "../cuts/cut_dynamic_audit.hpp"
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "solver.hpp"
#include <array>
#include <iostream>
#include <fstream>
#include <sstream>
using namespace CutTest;
namespace {
std::size_t solves{},backward{},joins{},stages{};
// Same independent full-column LP formulation as cut_cg_test; it enumerates
// routes and recomputes coefficients, never calls production RMP/pricing.
std::optional<double> fullLp(const StageProblem& s,const BranchContext& ctx,
    const std::shared_ptr<const NgState>& ng,const std::shared_ptr<const CutState>& cuts) {
    using namespace RouteOpt;
    struct Owner {Solver solver{};Owner(){solver.env=nullptr;solver.model=nullptr;}
        ~Owner(){if(solver.model)solver.freeModel();if(solver.env)solver.freeEnv();}} owner;
    auto ok=[](int code){check(!code,"independent LP solver API failed");};auto& v=owner.solver;
    const auto all=universe(s,ctx,ng);
    const int equalities=int(s.customers.size()+s.externalStarts.size()+(ng?ctx.decisions.size():0));
    const int rows=equalities+int(cuts?cuts->definitions.size():0);if(!rows)return 0;
    ok(v.loadEnv(nullptr));ok(v.setEnvOutputFlag(0,true));ok(v.setEnvThreads(1,true));ok(v.setEnvFeasibilityTol(1e-8,true));ok(v.setEnvTimeLimit(30));
    ok(v.newModel("bidirectional_independent_full_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));ok(v.setModelSense(SOLVER_MIN_SENSE));
    std::vector<double> rhsValues(s.customers.size()+s.externalStarts.size(),1);
    if(ng)for(const auto& d:ctx.decisions)rhsValues.push_back(std::get<ArcDecision>(d).use?1:0);
    if(cuts)for(const auto& c:cuts->definitions)rhsValues.push_back(c.rhs);
    std::vector<char> senses(rows,'E');for(int j=equalities;j<rows;++j)senses[j]='L';
    std::vector<int> zero(rows);ok(v.addConstraints(rows,0,zero.data(),nullptr,nullptr,senses.data(),rhsValues.data(),nullptr));
    std::vector<int> begin,indices;std::vector<double> values,costs;
    for(const auto& r:all) {
        begin.push_back(int(indices.size()));costs.push_back(r.cost);int row=0;
        auto add=[&](int x){if(x){indices.push_back(row);values.push_back(x);}++row;};
        for(const auto& c:s.customers)add(covers(r.route,c.id));
        for(const auto& k:s.externalStarts)add(r.route.startKey==k.startKey);
        if(ng)for(const auto& d:ctx.decisions)add(coefficient(r.route,std::get<ArcDecision>(d),ctx.strategy));
        if(cuts)for(const auto& c:cuts->definitions)add(oracleCut(r.route,*cuts,c));
    }
    std::vector<double> lo(costs.size()),hi(costs.size(),SOLVER_INFINITY);
    if(!costs.empty())ok(v.addVars(int(costs.size()),int(indices.size()),begin.data(),indices.data(),values.data(),costs.data(),lo.data(),hi.data(),nullptr,nullptr));
    ok(v.updateModel());ok(v.optimize());int raw{};ok(v.getStatus(&raw));const auto status=Solver::classifyStatus(raw,false);
    if(status.termination==SolverTermination::Infeasible)return {};
    check(status.termination==SolverTermination::Optimal,"full LP oracle incomplete");double objective{};ok(v.getObjVal(&objective));return objective;
}
void restricted() {
    std::mt19937 rng(20261127);std::size_t count{};
    for(int t=0;t<40;++t) {
        const auto s=randomStage(rng,t);const auto elementary=enumerateStage(s);
        for(auto strategy:strategies) {
            const auto choices=candidates(elementary,strategy);
            for(auto backend:backends)for(bool relaxed:{false,true}) {
                StageSolveSession session(s);auto cuts=session.withRccCuts(allSets(s));cuts=session.withLmSrcCuts(rank1Specs(s,t),cuts);
                auto ng=relaxed?makeNgState(session.data(),1+t%2):nullptr;
                std::vector<RouteId> inherited;
                for(bool side:{true,false,true}) {
                    BranchContext ctx{7,strategy,{}};
                    if(!choices.empty()){auto a=choices[t%choices.size()];a.use=side;ctx.decisions.push_back(a);}ctx=normalizeBranches(s,ctx);
                    RootCgOptions o(backend);o.pricing.direction=PricingDirection::Bidirectional;
                    o.pricing.shareBackwardLabels=side;o.ng.enabled=relaxed;o.ng.maxAugmentationRounds=0;
                    NodeState node{ctx,inherited,ng,cuts};
                    auto r=DVRP_NodeSolver{}.solve(session,node,o);++count;
                    auto expected=fullLp(s,ctx,r.ng,cuts);
                    if(expected) {
                        check(r.status==RootCgStatus::LpConverged,r.message);close(*r.snapshot->lp.objective,*expected,"restricted full LP mismatch");
                        check(r.snapshot->bound->lowerBound<=*expected+1e-7,"restricted invalid bound");
                        inherited=r.inheritableRoutes;
                    } else check(r.status==RootCgStatus::LpInfeasible,r.message);
                    check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"restricted model leak");
                }
            }
        }
    }
    std::cout<<"restricted CG="<<count<<'\n';
}
void routeoptParity() {
    std::mt19937 rng(20261208);
    for(int t=0;t<20;++t) {
        const auto s=t?randomStage(rng,t):sample();
        const auto all=enumerateStage(s);const auto oracle=solveFullMip(all);
        for(auto backend:backends)for(bool single:{false,true}) {
            BpOptions o(BranchStrategy::StartDirectedArc,backend);
            o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
            o.nodeCg.pricing.frontierJoins=o.nodeCg.pricing.routeoptSupply=true;
            o.nodeCg.pricing.bidirectionalHeuristics=true;
            o.nodeCg.useHeuristicPricing=o.nodeCg.routeoptSchedule=o.nodeCg.softBox=true;
            o.nodeCg.rmp.relaxCapacity=single;
            if(!single)o.nodeCg.pricing.splitResource=BidirectionalSplitResource::Capacity;
            o.nodeCg.routeoptColumnLifecycle=true;
            o.nodeCg.pricing.maxNegativeRoutesPerStart=30;
            o.nodeCg.lightTimeLimitSeconds=o.nodeCg.heavyTimeLimitSeconds=1e30;
            o.nodeCg.lightMaxLabels=o.nodeCg.heavyMaxLabels=o.nodeCg.pricing.maxLabels;
            const auto result=DVRP_BpController{}.solve(s,o);
            if(oracle.solution.status==SolveStatus::Infeasible)check(result.status==BpStatus::Infeasible,result.message);
            else {
                check(result.status==BpStatus::Optimal && result.incumbent && result.upperBound,result.message);
                close(*result.upperBound,*oracle.routeCost,"single-resource final IP differs from complete physical MIP");
                for(const auto& route:result.incumbent->routes)
                    check(std::any_of(all.routes().begin(),all.routes().end(),[&](const auto& r){return r.route.startKey==route.startKey&&r.route.customerSequence==route.customerSequence;}),"relaxed route dispatched");
            }
            check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"parity model leak");
        }
    }
    auto s=sample();RmpOptions options;options.relaxCapacity=true;
    DVRP_RmpController rmp(s,options);rmp.addInitialRoutes();auto phaseOne=rmp.solveLp();
    check(phaseOne.status==RmpLpStatus::OptimalRmp && phaseOne.artificialSum && *phaseOne.artificialSum<1e-6,phaseOne.message);
    rmp.enterCostPhase();auto raw=rmp.solveLp();check(raw.status==RmpLpStatus::OptimalRmp,raw.message);
    const double expected=*raw.objective;rmp.setSoftBox(*raw.duals,1,.1);
    auto boxed=rmp.solveLp();check(boxed.status==RmpLpStatus::OptimalRmp && boxed.softBoxActive,boxed.message);
    check(!captureLpIntegerWitness(s,{},boxed,rmp.columns()),"softbox accepted as an original LP integer proposal");
    check(boxed.maxSoftBoxValue<1e-6 && captureLpIntegerWitness(s,{},boxed,rmp.columns(),true),
          "unused perturbations blocked independently checked integer routes");
    auto used=boxed;used.maxSoftBoxValue=used.softBoxMass=.01;
    check(!captureLpIntegerWitness(s,{},used,rmp.columns(),true),"positive perturbation accepted");
    rmp.shrinkSoftBox();
    const auto small=rmp.solveLp(30.,RmpLpMethod::Primal);
    check(small.status==RmpLpStatus::OptimalRmp && small.softBoxActive,small.message);
    check(small.maxSoftBoxValue<=.01+1e-6 && small.softBoxMass>=small.maxSoftBoxValue,
          "shrink must only reduce the radius");
    rmp.clearSoftBox();auto restored=rmp.solveLp();
    check(restored.status==RmpLpStatus::OptimalRmp&&!restored.softBoxActive,restored.message);
    close(*restored.objective,expected,"clearing softbox changed original RMP");
    const auto model=rmp.inspectModel();
    check(std::count_if(model.rows.begin(),model.rows.end(),[](const auto& row){return row.kind==RmpRowKind::ExternalCapacity;})==s.externalStarts.size(),"missing start-specific remaining-capacity rows");
}
void audit(const StageProblem& s,const BpResult& r,const MipReferenceResult& expected,const EnumeratedStage* supplied=nullptr) {
    ++solves;
    check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
    check(r.solverResources.environmentsCreated==r.solverResources.environmentsDestroyed,"environment leak");
    if(expected.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(expected.solution.status==SolveStatus::Optimal,"independent MIP incomplete");
    check(r.status==BpStatus::Optimal,r.message);check(r.incumbent&&r.lowerBound&&r.upperBound,"missing integer certificate");
    close(*r.upperBound,*expected.routeCost);check(*r.lowerBound<=*expected.routeCost+1e-7,"invalid bound");
    std::optional<EnumeratedStage> temporary;if(!supplied){temporary=enumerateStage(s);supplied=&*temporary;}
    const auto& all=*supplied;std::map<int,int> covered,external;double cost=0;
    for(const auto& route:r.incumbent->routes) {
        auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& a){return a.route.startKey==route.startKey&&a.route.customerSequence==route.customerSequence;});
        check(it!=all.routes().end(),"integer witness not in independent feasible universe");cost+=it->cost;
        for(int id:route.customerSequence)++covered[id];if(route.startKey)++external[route.startKey];
    }
    for(const auto& c:s.customers)check(covered[c.id]==1,"coverage");
    for(const auto& k:s.externalStarts)check(external[k.startKey]==1,"external selection");close(cost,*expected.routeCost);
    backward+=r.pricingStatistics.backwardLabels;joins+=r.pricingStatistics.joinChecks;
    for(const auto& node:r.nodes)for(const auto& iteration:node.iterations)if(iteration.pricingStatus)
        check(iteration.pricingDirection==(iteration.pricingLevel==PricingLevel::Exact?r.direction:PricingDirection::Forward),"CG direction mismatch");
}
void matrix(const StageProblem& s,int trial,bool allDirections) {
    const auto all=enumerateStage(s);const auto oracle=solveFullMip(all);
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})for(auto cuts:{CutMode::Off,CutMode::Both})for(bool share:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1+trial%2;
        o.nodeCg.cuts.mode=cuts;o.nodeCg.cuts.scope=trial%2?CutScope::RootOnly:CutScope::EveryNode;
        o.nodeCg.pricing.shareBackwardLabels=share;o.nodeCg.pricing.meetingFraction=double(trial%5)/4;
        o.inheritParentRoutes=trial%2;o.nodeCg.pricing.cacheBucketGraph=trial%3;
        for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}) {
            if(direction==PricingDirection::Forward&&!allDirections)continue;
            o.nodeCg.pricing.direction=direction;
            const auto r=DVRP_BpController{}.solve(s,o);
            try{audit(s,r,oracle,&all);check(r.direction==direction,"BP actual direction");}
            catch(const std::exception& e){save(s,trial,e.what(),20261127);throw;}
        }
    }
}
void random(int first=0,int last=100) {check(first>=0&&first<last&&last<=100,"invalid random range");std::mt19937 rng(20261127);for(int t=0;t<100;++t){auto s=randomStage(rng,t);if(t>=first&&t<last)matrix(s,t,true);}check(backward&&joins,"random BP never used bidirectional kernel");}
void fixtures() {
    auto s=fractional();matrix(s,0,true);
    for(auto backend:backends) {
        RootCgOptions o(backend);o.pricing.direction=PricingDirection::Bidirectional;
        auto root=DVRP_RootCgController{}.solve(s,o);check(root.status==RootCgStatus::LpConverged,root.message);close(*root.snapshot->lp.objective,30);
        close(*solveFullMip(enumerateStage(s)).routeCost,40);
    }
    s=sample();matrix(s,1,true);s.customers.clear();matrix(s,2,true);s.externalStarts.clear();matrix(s,3,true);
    s=sample();s.customers.front().dueDate=0;matrix(s,4,true);
}
void dynamic() {
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})for(auto mode:{CutMode::Off,CutMode::Both})for(bool share:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.shareBackwardLabels=share;
        o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=mode;o.nodeCg.cuts.scope=CutScope::EveryNode;
        auto run=SimulationDetail::runWithSolver(DynamicController(input,100),o,[&](const StageProblem& s,const BpOptions& options){
            auto r=DVRP_BpController{}.solve(s,options);audit(s,r,solveFullMip(enumerateStage(s)));++stages;return r;});
        check(run.status==SimulationStatus::Completed&&run.stages.size()==3,run.message);
        auditDynamic(input,100,run);close(run.finalState.cumulativeActualDistance,28);
    }
}
void limits() {
    auto s=fractional();const auto oracle=solveFullMip(enumerateStage(s));
    for(auto backend:backends) {
        BpOptions base(BranchStrategy::StartDirectedArc,backend);base.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        base.nodeCg.useHeuristicPricing=false;
        for(int kind=0;kind<7;++kind) {
            auto o=base;
            if(kind==0)o.timeLimitSeconds=0;
            if(kind==1)o.nodeCg.maxIterations=0;
            if(kind==2)o.nodeCg.pricing.maxLabels=1;
            if(kind==3)o.maxNodes=0;
            if(kind==4)o.maxCatalogRoutes=0;
            if(kind==5)o.nodeCg.pricing.timeLimitSeconds=0;
            if(kind==6){o.nodeCg.pricing.backend=PricingBackend::BucketGraph;o.nodeCg.pricing.maxGraphNodes=0;}
            auto r=DVRP_BpController{}.solve(s,o);check(r.status!=BpStatus::Optimal&&r.status!=BpStatus::Infeasible,"incomplete claimed proof");
            if(r.lowerBound)check(*r.lowerBound<=*oracle.routeCost+1e-7,"invalid interrupted lower bound");
            if(r.incumbent)check(r.upperBound&&*r.upperBound>=*oracle.routeCost-1e-7,"invalid interrupted upper bound");
            audit(s,DVRP_BpController{}.solve(s,base),oracle);
        }
        base.strategy=BranchStrategy::RyanFoster;check(DVRP_BpController{}.solve(s,base).status==BpStatus::Error,"RF bidirectional silently accepted");
        base.nodeCg.pricing.direction=PricingDirection::Forward;audit(s,DVRP_BpController{}.solve(s,base),oracle);
    }
}
void capacityAxis() {
    // Deliberately small, nonrandom integration cases: this supplements the
    // fixed-dual matrix instead of duplicating another broad random campaign.
    const std::vector<StageProblem> cases{fractional(),sample()};std::size_t lpChecks=0,bpChecks=0,capacityCalls=0;
    for(std::size_t instance=0;instance<cases.size();++instance) {
        const auto& stage=cases[instance];const auto all=enumerateStage(stage);const auto integer=solveFullMip(all);
        for(auto backend:backends)for(bool relaxed:{false,true}) {
            StageSolveSession session(stage);std::shared_ptr<const CutState> cuts;
            if(instance){cuts=session.withRccCuts(allSets(stage));cuts=session.withLmSrcCuts(rank1Specs(stage),cuts);}
            auto ng=relaxed?makeNgState(session.data(),1):nullptr;
            BranchContext context{31,BranchStrategy::StartDirectedArc,{}};
            const auto expected=fullLp(stage,context,ng,cuts);check(expected.has_value(),"integration full LP unexpectedly infeasible");
            for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
                RootCgOptions o(backend);o.pricing.direction=PricingDirection::Bidirectional;
                o.pricing.splitResource=split;o.pricing.bidirectionalBucketBounds=true;o.ng.enabled=relaxed;o.ng.maxAugmentationRounds=0;
                auto r=DVRP_NodeSolver{}.solve(session,{context,{},ng,cuts},o);
                check(r.status==RootCgStatus::LpConverged&&r.snapshot&&r.snapshot->bound,r.message);
                close(*r.snapshot->lp.objective,*expected,"Time/Capacity versus independent full LP");
                check(r.snapshot->bound->lowerBound<=*expected+1e-7,"capacity LP invalid lower bound");++lpChecks;
                check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"capacity LP model leak");
            }
            for(auto strategy:{BranchStrategy::StartDirectedArc,BranchStrategy::AggregatedUndirectedEdge})for(auto mode:{CutMode::Off,CutMode::Both})
            for(auto split:{BidirectionalSplitResource::Capacity,BidirectionalSplitResource::Time}) {
                BpOptions o(strategy,backend);o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.splitResource=split;
                o.nodeCg.pricing.bidirectionalBucketBounds=true;o.nodeCg.ng.enabled=relaxed;o.nodeCg.ng.initialSize=1;
                o.nodeCg.cuts.mode=mode;o.nodeCg.cuts.scope=CutScope::EveryNode;
                o.nodeCg.cuts.rootSchedule.enabled=mode==CutMode::Both; // P1 schedule + P3 axis/bounds integration.
                auto r=DVRP_BpController{}.solve(stage,o);audit(stage,r,integer,&all);++bpChecks;
                capacityCalls+=r.pricingStatistics.capacitySplitStarts;
                if(split==BidirectionalSplitResource::Time)check(!r.pricingStatistics.capacitySplitStarts,"Time BP used capacity axis");
            }
        }
    }
    check(capacityCalls>0,"end-to-end BP never used capacity split");
    std::cout<<"capacity_full_lp_checks="<<lpChecks<<" capacity_bp_checks="<<bpChecks<<" capacity_start_calls="<<capacityCalls<<'\n';
}
void capacityDynamic(bool restart=false) {
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    std::size_t completed=0,stopped=0,externalStages=0;
    for(auto backend:backends)for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
        BpOptions o(BranchStrategy::StartDirectedArc,backend);o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        o.nodeCg.pricing.splitResource=split;o.nodeCg.pricing.bidirectionalBucketBounds=true;
        o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;
        o.nodeCg.cuts.rootSchedule.enabled=true; // Include P1 when checking P3 dynamic execution/stopping.
        o.nodeCg.earlySupply.restartAfterExact=restart;
        if(restart){o.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel=1;
            o.nodeCg.lightMaxLabels=o.nodeCg.heavyMaxLabels=8;o.nodeCg.lightTimeLimitSeconds=o.nodeCg.heavyTimeLimitSeconds=30;
            o.nodeCg.pricing.maxNegativeRoutesPerStart=1;}
        auto run=SimulationDetail::runWithSolver(DynamicController(input,100),o,[&](const StageProblem& stage,const BpOptions& options) {
            auto result=DVRP_BpController{}.solve(stage,options);audit(stage,result,solveFullMip(enumerateStage(stage)));
            ++stages;externalStages+=!stage.externalStarts.empty();return result;});
        check(run.status==SimulationStatus::Completed&&run.stages.size()==3,run.message);
        auditDynamic(input,100,run);close(run.finalState.cumulativeActualDistance,28);++completed;
        if(split!=BidirectionalSplitResource::Capacity)continue;
        for(bool keep:{false,true}) {
            std::size_t calls=0;
            auto failure=SimulationDetail::runWithSolver(DynamicController(input,100),o,[&](const StageProblem& stage,const BpOptions& options) {
                auto result=DVRP_BpController{}.solve(stage,options);audit(stage,result,solveFullMip(enumerateStage(stage)));
                if(++calls==2) {
                    // Deterministic hard-timeout status after independently
                    // verified work; not a claim of a real CPLEX timeout.
                    result.status=BpStatus::TimeLimit;
                    if(!keep){result.incumbent.reset();result.upperBound.reset();result.totalUpperBound.reset();result.absoluteGap.reset();result.relativeGap.reset();}
                }
                return result;
            });
            check(calls==2&&failure.status==SimulationStatus::StoppedTimeLimit&&failure.stoppedBp,"capacity dynamic did not stop at failed second stage");
            check(failure.stoppedBp->incumbent.has_value()==keep,"timeout witness retention changed");
            check(failure.stages.size()==2&&failure.stages[0].executed&&!failure.stages[1].executed,"failed stage was partially executed");
            close(failure.finalState.currentTime,5);close(failure.finalState.cumulativeActualDistance,5);
            check(failure.finalState.vehicles.size()==1&&failure.finalState.servedCustomerIds.empty(),"failed stage altered executed vehicle history");++stopped;
        }
    }
    check(externalStages>0,"dynamic capacity integration had no external starts");
    std::cout<<"capacity_dynamic_completed="<<completed<<" stopped_second_stage="<<stopped<<" restart_option="<<restart<<'\n';
}
StageProblem visitStage(int kind) {
    // Same IDs (including customer 3/start 3), different resources. Kind 0
    // certifies by capacity only, 1 by service time only, and 2 by neither.
    auto s=sample();s.stageId=91;s.customers={
        {3,{1,0},1,0,90,0},{5,{2,0},1,0,90,0},
        {8,{0,1},1,0,90,0},{13,{0,2},1,0,90,0}};
    s.originStart.remainingCapacity=3;
    s.externalStarts={{3,StartKind::External,99,{1,0},1,3},
                      {42,StartKind::External,98,{0,1},2,2}};
    if(kind) {
        s.originStart.remainingCapacity=100;s.returnDepot.deadline=45;
        s.externalStarts[0].remainingCapacity=100;s.externalStarts[1].remainingCapacity=50;
        for(auto& c:s.customers){c.dueDate=35;c.serviceTime=kind==1?10:0;c.demand=kind==2?0:1;}
    }
    return s;
}
void auditVisitStatistics(const BpResult& result) {
    // Independently sum the detailed CG records: do not reuse the production
    // accumulator, whose missing field would otherwise also fool this check.
    auto counters=[](const PricingStatistics& s) {
        return std::array<std::size_t,5>{s.certifiedVisitStarts,s.certifiedVisitBackwardGroups,
            s.visitComparisonsSkipped,s.forwardReverseVisitDominations,s.backwardReverseVisitDominations};
    };
    std::array<std::size_t,5> expected{};
    for(const auto& node:result.nodes)for(const auto& iteration:node.iterations)if(iteration.pricingStatistics) {
        const auto values=counters(*iteration.pricingStatistics);
        for(std::size_t i=0;i<expected.size();++i)expected[i]+=values[i];
    }
    check(counters(result.pricingStatistics)==expected,"visit statistics lost between CG iterations and BP summary");
}
std::vector<RouteOpt::Cuts::LmSrcSpec> visitCuts(const StageProblem& s,bool arcMemory) {
    auto specs=rank1Specs(s);
    if(arcMemory)for(auto& spec:specs) {
        spec.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;spec.memory.clear();
        for(std::size_t a=0;a<s.customers.size();++a)for(std::size_t b=a+1;b<s.customers.size();++b)
            if(a+b!=3)spec.arcMemory.emplace_back(s.customers[a].id,s.customers[b].id);
    }
    return specs;
}
void visitDominance() {
    check(!PricingOptions{}.resourceCertifiedVisitDominance,"visit certificate silently enabled by default");
    std::size_t lpChecks=0,bpChecks=0,inherited=0,certStarts[3]{},certGroups[3]{},skipped=0,reverse=0,arcRows=0;
    auto observe=[&](const PricingStatistics& stats,bool enabled,int kind) {
        if(!enabled||kind==2)check(!stats.certifiedVisitStarts&&!stats.certifiedVisitBackwardGroups
            &&!stats.visitComparisonsSkipped&&!stats.forwardReverseVisitDominations&&!stats.backwardReverseVisitDominations,
            "disabled/unprovable visit dominance published a certificate or skipped comparison");
        if(enabled){certStarts[kind]+=stats.certifiedVisitStarts;certGroups[kind]+=stats.certifiedVisitBackwardGroups;}
        skipped+=stats.visitComparisonsSkipped;reverse+=stats.forwardReverseVisitDominations+stats.backwardReverseVisitDominations;
    };
    for(int kind=0;kind<3;++kind) {
        const auto s=visitStage(kind);const auto all=enumerateStage(s);const auto integer=solveFullMip(all);
        int strategyIndex=0;
        for(auto strategy:strategies) {
            for(auto backend:backends)for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
                const bool arcMemory=(kind+strategyIndex+int(split))%2;
                const bool share=(kind+strategyIndex)%2;
                for(bool enabled:{false,true}) {
                    StageSolveSession session(s);auto cuts=session.withRccCuts(allSets(s));
                    cuts=session.withLmSrcCuts(visitCuts(s,arcMemory),cuts);
                    for(const auto& cut:cuts->definitions)if(cut.family==RouteOpt::Cuts::CutFamily::LmSrc) {
                        check(cut.memoryMode==(arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node),
                              "visit LP used the wrong cut memory mode");arcRows+=arcMemory;
                    }
                    auto ng=makeNgState(session.data(),1);BranchContext context{91,strategy,{}};
                    RootCgOptions o(backend);o.pricing.direction=PricingDirection::Bidirectional;o.pricing.splitResource=split;
                    o.pricing.shareBackwardLabels=share;o.pricing.bidirectionalBucketBounds=true;
                    o.pricing.resourceCertifiedVisitDominance=enabled;o.pricing.maxNegativeRoutesPerStart=4;
                    o.ng.enabled=true;o.ng.maxAugmentationRounds=0;
                    auto checkLp=[&](const RootCgResult& r) {
                        const auto expected=fullLp(s,r.context,r.ng,r.cuts);++lpChecks;
                        if(expected){check(r.status==RootCgStatus::LpConverged&&r.snapshot&&r.snapshot->bound,r.message);
                            close(*r.snapshot->lp.objective,*expected,"certified visit versus independent bounded-walk LP");
                            check(r.snapshot->bound->lowerBound<=*expected+1e-7,"certified visit LP invalid lower bound");}
                        else check(r.status==RootCgStatus::LpInfeasible,r.message);
                        for(const auto& iteration:r.iterations)if(iteration.pricingStatistics)observe(*iteration.pricingStatistics,enabled,kind);
                        inherited+=r.inheritedColumns;
                        check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"visit LP model leak");
                    };
                    auto parent=DVRP_NodeSolver{}.solve(session,{context,{},ng,cuts},o);checkLp(parent);
                    check(parent.status==RootCgStatus::LpConverged,"unrestricted visit fixture infeasible");
                    // Both siblings inherit only real parent route IDs. The
                    // independent LP includes the appropriate explicit ng row.
                    for(bool side:{false,true}) {
                        auto child=context;child.nodeId=92+side;
                        child.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},side});
                        child=normalizeBranches(s,child);
                        auto r=DVRP_NodeSolver{}.solve(session,{child,parent.inheritableRoutes,parent.ng,parent.cuts},o);checkLp(r);
                    }
                    BpOptions bp(strategy,backend);bp.nodeCg=o;bp.nodeCg.cuts.mode=CutMode::Both;
                    bp.nodeCg.cuts.scope=CutScope::EveryNode;bp.nodeCg.cuts.lm.memoryMode=
                        arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
                    bp.inheritParentRoutes=(kind+strategyIndex+int(backend))%2;
                    const auto result=DVRP_BpController{}.solve(s,bp);audit(s,result,integer,&all);auditVisitStatistics(result);++bpChecks;
                    observe(result.pricingStatistics,enabled,kind);
                }
            }
            ++strategyIndex;
        }
    }
    // A fractional root without automatic cuts forces the tree to exercise
    // the inheritParentRoutes switch; a root-integral fixture cannot prove it.
    auto s=visitStage(0);s.externalStarts.clear();for(auto& c:s.customers)c.location={10,0};
    const auto all=enumerateStage(s);const auto integer=solveFullMip(all);close(*integer.routeCost,40);
    std::size_t inheritedBp=0,splitNodes=0;
    for(auto strategy:strategies)for(auto backend:backends)for(bool inherit:{false,true})for(bool enabled:{false,true}) {
        BpOptions o(strategy,backend);o.inheritParentRoutes=inherit;o.nodeCg.useHeuristicPricing=false;
        o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.resourceCertifiedVisitDominance=enabled;
        o.nodeCg.pricing.bidirectionalBucketBounds=true;o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
        auto r=DVRP_BpController{}.solve(s,o);audit(s,r,integer,&all);auditVisitStatistics(r);++bpChecks;
        observe(r.pricingStatistics,enabled,0);splitNodes+=r.nodesSplit;
        if(inherit)inheritedBp+=r.inheritedColumns;else check(!r.inheritedColumns,"disabled parent inheritance used routes");
    }
    check(certStarts[0]&&certGroups[0]&&certStarts[1]&&certGroups[1],"capacity/time certificate never reached CG/BP");
    check(inherited&&inheritedBp&&splitNodes&&arcRows,"visit integration missed inheritance, branching or Arc rows");
    check(skipped,"certified visit integration never skipped a comparison");
    std::cout<<"visit_full_lp_checks="<<lpChecks<<" visit_bp_checks="<<bpChecks
        <<" capacity_start_certificates="<<certStarts[0]<<" time_start_certificates="<<certStarts[1]
        <<" certified_groups="<<certGroups[0]+certGroups[1]<<" skipped_comparisons="<<skipped
        <<" reverse_visit_dominations="<<reverse<<" inherited_lp_columns="<<inherited
        <<" inherited_bp_columns="<<inheritedBp<<'\n';
}
void visitDynamic() {
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
        {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    // Same three-event distance-28 case, but Q=30 makes the late external
    // start's remaining capacity certify the two-customer continuation.
    constexpr double capacity=30;std::size_t completed=0,stopped=0,externalStages=0,certified=0;
    for(auto strategy:strategies)for(auto backend:backends)
    for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity})for(bool enabled:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=false;
        o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.splitResource=split;
        o.nodeCg.pricing.shareBackwardLabels=split==BidirectionalSplitResource::Time;
        o.nodeCg.pricing.bidirectionalBucketBounds=true;o.nodeCg.pricing.resourceCertifiedVisitDominance=enabled;
        o.inheritParentRoutes=backend==PricingBackend::BucketGraph;
        o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;
        o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.cuts.rootSchedule.enabled=true;
        o.nodeCg.cuts.lm.memoryMode=split==BidirectionalSplitResource::Capacity?
            RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
        auto solve=[&](const StageProblem& stage,const BpOptions& options) {
            auto r=DVRP_BpController{}.solve(stage,options);audit(stage,r,solveFullMip(enumerateStage(stage)));
            auditVisitStatistics(r);
            if(!enabled)check(!r.pricingStatistics.certifiedVisitStarts&&!r.pricingStatistics.certifiedVisitBackwardGroups,
                              "disabled dynamic visit option used a certificate");
            if(enabled&&stage.currentTime==15) {
                // With two demand-10, zero-service customers, origin R=30
                // cannot certify the strict 3*10>R inequality; external R=20
                // can. Count only this real continuation stage, not an origin.
                check(stage.customers.size()==2&&stage.externalStarts.size()==1,"late visit fixture changed");
                close(stage.originStart.remainingCapacity,30);close(stage.externalStarts.front().remainingCapacity,20);
                for(const auto& c:stage.customers){close(c.demand,10);close(c.serviceTime,0);}
                check(r.pricingStatistics.certifiedVisitStarts>0,"late external continuation was not certified");
                certified+=r.pricingStatistics.certifiedVisitStarts;
            }
            externalStages+=!stage.externalStarts.empty();++stages;return r;
        };
        auto run=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,solve);
        check(run.status==SimulationStatus::Completed&&run.stages.size()==3,run.message);
        auditDynamic(input,capacity,run);close(run.finalState.cumulativeActualDistance,28);++completed;
        if(split!=BidirectionalSplitResource::Capacity)continue;
        for(bool keep:{false,true}) {
            std::size_t calls=0;
            auto failure=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,
                [&](const StageProblem& stage,const BpOptions& options) {
                    auto r=solve(stage,options);
                    if(++calls==2){r.status=BpStatus::TimeLimit;if(!keep){r.incumbent.reset();r.upperBound.reset();
                        r.totalUpperBound.reset();r.absoluteGap.reset();r.relativeGap.reset();}}
                    return r;
                });
            check(calls==2&&failure.status==SimulationStatus::StoppedTimeLimit&&failure.stoppedBp,"visit dynamic did not stop");
            check(failure.stoppedBp->incumbent.has_value()==keep,"visit timeout witness policy changed");
            check(failure.stages.size()==2&&failure.stages[0].executed&&!failure.stages[1].executed,"failed visit stage executed");
            close(failure.finalState.currentTime,5);close(failure.finalState.cumulativeActualDistance,5);
            check(failure.finalState.vehicles.size()==1&&failure.finalState.servedCustomerIds.empty(),"visit failure changed history");
            ++stopped;
        }
    }
    check(certified&&externalStages,"dynamic visit case never certified an external continuation");
    std::cout<<"visit_dynamic_completed="<<completed<<" stopped_second_stage="<<stopped
        <<" certified_starts="<<certified<<" external_stages="<<externalStages<<'\n';
}
void auditExactBatch(const StageProblem& stage,const std::vector<RootCgIteration>& iterations,
                     std::size_t exactCap,std::size_t heuristicCap,bool requireBothPhases=false) {
    bool feasibility=false,cost=false;
    for(const auto& iteration:iterations)if(iteration.pricingStatus) {
        const bool exact=iteration.pricingLevel==PricingLevel::Exact;
        check(iteration.pricingBatchSize==(exact?exactCap:heuristicCap),"CG supplied the wrong level-specific batch cap");
        if(!exact) {
            check(iteration.minimumReducedCosts.empty()&&!iteration.bound,"heuristic batch published exact proof");
            continue;
        }
        if(*iteration.pricingStatus==PricingStatus::Complete) {
            check(iteration.minimumReducedCosts.size()==stage.externalStarts.size()+1,"large exact batch omitted a start minimum");
            feasibility|=iteration.phase==RmpPhase::Feasibility;
            cost|=iteration.phase==RmpPhase::Cost;
        } else check(iteration.minimumReducedCosts.empty()&&!iteration.bound,"interrupted exact batch published a partial certificate");
    }
    if(requireBothPhases)check(feasibility&&cost,"batch fixture did not actually price both Phase-I and Phase-II");
}
void exactBatch() {
    // Four customers and two resource-distinct external starts keep the full
    // independent walk/elementary universes small. 1000 is the supply CAP,
    // not an assertion that this fixture contains 1000 distinct negative routes.
    const auto stage=visitStage(0);const auto all=enumerateStage(stage);const auto integer=solveFullMip(all);
    std::size_t lpChecks=0,bpChecks=0,phaseOneCalls=0,arcRows=0,stopped=0;
    for(auto strategy:strategies)for(auto backend:backends)for(bool arcMemory:{false,true}) {
        std::optional<double> previousLp;
        for(std::size_t cap:{std::size_t{16},std::size_t{1000}}) {
            StageSolveSession session(stage);auto cuts=session.withRccCuts(allSets(stage));
            cuts=session.withLmSrcCuts(visitCuts(stage,arcMemory),cuts);
            for(const auto& cut:cuts->definitions)if(cut.family==RouteOpt::Cuts::CutFamily::LmSrc) {
                check(cut.memoryMode==(arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node),
                      "batch fixture used the wrong lm memory mode");arcRows+=arcMemory;
            }
            auto ng=makeNgState(session.data(),1);BranchContext context{111,strategy,{}};
            context.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},arcMemory});
            context=normalizeBranches(stage,context);
            RootCgOptions o(backend);o.addInitialRoutes=false;o.useHeuristicPricing=false;
            o.pricing.direction=PricingDirection::Bidirectional;o.pricing.bidirectionalBucketBounds=true;
            o.pricing.splitResource=arcMemory?BidirectionalSplitResource::Capacity:BidirectionalSplitResource::Time;
            o.pricing.shareBackwardLabels=arcMemory;o.pricing.maxNegativeRoutesPerStart=3;
            o.exactMaxNegativeRoutesPerStart=cap;o.ng.enabled=true;o.ng.maxAugmentationRounds=0;
            auto r=DVRP_NodeSolver{}.solve(session,{context,{},ng,cuts},o);
            const auto expected=fullLp(stage,context,r.ng,r.cuts);
            check(expected&&r.status==RootCgStatus::LpConverged&&r.snapshot&&r.snapshot->bound,r.message);
            close(*r.snapshot->lp.objective,*expected,"exact batch differs from independent restricted full LP");
            check(r.snapshot->bound->lowerBound<=*expected+1e-7,"large exact batch produced invalid bound");
            if(previousLp)close(*r.snapshot->lp.objective,*previousLp,"16/1000 complete LP values differ");
            previousLp=r.snapshot->lp.objective;auditExactBatch(stage,r.iterations,cap,3,true);
            for(const auto& iteration:r.iterations)phaseOneCalls+=iteration.pricingStatus&&iteration.phase==RmpPhase::Feasibility;
            check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"batch node model leak");++lpChecks;

            BpOptions bp(strategy,backend);bp.nodeCg=o;bp.nodeCg.cuts.mode=CutMode::Both;
            bp.nodeCg.cuts.scope=CutScope::EveryNode;bp.nodeCg.cuts.rootSchedule.enabled=true;
            bp.nodeCg.cuts.lm.memoryMode=arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
            const auto result=DVRP_BpController{}.solve(stage,bp);audit(stage,result,integer,&all);++bpChecks;
            for(const auto& node:result.nodes)auditExactBatch(stage,node.iterations,cap,3);
        }
    }
    // A larger candidate cap never softens the original hard time, label or
    // graph limits, and failure does not poison a subsequent independent solve.
    for(auto backend:backends) {
        RootCgOptions base(backend);base.addInitialRoutes=false;base.pricing.direction=PricingDirection::Bidirectional;
        base.exactMaxNegativeRoutesPerStart=1000;base.pricing.maxNegativeRoutesPerStart=3;
        for(int kind=0;kind<3;++kind) {
            if(kind==2&&backend==PricingBackend::PlainLabeling)continue;
            auto options=base;
            if(kind==0)options.pricing.timeLimitSeconds=0;
            if(kind==1)options.pricing.maxLabels=1;
            if(kind==2)options.pricing.maxGraphNodes=0;
            const auto r=DVRP_RootCgController{}.solve(stage,options);
            check(r.status==(kind==0?RootCgStatus::TimeLimit:RootCgStatus::ResourceLimit),"batch cap bypassed a hard pricing limit");
            auditExactBatch(stage,r.iterations,1000,3);++stopped;
            const auto retry=DVRP_RootCgController{}.solve(stage,base);
            const auto expected=fullLp(stage,{},nullptr,nullptr);
            check(expected&&retry.status==RootCgStatus::LpConverged&&retry.snapshot&&retry.snapshot->bound,retry.message);
            close(*retry.snapshot->lp.objective,*expected,"post-limit batch retry disagrees with full LP");
            auditExactBatch(stage,retry.iterations,1000,3,true);
        }
    }
    check(phaseOneCalls&&arcRows,"batch integration omitted Phase-I or Arc-memory rows");
    std::cout<<"exact_batch_full_lp_checks="<<lpChecks<<" exact_batch_bp_checks="<<bpChecks
        <<" phase_one_pricing_calls="<<phaseOneCalls<<" hard_stops_and_retries="<<stopped<<'\n';
}
void exactBatchDynamic() {
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
        {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    constexpr double capacity=30;std::size_t completed=0,stopped=0,externalStages=0;
    for(auto strategy:strategies)for(auto backend:backends)for(bool arcMemory:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.addInitialRoutes=false;o.nodeCg.useHeuristicPricing=false;
        o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.pricing.bidirectionalBucketBounds=true;
        o.nodeCg.pricing.splitResource=arcMemory?BidirectionalSplitResource::Capacity:BidirectionalSplitResource::Time;
        o.nodeCg.pricing.shareBackwardLabels=arcMemory;o.nodeCg.pricing.maxNegativeRoutesPerStart=3;
        o.nodeCg.exactMaxNegativeRoutesPerStart=1000;o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
        o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.cuts.rootSchedule.enabled=true;
        o.nodeCg.cuts.lm.memoryMode=arcMemory?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
        auto solve=[&](const StageProblem& stage,const BpOptions& options) {
            auto r=DVRP_BpController{}.solve(stage,options);audit(stage,r,solveFullMip(enumerateStage(stage)));
            for(const auto& node:r.nodes)auditExactBatch(stage,node.iterations,1000,3);
            externalStages+=!stage.externalStarts.empty();++stages;return r;
        };
        const auto run=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,solve);
        check(run.status==SimulationStatus::Completed&&run.stages.size()==3,run.message);
        auditDynamic(input,capacity,run);close(run.finalState.cumulativeActualDistance,28);++completed;
        for(bool keep:{false,true}) {
            std::size_t calls=0;
            const auto failure=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,
                [&](const StageProblem& stage,const BpOptions& options) {
                    auto r=solve(stage,options);
                    if(++calls==2) {
                        // Deterministic post-solve hard-stop injection tests
                        // dispatch policy; it is NOT a real solver timeout.
                        r.status=BpStatus::TimeLimit;
                        if(!keep){r.incumbent.reset();r.upperBound.reset();r.totalUpperBound.reset();r.absoluteGap.reset();r.relativeGap.reset();}
                    }
                    return r;
                });
            check(calls==2&&failure.status==SimulationStatus::StoppedTimeLimit&&failure.stoppedBp,"large exact batch failed to stop the dynamic loop");
            check(failure.stoppedBp->incumbent.has_value()==keep,"large-batch timeout witness policy changed");
            check(failure.stages.size()==2&&failure.stages[0].executed&&!failure.stages[1].executed,"large-batch failed stage was dispatched");
            close(failure.finalState.currentTime,5);close(failure.finalState.cumulativeActualDistance,5);
            check(failure.finalState.vehicles.size()==1&&failure.finalState.servedCustomerIds.empty(),"large-batch failure altered execution history");++stopped;
        }
    }
    check(externalStages>0,"large-batch dynamic test had no external starts");
    std::cout<<"exact_batch_dynamic_completed="<<completed<<" stopped_second_stage="<<stopped
        <<" external_stage_solves="<<externalStages<<'\n';
}
// Real disclosed customers, no complete-route enumeration at this scale.
// Both stage plans and event-by-event distance are independently replayed.
int realDynamic(int argc,char** argv) {
    check(argc==5,"dynamic-real file prefix stage-seconds");std::ifstream file(argv[2]);check(bool(file),"missing real input");
    const auto n=std::stoul(argv[3]);double cap=0;std::vector<std::vector<double>> input;std::string line;
    while(std::getline(file,line)){std::istringstream row(line);std::vector<double> values;double x;while(row>>x)values.push_back(x);
        if(values.size()==2)cap=values[1];if(values.size()==8&&values[0]<=n)input.push_back(values);}
    check(input.size()==n+1&&cap>0,"invalid dynamic prefix");
    std::cout<<std::unitbuf<<std::setprecision(17);
    for(auto backend:backends)for(int mode=0;mode<3;++mode) {
        BpOptions o(BranchStrategy::StartDirectedArc,backend);const double seconds=std::stod(argv[4]);
        o.timeLimitSeconds=o.nodeCg.timeLimitSeconds=o.nodeCg.rmp.timeLimitSeconds=o.nodeCg.pricing.timeLimitSeconds=seconds;
        o.nodeCg.pricing.direction=mode?PricingDirection::Bidirectional:PricingDirection::Forward;o.nodeCg.pricing.shareBackwardLabels=mode!=2;
        o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=8;o.nodeCg.cuts.mode=CutMode::Both;
        auto r=DVRP_SimulationController{}.run(DynamicController(input,cap),o,&std::cout);
        bool audited=false;if(r.status==SimulationStatus::Completed){auditDynamic(input,cap,r);audited=true;}
        check(r.status==SimulationStatus::Completed||r.status==SimulationStatus::StoppedTimeLimit,"real dynamic failed: "+r.message);
        std::cout<<"DYNAMIC_AUDIT backend="<<int(backend)<<" mode="<<mode<<" status="<<simulationStatusName(r.status)
            <<" stages="<<r.stages.size()<<" seconds="<<r.seconds<<" actual="<<r.finalState.cumulativeActualDistance<<" verified="<<audited<<'\n';
    }
    return 0;
}
}
int main(int argc,char** argv){try{if(argc>1&&std::string(argv[1])=="dynamic-real")return realDynamic(argc,argv);check(argc>=2,"case required");std::string mode=argv[1];if(mode=="random-range"){check(argc==4,"random-range first last");random(std::stoi(argv[2]),std::stoi(argv[3]));}else{check(argc==2,"case required");if(mode=="fixtures")fixtures();else if(mode=="random")random();else if(mode=="dynamic")dynamic();else if(mode=="limits")limits();else if(mode=="restricted")restricted();else if(mode=="capacity_axis")capacityAxis();else if(mode=="capacity_dynamic")capacityDynamic();else if(mode=="restart_dynamic")capacityDynamic(true);else if(mode=="visit_dominance")visitDominance();else if(mode=="visit_dynamic")visitDynamic();else if(mode=="exact_batch")exactBatch();else if(mode=="exact_batch_dynamic")exactBatchDynamic();else if(mode=="routeopt")routeoptParity();else throw std::runtime_error("unknown case");}std::cout<<mode<<" passed solves="<<solves<<" backward="<<backward<<" joins="<<joins<<" stages="<<stages<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
