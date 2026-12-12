// A08 application checks: independent full-route LP/MIP and physical dynamic replay.
// No production memory/coefficient helper is used by either oracle below.
#include "cut_test_support.hpp"
#include "cut_dynamic_audit.hpp"
#include "bp_controller.hpp"
#include "node_cg_internal.hpp"
#include "solver.hpp"
#include <iostream>
using namespace CutTest;
namespace Cuts = RouteOpt::Cuts;
namespace RouteOpt::Application::DVRP::BpDetail { void validateConverged(const StageProblem&,const RootCgResult&); }
namespace {
constexpr PricingDirection directions[]{PricingDirection::Forward,PricingDirection::Bidirectional};
std::size_t cgCalls{},bpCalls{},arcRows{},reductions{},dynamicStages{};

int independentCoefficient(const StageRoute& route,const CutState& state,const Cuts::CutDefinition& cut) {
    if(cut.family==Cuts::CutFamily::Rcc || cut.memoryMode==Cuts::LmMemoryMode::Node)
        return oracleCut(route,state,cut);
    std::map<int,int> weight;
    for(std::size_t j=0;j<cut.customers.size();++j)
        weight[state.data->stage.customers.at(cut.customers[j]-1).id]=cut.multipliers.empty()?1:cut.multipliers[j];
    std::set<std::pair<int,int>> remembered;
    for(auto [a,b]:cut.arcMemory) {
        int x=state.data->stage.customers.at(a-1).id,y=state.data->stage.customers.at(b-1).id;
        remembered.emplace(std::min(x,y),std::max(x,y));
    }
    // Whole-block sums, not production residue/advance logic.
    int previous=0,block=0,total=0;
    for(int id:route.customerSequence) {
        if(!remembered.contains({std::min(previous,id),std::max(previous,id)})) {
            total+=block/cut.denominator;block=0;
        }
        if(auto it=weight.find(id);it!=weight.end())block+=it->second;
        previous=id;
    }
    return total+block/cut.denominator;
}

double fullLp(const StageProblem& stage,const RootCgResult& result) {
    struct Owner {RouteOpt::Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}
        ~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}} owner;
    auto api=[](int n){check(n==0,"independent full LP API error");};auto& solver=owner.s;
    api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvTimeLimit(30));api(solver.setEnvFeasibilityTol(1e-8,true));
    api(solver.newModel("a08_independent_full_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    api(solver.setModelSense(RouteOpt::SOLVER_MIN_SENSE));
    std::vector<double> rhs(stage.customers.size()+stage.externalStarts.size(),1);
    if(result.ng)for(const auto& rule:result.context.decisions)rhs.push_back(std::get<ArcDecision>(rule).use?1:0);
    std::vector<char> senses(rhs.size(),'E');
    if(result.cuts)for(const auto& cut:result.cuts->definitions){rhs.push_back(cut.rhs);senses.push_back('L');}
    if(rhs.empty())return 0;
    std::vector<int> zeros(rhs.size());
    api(solver.addConstraints(int(rhs.size()),0,zeros.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int> beg,ind;std::vector<double> value,cost;
    for(const auto& route:universe(stage,result.context,result.ng)) {
        beg.push_back(int(ind.size()));cost.push_back(route.cost);int row=0;
        auto add=[&](int x){if(x){ind.push_back(row);value.push_back(x);}++row;};
        for(const auto& c:stage.customers)add(covers(route.route,c.id));
        for(const auto& start:stage.externalStarts)add(route.route.startKey==start.startKey);
        if(result.ng)for(const auto& rule:result.context.decisions)
            add(coefficient(route.route,std::get<ArcDecision>(rule),result.context.strategy));
        if(result.cuts)for(const auto& cut:result.cuts->definitions)
            add(independentCoefficient(route.route,*result.cuts,cut));
    }
    std::vector<double> lower(cost.size()),upper(cost.size(),RouteOpt::SOLVER_INFINITY);
    if(!cost.empty())api(solver.addVars(int(cost.size()),int(ind.size()),beg.data(),ind.data(),value.data(),
                                      cost.data(),lower.data(),upper.data(),nullptr,nullptr));
    api(solver.optimize());int raw=0;api(solver.getStatus(&raw));
    check(RouteOpt::Solver::classifyStatus(raw,false).termination==RouteOpt::SolverTermination::Optimal,
          "independent full LP not proved optimal");
    double answer=0;api(solver.getObjVal(&answer));return answer;
}

void auditCuts(const std::shared_ptr<const CutState>& cuts) {
    if(!cuts)return;
    for(const auto& c:cuts->definitions)if(c.family==Cuts::CutFamily::LmSrc) {
        check(c.memoryMode==Cuts::LmMemoryMode::Arc,"automatic Arc produced Node memory");
        check(c.memory.empty(),"Arc retained node-memory storage");++arcRows;
    }
}

void verified(const StageProblem& stage,const BpResult& result,const MipReferenceResult& expected) {
    ++bpCalls;check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"RMP model leak");
    if(expected.solution.status==SolveStatus::Infeasible) {
        check(result.status==BpStatus::Infeasible,result.message);return;
    }
    check(result.status==BpStatus::Optimal,result.message);
    check(result.incumbent && result.lowerBound && result.upperBound,"missing integer proof/witness");
    close(*result.upperBound,*expected.routeCost);
    check(*result.lowerBound<=*expected.routeCost+1e-7,"BP bound exceeds independent full MIP");
    auditRoutes(enumerateStage(stage),result.incumbent->routes,*expected.routeCost);
}

void configure(RootCgOptions& o,PricingDirection direction,bool ng,bool shrink) {
    o.pricing.direction=direction;o.cuts.mode=CutMode::LmSrc;o.cuts.scope=CutScope::EveryNode;
    o.cuts.lm.memoryMode=Cuts::LmMemoryMode::Arc;o.cuts.lm.shrinkMemory=shrink;
    o.ng.enabled=ng;o.ng.initialSize=1;o.cuts.management.enabled=false;
}

Cuts::LmSrcSpec fullArcSpec(const StageProblem& s) {
    Cuts::LmSrcSpec spec;spec.memoryMode=Cuts::LmMemoryMode::Arc;
    for(const auto& c:s.customers)spec.customers.push_back(c.id);
    for(std::size_t a=0;a<s.customers.size();++a)for(std::size_t b=a;b<s.customers.size();++b)
        spec.arcMemory.emplace_back(s.customers[a].id,s.customers[b].id);
    return spec;
}

void automatic() {
    RootCgOptions defaults(PricingBackend::PlainLabeling);
    check(defaults.cuts.lm.memoryMode==Cuts::LmMemoryMode::Node && !defaults.cuts.lm.shrinkMemory,
          "A08 silently changed Node/default shrink behavior");
    auto stage=fractional();stage.externalStarts.push_back({42,StartKind::External,99,{0,0},10,0});
    const auto expected=solveFullMip(enumerateStage(stage));
    for(auto strategy:strategies)for(auto backend:backends)for(auto direction:directions)
        for(bool ng:{false,true})for(bool shrink:{false,true}) {
        RootCgOptions o(backend);configure(o,direction,ng,shrink);
        auto root=DVRP_RootCgController{}.solve(stage,{0,strategy,{}},o);++cgCalls;
        check(root.status==RootCgStatus::LpConverged && root.snapshot && root.snapshot->bound,root.message);
        check(root.cutStatistics.newLm>0 && root.cuts,"automatic Arc separation not exercised");
        auditCuts(root.cuts);close(*root.snapshot->lp.objective,fullLp(stage,root));
        check(root.snapshot->bound->lowerBound<=*expected.routeCost+1e-7,"Arc root bound exceeds MIP");
        check(root.snapshot->lp.cuts==root.cuts && root.snapshot->bound->cuts==root.cuts,"stale final cut snapshot");
        BpOptions bp(strategy,backend);configure(bp.nodeCg,direction,ng,shrink);
        auto result=DVRP_BpController{}.solve(stage,bp);verified(stage,result,expected);
        check(result.cutStatistics.newLm>0,"BP failed to publish an automatic Arc cut");
        for(const auto& node:result.nodes)auditCuts(node.cuts);
    }
}

void random() {
    std::mt19937 rng(20261208);
    for(int trial=0;trial<16;++trial) {
        const auto stage=randomStage(rng,trial);const auto expected=solveFullMip(enumerateStage(stage));
        BpOptions node(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);
        node.nodeCg.cuts.mode=CutMode::Both;verified(stage,DVRP_BpController{}.solve(stage,node),expected);
        for(auto strategy:strategies)for(auto backend:backends)for(auto direction:directions)for(bool ng:{false,true}) {
            BpOptions o(strategy,backend);configure(o.nodeCg,direction,ng,trial%2==0);
            o.nodeCg.cuts.mode=trial%3?CutMode::LmSrc:CutMode::Both;
            o.nodeCg.cuts.scope=trial%2?CutScope::RootOnly:CutScope::EveryNode;
            try {
                auto result=DVRP_BpController{}.solve(stage,o);verified(stage,result,expected);
                for(const auto& n:result.nodes){auditCuts(n.cuts);check(n.cutStatistics.work<=o.nodeCg.cuts.maxWorkPerNode,"node shared work limit");}
            }catch(const std::exception& e){save(stage,trial,e.what(),20261208);throw;}
        }
    }
}

void lifecycle() {
    const auto stage=fractional();const auto expected=solveFullMip(enumerateStage(stage));
    for(auto backend:backends)for(auto direction:directions)for(bool ng:{false,true})for(bool inPlace:{false,true}) {
        StageSolveSession session(stage);const auto parent=session.withLmSrcCuts({fullArcSpec(stage)});
        const auto original=parent->definitions.front();
        NodeState node;node.context={0,BranchStrategy::StartDirectedArc,{}};node.cuts=parent;
        RootCgOptions o(backend);configure(o,direction,ng,true);o.cuts.maxRounds=0;
        o.inPlaceDomainUpdates=inPlace;
        auto result=DVRP_NodeSolver{}.solve(session,node,o);++cgCalls;
        check(result.status==RootCgStatus::LpConverged && result.snapshot && result.snapshot->bound,result.message);
        check(result.cutStatistics.memoryReductionAttempts==1 && result.cutStatistics.memoryReductions==1,
              "real one-per-node shrink/rebuild not exercised");
        check(result.cutStatistics.memoryEntriesRemoved>0 && result.cutStatistics.memoryReductionWork>0,
              "shrink did not remove/charge actual memory entries");++reductions;
        check(result.cuts!=parent && result.cuts->revision==parent->revision+1,"shrink revision not replaced");
        check(result.cuts->definitions.front().id==original.id && result.cuts->definitions.front().arcMemory.size()<original.arcMemory.size(),
              "shrunk cut identity or edge count");
        check(parent->revision==1 && parent->definitions.front().arcMemory==original.arcMemory,"parent mutated by child shrink");
        close(*result.snapshot->lp.objective,fullLp(stage,result));
        check(result.snapshot->bound->lowerBound<=*expected.routeCost+1e-7,"shrunk root bound invalid");
        auto action=std::find_if(result.iterations.begin(),result.iterations.end(),[](const auto& i){
            return i.action=="shrink cut memory and rebuild Phase-I";});
        check(action!=result.iterations.end(),"missing actual shrink rebuild action");
        // Weaker memory preserves this LP's feasible solution. Cold rebuilds
        // must solve Phase-I; a real in-place update must re-solve Cost.
        check(action->domainUpdatedInPlace==inPlace && action->domainFallbackReason.empty(),"unexpected shrink update path");
        const auto next=action+1;
        check(next!=result.iterations.end() && next->lpStatus==RmpLpStatus::OptimalRmp &&
              next->phase==(inPlace?RmpPhase::Cost:RmpPhase::Feasibility),"wrong LP phase after shrink");
        if(inPlace)check(next->modelRevision>action->modelRevision,"in-place shrink reused the old LP revision");
        check(std::any_of(action+1,result.iterations.end(),[](const auto& i){return i.pricingLevel==PricingLevel::Exact && i.pricingStatus==PricingStatus::Complete;}),
              "shrink did not re-establish EXACT evidence");
        BpDetail::validateConverged(stage,result);
        // Deterministic iteration stop immediately after the actual revision transaction.
        o.maxIterations=action->iteration;auto stopped=DVRP_NodeSolver{}.solve(session,node,o);
        check(stopped.status==RootCgStatus::IterationLimit && !stopped.snapshot && stopped.cuts!=parent,
              "old LP/dual/closure survived shrink interruption");
        check(stopped.retainedLowerBound && *stopped.retainedLowerBound<=*expected.routeCost+1e-7,
              "shrink lost or invalidated retained integer-domain scalar bound");
        o.maxIterations=10000;o.cuts.lm.shrinkMemory=false;
        auto sibling=DVRP_NodeSolver{}.solve(session,node,o);
        check(sibling.status==RootCgStatus::LpConverged && sibling.cuts==parent,"sibling saw reduced parent");
        close(*sibling.snapshot->lp.objective,fullLp(stage,sibling));
        check(session.resources()->modelsCreated==session.resources()->modelsDestroyed,"lifecycle model leak");
    }
}

void limits() {
    const auto stage=fractional();const auto expected=solveFullMip(enumerateStage(stage));
    BpOptions base(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);
    configure(base.nodeCg,PricingDirection::Bidirectional,true,true);
    for(std::size_t cap:{0u,1u,2u,10u,100u,1000u,2000000u}) {
        auto o=base;o.nodeCg.cuts.maxWorkPerNode=cap;auto result=DVRP_BpController{}.solve(stage,o);verified(stage,result,expected);
        for(const auto& n:result.nodes)check(n.cutStatistics.work<=cap,"soft budget overshot");
    }
    for(int kind=0;kind<5;++kind) {
        auto o=base;
        if(kind==0)o.timeLimitSeconds=0;
        if(kind==1)o.nodeCg.maxIterations=0;
        if(kind==2)o.nodeCg.pricing.maxLabels=0;
        if(kind==3)o.maxNodes=0;
        if(kind==4)o.nodeCg.pricing.maxGraphNodes=0;
        auto r=DVRP_BpController{}.solve(stage,o);
        check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"hard stop invented proof");
        if(r.lowerBound)check(*r.lowerBound<=*expected.routeCost+1e-7,"hard-stop lower bound invalid");
        verified(stage,DVRP_BpController{}.solve(stage,base),expected);
    }
    StageSolveSession session(stage);auto parent=session.withLmSrcCuts({fullArcSpec(stage)});
    NodeState node;node.cuts=parent;
    RootCgOptions o(PricingBackend::PlainLabeling);auto closed=DVRP_NodeSolver{}.solve(session,node,o);
    check(closed.status==RootCgStatus::LpConverged,closed.message);
    const auto& lp=closed.snapshot->lp;const auto& columns=closed.snapshot->columns;
    Cuts::SeparationBudget budget;std::size_t used=0;
    const auto reduced=reduceLmSrcMemory(session.data(),lp,columns,budget,&used);
    check(reduced!=parent && used>0,"direct shrink fixture did not shrink");
    const auto original=parent->definitions.front().arcMemory;
    for(std::size_t cap:std::set<std::size_t>{0,1,2,5,10,used-1}) {
        budget.maxWork=cap;std::size_t observed=0;bool stopped=false;
        try{(void)reduceLmSrcMemory(session.data(),lp,columns,budget,&observed);}
        catch(const Cuts::SeparationStop& e){stopped=e.status==Cuts::SeparationStatus::SoftLimit;}
        check(stopped && observed<=cap,"reduction soft-stop lost/overshot");
        check(parent->revision==1 && parent->definitions.front().arcMemory==original,"partial shrink published to parent");
    }
    budget.maxWork=2000000;budget.deadline=std::chrono::steady_clock::now();bool timed=false;
    try{(void)reduceLmSrcMemory(session.data(),lp,columns,budget,nullptr);}
    catch(const Cuts::SeparationStop& e){timed=e.status==Cuts::SeparationStatus::TimeLimit;}
    check(timed,"reduction hard deadline ignored");
    bool stale=false;try{validateCutDuals(reduced,*lp.duals);}catch(const std::exception&){stale=true;}
    check(stale,"old dual accepted after smaller memory revision");
    for(std::size_t j=0;j<columns.size();++j)if(lp.lambda[j]!=0)
        check(independentCoefficient(columns[j].route,*parent,parent->definitions.front())==
              independentCoefficient(columns[j].route,*reduced,reduced->definitions.front()),"support coefficient changed");
    budget.deadline=std::chrono::steady_clock::time_point::max();
    check(reduceLmSrcMemory(session.data(),lp,columns,budget)!=parent,"retry after hard/soft stop failed");
}

void dynamic() {
    using Input=std::vector<std::vector<double>>;
    const Input three{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    const Input clustered{{0,0,0,0,0,1000,0,0},{1,10,0,1,0,900,20,0},{2,10,0,1,0,900,20,0},
                          {3,10,0,1,0,900,20,0},{4,12,0,1,0,900,0,5},{5,14,0,1,0,900,0,15}};
    for(int example=0;example<2;++example)for(auto backend:backends)for(auto direction:directions)for(bool ng:{false,true}) {
        const auto& input=example?clustered:three;const double capacity=example?2:100;
        BpOptions o(BranchStrategy::StartDirectedArc,backend);configure(o.nodeCg,direction,ng,true);
        std::size_t calls=0,added=0;
        auto run=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,
            [&](const StageProblem& stage,const BpOptions& options){
                auto r=DVRP_BpController{}.solve(stage,options);verified(stage,r,solveFullMip(enumerateStage(stage)));
                ++calls;++dynamicStages;added+=r.cutStatistics.newLm;
                check(!r.nodes.front().inheritedCuts,"Arc cut state crossed dynamic stage boundary");
                for(const auto& n:r.nodes)auditCuts(n.cuts);return r;});
        check(run.status==SimulationStatus::Completed && calls==3,run.message);auditDynamic(input,capacity,run);
        if(example)check(added>0,"dynamic did not actually separate Arc cuts");
        else close(run.finalState.cumulativeActualDistance,28);
    }
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);
    configure(o.nodeCg,PricingDirection::Bidirectional,true,true);
    for(bool keep:{false,true}) {
        auto stopped=SimulationDetail::runWithSolver(DynamicController(clustered,2),o,
            [&](const StageProblem& s,const BpOptions& options){
                auto b=DVRP_BpController{}.solve(s,options);verified(s,b,solveFullMip(enumerateStage(s)));
                check(b.cutStatistics.newLm>0,"forced timeout follows no real Arc work");b.status=BpStatus::TimeLimit;
                if(!keep){b.incumbent.reset();b.upperBound.reset();b.totalUpperBound.reset();b.absoluteGap.reset();b.relativeGap.reset();}
                return b;});
        check(stopped.status==SimulationStatus::StoppedTimeLimit && stopped.stoppedBp,"dynamic timeout not propagated");
        close(stopped.finalState.cumulativeActualDistance,0);
        check(stopped.finalState.servedCustomerIds.empty(),"timed-out Arc plan dispatched");
        check(stopped.stoppedBp->incumbent.has_value()==keep,"timeout witness preservation mismatch");
    }
}
}

int main(int argc,char** argv) {
    try {
        check(argc==2,"case required");const std::string name=argv[1];
        if(name=="automatic")automatic();else if(name=="random")random();else if(name=="lifecycle")lifecycle();
        else if(name=="limits")limits();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<" cg_calls="<<cgCalls<<" bp_calls="<<bpCalls<<" arc_rows="<<arcRows
                 <<" actual_reductions="<<reductions<<" dynamic_stages="<<dynamicStages<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
