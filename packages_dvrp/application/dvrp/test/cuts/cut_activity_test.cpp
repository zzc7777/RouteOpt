// A02: independent full-route coefficients/LP/MIP; no production coefficient oracle.
#include "cut_test_support.hpp"
#include "bp_controller.hpp"
#include "node_cg_internal.hpp"
#include "solver.hpp"
#include <iostream>
#include <limits>

using namespace CutTest;
namespace Cuts=RouteOpt::Cuts;
namespace {
template<class F> void rejects(F&& f,const char* why) {
    bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}
    check(rejected,why);
}
StageProblem slackStage() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=3;
    s.customers.clear();for(int id:{3,5,8,11,13})s.customers.push_back({id,{10,0},2,0,90,0});
    return s; // Every feasible real route is a singleton: LM3/RCC3 have strict slack.
}
std::shared_ptr<const CutState> fixtureCuts(StageSolveSession& session) {
    auto cuts=session.withRccCuts({{3,5,8}});
    return session.withLmSrcCuts({{{3,5,8},{3,5,8}},{{3},{3}}},cuts);
}
CutOptions management() {
    CutOptions o;o.mode=CutMode::Both;o.scope=CutScope::EveryNode;
    o.rcc.maxActiveCuts=1;o.lm.maxActiveCuts=2;
    return o;
}
RootCgResult closed(StageSolveSession& session,std::shared_ptr<const CutState> cuts,
                    std::size_t nodeId=0,CutActivityState activity={}) {
    NodeState node{{nodeId,BranchStrategy::StartDirectedArc,{}}};node.cuts=cuts;
    RootCgOptions o(PricingBackend::PlainLabeling); // Off preserves manual state without managing it.
    auto r=DVRP_NodeSolver{}.solve(session,node,o);
    check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound,r.message);
    r.cutActivity=std::move(activity);return r;
}
std::shared_ptr<const CutState> observe(StageSolveSession& session,RootCgResult& r,const CutOptions& o) {
    return NodeCgDetail::manageCuts(session,r.snapshot->lp,r.snapshot->columns,o,
        NodeCgDetail::Clock::now()+std::chrono::seconds(30),r);
}
std::size_t count(const CutActivityState& s,Cuts::CutId id) {
    auto it=s.inactiveClosures.find(id);return it==s.inactiveClosures.end()?0:it->second;
}
void api(int code){check(code==0,"independent LP CPLEX API failure");}
struct SolverOwner {
    RouteOpt::Solver solver{};
    SolverOwner(){solver.env=nullptr;solver.model=nullptr;}
    ~SolverOwner(){if(solver.model)solver.freeModel();if(solver.env)solver.freeEnv();}
};
double independentLp(const StageProblem& s,const RootCgResult& result) {
    const auto routes=universe(s,result.context,result.ng);
    SolverOwner owner;auto& solver=owner.solver;
    api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvTimeLimit(30));api(solver.newModel("activity_full_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    std::vector<double> rhs(s.customers.size()+s.externalStarts.size(),1);
    if(result.ng)for(const auto& d:result.context.decisions)rhs.push_back(std::get<ArcDecision>(d).use?1:0);
    const auto equalityCount=rhs.size();
    if(result.cuts)for(const auto& c:result.cuts->definitions)rhs.push_back(c.rhs);
    if(rhs.empty())return 0;
    std::vector<char>senses(rhs.size(),'E');for(std::size_t i=equalityCount;i<senses.size();++i)senses[i]='L';
    std::vector<int>zero(rhs.size());api(solver.addConstraints(int(rhs.size()),0,zero.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int>beg,ind;std::vector<double>val,obj;
    for(const auto& r:routes) {
        beg.push_back(int(ind.size()));obj.push_back(r.cost);int row=0;
        auto add=[&](int coefficient){if(coefficient){ind.push_back(row);val.push_back(coefficient);}++row;};
        for(const auto& c:s.customers)add(covers(r.route,c.id));
        for(const auto& k:s.externalStarts)add(r.route.startKey==k.startKey);
        if(result.ng)for(const auto& d:result.context.decisions)add(coefficient(r.route,std::get<ArcDecision>(d),result.context.strategy));
        if(result.cuts)for(const auto& c:result.cuts->definitions)add(oracleCut(r.route,*result.cuts,c));
    }
    std::vector<double>lo(obj.size()),hi(obj.size(),RouteOpt::SOLVER_INFINITY);
    api(solver.addVars(int(obj.size()),int(ind.size()),beg.data(),ind.data(),val.data(),obj.data(),lo.data(),hi.data(),nullptr,nullptr));
    api(solver.optimize());int status=0;api(solver.getStatus(&status));
    check(RouteOpt::Solver::classifyStatus(status,false).termination==RouteOpt::SolverTermination::Optimal,"independent complete LP not optimal");
    double objective=0;api(solver.getObjVal(&objective));return objective;
}
void removal() {
    StageSolveSession session(slackStage());auto cuts=fixtureCuts(session);
    cuts=session.withLmSrcCuts({{{5,8,11},{5,8,11}},{{8,11,13},{8,11,13}}},cuts);
    const auto original=cuts->definitions;
    check(removeCuts(session.data(),cuts,std::vector<Cuts::CutId>{})==cuts,"empty removal changed revision");
    for(std::size_t index:{std::size_t{0},std::size_t{2},cuts->definitions.size()-1}) {
        const std::vector<Cuts::CutId> ids{cuts->definitions[index].id};
        auto next=removeCuts(session.data(),cuts,ids);validateCutState(*next,*session.data());
        check(next!=cuts && next->revision==cuts->revision+1 && next->definitions.size()+1==original.size(),"remove first/middle/last identity");
        std::size_t at=0;for(const auto& old:original)if(old.id!=ids[0]) {
            const auto& now=next->definitions.at(at++);
            check(now.id==old.id && now.customers==old.customers && now.memory==old.memory,"removal renumbered/redefined survivor");
        }
    }
    std::vector<Cuts::CutId> ids;for(const auto& c:cuts->definitions)ids.push_back(c.id);
    auto empty=removeCuts(session.data(),cuts,ids);validateCutState(*empty,*session.data());
    check(empty && empty->definitions.empty() && empty->revision>cuts->revision,"empty snapshot lost revision");
    auto readded=session.withLmSrcCuts({{{3,5,8},{3,5,8}}},empty);
    check(readded->definitions.size()==1 && readded->definitions[0].id>*std::max_element(ids.begin(),ids.end()),"re-added cut reused ID");
    check(readded->revision>empty->revision && cuts->definitions.size()==original.size(),"re-add mutated old cut state");
    auto foreign=std::make_shared<const StageData>(slackStage());
    rejects([&]{removeCuts(foreign,cuts,ids);},"foreign stage accepted");
    rejects([&]{removeCuts(session.data(),cuts,std::vector<Cuts::CutId>{0});},"zero ID accepted");
    rejects([&]{removeCuts(session.data(),cuts,std::vector<Cuts::CutId>{ids[0],ids[0]});},"duplicate removal ID accepted");
    rejects([&]{removeCuts(session.data(),cuts,std::vector<Cuts::CutId>{999999});},"unknown removal ID accepted");
    auto old=closed(session,cuts);auto after=closed(session,empty,1);
    close(*old.snapshot->lp.objective,independentLp(session.data()->stage,old));
    close(*after.snapshot->lp.objective,independentLp(session.data()->stage,after));
    check(after.snapshot->lp.stamp.cutRevision==empty->revision,"empty-state RMP lost revision");
    rejects([&]{validateCutDuals(empty,*old.snapshot->lp.duals);},"old dual accepted after deletion");
    for(auto backend:backends)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}) {
        PricingOptions o;o.backend=backend;o.direction=direction;
        session.pricing().bindCuts(empty);
        auto stale=session.pricing().price(*old.snapshot->lp.duals,o);check(stale.status==PricingStatus::Error,"old pricing dual accepted");
        auto fresh=session.pricing().price(*after.snapshot->lp.duals,o);check(fresh.status==PricingStatus::Complete,fresh.message);
        std::map<int,double> expected;
        for(const auto& r:universe(session.data()->stage,after.context,after.ng)) {
            const double rc=mixedRc(r,*after.snapshot->lp.duals);auto [it,inserted]=expected.emplace(r.route.startKey,rc);
            if(!inserted)it->second=std::min(it->second,rc);
        }
        for(const auto& start:fresh.starts)close(*start.minimumReducedCost,expected.at(start.startKey),"repricing after empty cut state");
    }
    // A non-redundant cut: deletion can lower the current full LP from 40 to 30.
    // The former 40 is nevertheless still a valid bound on the INTEGER problem.
    StageSolveSession triangle(fractional());auto strong=triangle.withLmSrcCuts({{{3,5,8},{3,5,8}}});
    auto strengthened=closed(triangle,strong);close(*strengthened.snapshot->lp.objective,40);
    auto relaxed=removeCuts(triangle.data(),strong,std::vector<Cuts::CutId>{strong->definitions[0].id});
    auto weakened=closed(triangle,relaxed,1);close(*weakened.snapshot->lp.objective,30);
    close(independentLp(triangle.data()->stage,strengthened),40);
    close(independentLp(triangle.data()->stage,weakened),30);
    close(*solveFullMip(enumerateStage(triangle.data()->stage)).routeCost,40);
}
void observations() {
    StageSolveSession session(slackStage());const auto cuts=fixtureCuts(session);const auto options=management();
    {
        auto aligned=options;aligned.routeoptSchedule=true;aligned.management.enabled=true;
        auto protectedCuts=std::make_shared<CutState>(*cuts);
        protectedCuts->definitions.front().requiredForFeasibility=true;
        auto r=closed(session,protectedCuts);
        auto kept=observe(session,r,aligned);
        check(kept && kept->definitions.size()==1 && kept->definitions.front().requiredForFeasibility,
              "near-zero dual cleanup must remove even tight ordinary cuts, never capacity repairs");
        NodeState node{{0,BranchStrategy::StartDirectedArc,{}}};node.cuts=protectedCuts;
        RootCgOptions cg(PricingBackend::PlainLabeling);cg.cuts=aligned;cg.inPlaceDomainUpdates=true;
        const auto verified=DVRP_NodeSolver{}.solve(session,node,cg);
        check(verified.status==RootCgStatus::LpConverged && verified.snapshot && verified.snapshot->bound &&
              verified.cutStatistics.retirementPasses==1 && verified.cuts->definitions.size()==1 &&
              verified.snapshot->lp.stamp.cutRevision==verified.cuts->revision &&
              verified.snapshot->bound->stamp==verified.snapshot->lp.stamp,"uncertified retirement: "+verified.message);
        close(*verified.snapshot->lp.objective,100);
    }
    auto first=closed(session,cuts);check(!observe(session,first,options),"one observation retired cuts");
    check(first.cutStatistics.managementObservations==1 && first.cutStatistics.managementWork>0,"observation not charged");
    for(const auto& c:cuts->definitions) {
        close(first.snapshot->lp.duals->cutDuals.at(c.id),0);
        check(count(first.cutActivity,c.id)==(c.rhs?1:0),"strict slack activity classification");
    }
    const auto counts=first.cutActivity.inactiveClosures;const auto work=first.cutStatistics.work;
    check(!observe(session,first,options) && first.cutActivity.inactiveClosures==counts,"same closure counted twice");
    check(first.cutStatistics.work==work,"duplicate observation used budget");
    auto second=closed(session,cuts,1,first.cutActivity);auto next=observe(session,second,options);
    check(next && next->definitions.size()==1 && next->definitions[0].rhs==0,"slack cuts not retired or tight cut retired");
    check(second.cutStatistics.retiredRcc==0 && second.cutStatistics.retiredLm==0 && second.cutStatistics.retirementPasses==0,
        "unpublished retirement proposal counted as committed");
    auto alreadyPublished=closed(session,cuts,10,first.cutActivity);alreadyPublished.cutStatistics.retirementPasses=1;
    check(!observe(session,alreadyPublished,options),"second retirement pass in one node");
    check(first.cutActivity.inactiveClosures==counts && cuts->definitions.size()==3,"child mutation reached parent");

    auto disabled=options;disabled.management.enabled=false;auto off=closed(session,cuts,2,first.cutActivity);
    check(!observe(session,off,disabled) && off.cutActivity.inactiveClosures==counts,"disabled management changed history");
    disabled=options;disabled.mode=CutMode::Off;off=closed(session,cuts,3,first.cutActivity);
    check(!observe(session,off,disabled) && off.cutActivity.inactiveClosures==counts,"cuts Off performed management");
    disabled=options;disabled.rcc.maxActiveCuts=disabled.lm.maxActiveCuts=32;off=closed(session,cuts,4,first.cutActivity);
    check(!observe(session,off,disabled),"non-full family retired a cut");
    disabled=options;disabled.maxRounds=0;off=closed(session,cuts,5,first.cutActivity);
    check(!observe(session,off,disabled),"retired without remaining separation rounds");
    disabled=options;disabled.management.maxRemovalsPerNode=1;off=closed(session,cuts,6,first.cutActivity);
    next=observe(session,off,disabled);check(next && next->definitions.size()==2,"removal cap not enforced");
}
void unionRetirement() {
    auto s=sample();s.customers.clear();
    for(int id:{3,5,8,11,13})s.customers.push_back({id,{0,0},1,0,90,0});
    s.externalStarts={{42,StartKind::External,99,{0,0},10,3},{77,StartKind::External,88,{0,0},10,3}};
    StageSolveSession session(s);
    Cuts::LmSrcSpec keep,drop;keep.customers={3,5,8};drop.customers={5,11,13};
    for(int k:{0,42,77}) {
        keep.byStart[k].memory=keep.customers;
        drop.byStart[k].memory=drop.customers;
    }
    keep.byStart[0].memory.push_back(11);
    drop.byStart[42].memory.insert(drop.byStart[42].memory.begin(),3);
    const auto cuts=session.withLmSrcCuts({keep,drop});
    const auto& first=cuts->definitions.at(0);
    // Seed an actual closed zero-cost model. Pick a particular alternate optimum:
    // each customer and each external start appears twice at weight 1/2.
    const std::vector<StageRoute> support{{0,{3,8}},{0,{11,13}},{42,{3,11,5}},{42,{}},{77,{5,8,13}},{77,{}}};
    std::vector<RmpColumn> seeds;
    for(const auto& route:support)seeds.push_back({seeds.size(),route});
    seeds.push_back({seeds.size(),{0,{5,13}}}); // Zero weight, nonzero coefficient on the second row.
    NodeState node{{0,BranchStrategy::StartDirectedArc,{}}};node.cuts=cuts;node.seedRoutes=session.remember(seeds);
    auto base=DVRP_NodeSolver{}.solve(session,node,RootCgOptions(PricingBackend::PlainLabeling));
    check(base.status==RootCgStatus::LpConverged && base.snapshot && base.snapshot->bound,base.message);
    auto& lp=base.snapshot->lp;close(*lp.objective,0);
    std::fill(lp.lambda.begin(),lp.lambda.end(),0.);
    for(const auto& route:support) {
        const auto& columns=base.snapshot->columns;
        const auto it=std::find_if(columns.begin(),columns.end(),[&](const auto& col){
            return col.route.startKey==route.startKey && col.route.customerSequence==route.customerSequence;
        });
        check(it!=columns.end(),"missing union-retirement seed");
        lp.lambda.at(it->id)=.5;
    }
    // Current LHS = 1 for both cuts. Full memory yields 1.5 on both.
    // Union recovers 3-11-5 for the first only: no start remembers 8 on 5-8-13 for the second.
    for(const auto& c:cuts->definitions) {
        close(lp.duals->cutDuals.at(c.id),0);
        double lhs=0;
        for(const auto& r:support)lhs+=.5*oracleCut(r,*cuts,c.forStart(r.startKey));
        close(lhs,1);
    }
    auto o=management();o.routeoptSchedule=true;o.management.enabled=true;o.lm.perStart=true;
    base.cutLoop.rank1Phase=true;
    auto legacy=base;auto removed=observe(session,legacy,o);
    check(removed && removed->definitions.empty() && !legacy.cutStatistics.unionChecks,"legacy cleanup changed");
    o.management.recheckLmUnion=true;
    auto active=base;auto proposal=observe(session,active,o);
    check(proposal && proposal->definitions.size()==1 && proposal->definitions.front().id==first.id &&
          proposal->definitions.front().byStart==first.byStart && active.cutStatistics.unionChecks==2 &&
          active.cutStatistics.unionKept==1,"union check must retain only the violated row without merging its memories");
    auto stopped=base;stopped.cutLoop.stopped=true;
    removed=observe(session,stopped,o);
    check(removed && removed->definitions.empty() && !stopped.cutStatistics.unionChecks,"stopped loop protected cuts");
    // The aligned budget is max()/8. Interrupt just before publication.
    auto limited=base;
    limited.cutStatistics.work=std::numeric_limits<std::size_t>::max()/8-active.cutStatistics.managementWork+1;
    check(!observe(session,limited,o) && limited.cutStatistics.softStops==1 &&
          !limited.cutStatistics.managementObservations && limited.cuts==cuts && cuts->definitions.size()==2,
          "interrupted union inspection published a partial decision");
    StageSolveSession single(slackStage());auto one=closed(single,fixtureCuts(single));
    removed=observe(single,one,o);
    check(removed && removed->definitions.empty() && !one.cutStatistics.unionChecks,"single-start cleanup changed");
}
void isolation() {
    StageSolveSession session(slackStage());auto cuts=session.withLmSrcCuts({{{3,5,8},{3,5,8}}});
    auto options=management();options.mode=CutMode::LmSrc;options.lm.maxActiveCuts=1;
    auto parent=closed(session,cuts);check(!observe(session,parent,options),"first observation");
    auto expanded=session.withLmSrcCuts({{{3,5,8},{3,5,8,11}}},cuts);
    check(expanded->definitions[0].id==cuts->definitions[0].id,"memory update ID changed");
    auto child=closed(session,expanded,1,parent.cutActivity);
    check(!observe(session,child,options) && count(child.cutActivity,expanded->definitions[0].id)==1,"changed memory inherited stale inactivity");
    auto sibling=closed(session,cuts,2,parent.cutActivity);
    auto retired=observe(session,sibling,options);check(retired && retired->definitions.empty(),"unchanged sibling did not inherit count");
    check(parent.cutActivity.cuts==cuts && count(parent.cutActivity,cuts->definitions[0].id)==1,"sibling mutated parent activity");
    check(child.cutActivity.cuts==expanded && count(child.cutActivity,cuts->definitions[0].id)==1,"sibling mutated child activity");
    auto third=closed(session,expanded,3,child.cutActivity);check(observe(session,third,options)!=nullptr,"memory update never becomes removable");
    StageSolveSession foreign(slackStage());auto alien=closed(foreign,fixtureCuts(foreign),4,parent.cutActivity);
    rejects([&]{observe(foreign,alien,options);},"foreign activity accepted despite same stage ID");
}
void integration() {
    const auto s=slackStage();std::size_t solved=0,retired=0;
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})
    for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}) {
        StageSolveSession session(s);const auto cuts=fixtureCuts(session);
        auto parent=closed(session,cuts);check(!observe(session,parent,management()),"premature retirement");
        NodeState node{{7,strategy,{}},parent.inheritableRoutes,{},cuts,1};node.cutActivity=parent.cutActivity;
        node.context.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},false});
        RootCgOptions o(backend);o.pricing.direction=direction;o.cuts=management();o.ng.enabled=ng;o.ng.initialSize=1;
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        close(*r.snapshot->lp.objective,independentLp(s,r));close(*r.snapshot->lp.objective,100);
        check(r.snapshot->bound->lowerBound<=100+1e-7,"invalid bound after retirement");
        check(r.cutStatistics.retiredLm+r.cutStatistics.retiredRcc>0,"production retirement not connected");
        check(r.snapshot->lp.cuts==r.cuts && r.snapshot->bound->cuts==r.cuts,"stale closed cut state");
        check(r.snapshot->lp.stamp.modelGeneration!=parent.snapshot->lp.stamp.modelGeneration,"model not rebuilt");
        ++solved;retired+=r.cutStatistics.retiredLm+r.cutStatistics.retiredRcc;
        o.cuts.scope=CutScope::RootOnly;auto rootOnly=DVRP_NodeSolver{}.solve(session,node,o);
        check(rootOnly.status==RootCgStatus::LpConverged && rootOnly.cuts==cuts,"RootOnly changed child cuts");
        check(rootOnly.cutStatistics.retiredLm+rootOnly.cutStatistics.retiredRcc==0,"RootOnly managed child");
    }
    // Independent integer route universe covers multiple starts, branch variants and ng.
    std::mt19937 rng(20261129);std::size_t bp=0;
    for(int trial=0;trial<16;++trial) {
        const auto stage=trial?randomStage(rng,trial):fractional();
        const auto all=enumerateStage(stage);const auto expected=solveFullMip(all);
        for(auto strategy:strategies)for(auto backend:backends)for(bool on:{false,true}) {
            BpOptions o(strategy,backend);o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;
            o.nodeCg.cuts.management.enabled=on;o.nodeCg.cuts.lm.maxActiveCuts=1;o.nodeCg.cuts.rcc.maxActiveCuts=1;
            o.nodeCg.ng.enabled=trial%2;o.nodeCg.ng.initialSize=1;
            o.nodeCg.pricing.direction=trial%3?PricingDirection::Forward:PricingDirection::Bidirectional;
            const auto r=DVRP_BpController{}.solve(stage,o);++bp;
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"BP model leak");
            if(expected.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);continue;}
            check(r.status==BpStatus::Optimal && r.incumbent && r.upperBound && r.lowerBound,r.message);
            close(*r.upperBound,*expected.routeCost);check(*r.lowerBound<=*expected.routeCost+1e-7,"BP bound excludes integer optimum");
            auditRoutes(all,r.incumbent->routes,*expected.routeCost);
        }
    }
    std::cout<<"rebuild_configurations="<<solved<<" retired_cuts="<<retired<<" independent_bp="<<bp<<'\n';
}
void limits() {
    StageSolveSession session(slackStage());const auto cuts=fixtureCuts(session);auto options=management();
    auto first=closed(session,cuts);check(!observe(session,first,options),"first observation");
    auto limited=options;limited.maxWorkPerNode=0;
    auto stopped=closed(session,cuts,1,first.cutActivity);const auto old=stopped.cutActivity.inactiveClosures;
    check(!observe(session,stopped,limited) && stopped.cutActivity.inactiveClosures==old && stopped.cutStatistics.work==0,"soft limit partially commits activity");
    // Fail at every work checkpoint, including the final pre-publication checkpoint.
    auto trialBase=closed(session,cuts,2,first.cutActivity);auto measured=trialBase;
    check(observe(session,measured,options)!=nullptr,"expected retirement for work measurement");
    std::size_t interruptedPrefixes=0;
    for(std::size_t cap=1;cap<measured.cutStatistics.managementWork;++cap) {
        auto trial=trialBase;limited=options;limited.maxWorkPerNode=cap;
        check(!observe(session,trial,limited),"incomplete work prefix published cuts");
        check(trial.cutActivity.inactiveClosures==old && trial.cutActivity.cuts==first.cutActivity.cuts,
            "incomplete work prefix published partial activity");
        check(trial.cutStatistics.work<=cap && trial.cutStatistics.retirementPasses==0,"work prefix quota/retirement");
        ++interruptedPrefixes;
    }
    check(interruptedPrefixes>0,"no activity interruption checkpoint exercised");
    limited=options;limited.management.inactiveClosures=1;
    rejects([&]{NodeCgDetail::validateCutOptions(limited);},"single observation allowed");
    for(int bad=0;bad<5;++bad) {
        auto broken=closed(session,cuts,2+bad,first.cutActivity);
        if(bad==0)broken.snapshot->bound.reset();
        if(bad==1)broken.snapshot->lp.phase=RmpPhase::Feasibility;
        if(bad==2)broken.snapshot->lp.duals->stamp.cutRevision++;
        if(bad==3)broken.snapshot->lp.artificialSum=1;
        if(bad==4)broken.snapshot->lp.duals->modelRevision++;
        if(bad==1 || bad==3)check(!observe(session,broken,options),"non-Cost/artificial LP managed cuts");
        else rejects([&]{observe(session,broken,options);},"unverified closure accepted for activity");
        check(broken.cutActivity.inactiveClosures==old,"bad closure changed activity");
    }
    auto expired=closed(session,cuts,10,first.cutActivity);bool interrupted=false;
    try {NodeCgDetail::manageCuts(session,expired.snapshot->lp,expired.snapshot->columns,options,
        NodeCgDetail::Clock::now()-std::chrono::seconds(1),expired);}
    catch(const NodeCgDetail::Stop& e){interrupted=e.status==RootCgStatus::TimeLimit;}
    check(interrupted && expired.cutActivity.inactiveClosures==old,"expired activity did not stop atomically");

    NodeState node{{20,BranchStrategy::StartDirectedArc,{}},first.inheritableRoutes,{},cuts,1};node.cutActivity=first.cutActivity;
    RootCgOptions run(PricingBackend::PlainLabeling);run.cuts=options;
    auto complete=DVRP_NodeSolver{}.solve(session,node,run);check(complete.status==RootCgStatus::LpConverged,complete.message);
    auto change=std::find_if(complete.iterations.begin(),complete.iterations.end(),[](const auto& i){return i.action.find("retir")!=std::string::npos;});
    check(change!=complete.iterations.end(),"retirement iteration not recorded");run.maxIterations=change->iteration;
    auto interruptedResult=DVRP_NodeSolver{}.solve(session,node,run);
    check(interruptedResult.status==RootCgStatus::IterationLimit && !interruptedResult.snapshot,"retirement interruption reused stale closure");
    check(interruptedResult.retainedLowerBound && *interruptedResult.retainedLowerBound<=100+1e-7,"retirement lost valid scalar bound");
    check(interruptedResult.incumbent && interruptedResult.incumbent->routeCost==100,"retirement lost checked incumbent");
    run.maxIterations=10000;auto retry=DVRP_NodeSolver{}.solve(session,node,run);
    check(retry.status==RootCgStatus::LpConverged,retry.message);close(*retry.snapshot->lp.objective,100);
    std::cout<<"atomic_work_prefixes="<<interruptedPrefixes<<'\n';
}
void rootProfile() {
    // A descendant inherits the larger root cut set, but does not inherit the
    // root discovery quota. Its valid model must not fail the smaller quota.
    StageSolveSession session(slackStage());const auto cuts=fixtureCuts(session);
    NodeState node{{71,BranchStrategy::StartDirectedArc,{}},{},{},cuts,1};
    node.context.decisions.push_back(ArcDecision{{0,C(3),C(5)},false});
    RootCgOptions options(PricingBackend::PlainLabeling);options.cuts.mode=CutMode::Both;
    options.cuts.scope=CutScope::EveryNode;options.cuts.management.enabled=false;
    options.cuts.rcc.maxActiveCuts=0;options.cuts.lm.maxActiveCuts=1;
    options.cuts.rootSchedule.enabled=true;
    auto child=DVRP_NodeSolver{}.solve(session,node,options);
    check(child.status==RootCgStatus::LpConverged && child.cuts==cuts,child.message);
    check(!child.cutStatistics.rootScheduleUsed,"root policy leaked to restricted child");
    for(const auto& record:child.cutRounds) {
        check(record.effectiveMaxRounds==options.cuts.maxRounds,"child inherited root rounds");
        check(record.effectiveMaxActiveRcc==1 && record.effectiveMaxActiveLm==2,"inherited quota floor missing");
    }
    close(*child.snapshot->lp.objective,independentLp(session.data()->stage,child));

    // A deliberately forged batch must not bypass the selector's per-customer
    // limit. The existing 1SRC is redundant; the 3SRC is genuinely violated.
    StageSolveSession triangle(fractional());auto old=triangle.withLmSrcCuts({{{3},{3}}});
    auto result=closed(triangle,old);
    Cuts::LmSrcSeparationOptions o;o.maxBaseSize=3;Cuts::SeparationBudget budget;
    auto batch=separateLmSrcCuts(triangle.data(),result.snapshot->lp,result.snapshot->columns,o,budget);
    check(!batch.candidates.empty(),"quota commit fixture found no violated triple");
    batch.options.maxStatesPerCustomer=1;
    Cuts::CutId nextId=old->definitions.back().id+1;const auto before=nextId;
    rejects([&]{commitLmSrcBatch(triangle.data(),batch,result.snapshot->lp,result.snapshot->columns,nextId,budget);},"forged state quota accepted");
    check(nextId==before,"failed state quota commit consumed an ID");
    o.maxStatesPerCustomer=1;
    auto rejected=separateLmSrcCuts(triangle.data(),result.snapshot->lp,result.snapshot->columns,o,budget);
    check(rejected.candidates.empty() && rejected.statistics.stateQuotaRejected>0,"selector did not enforce state quota");
    batch.options.maxStatesPerCustomer=2;
    Cuts::SeparationWork planning;std::size_t preparation=0;
    budget.maxWork=estimateLmCommitWork(result.snapshot->lp,result.snapshot->columns,batch.candidates.size(),
        batch.options.maxMemory,planning,&preparation,triangle.data()->n());
    std::size_t used=0;
    auto added=triangle.withSeparatedLmSrcCuts(batch,result.snapshot->lp,result.snapshot->columns,budget,&used);
    check(added && added->revision>old->revision && used<=budget.maxWork,"state quota commit reserve/publish failure");
    check(old->definitions.size()==1,"state quota commit mutated source cuts");
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"case required");const std::string name=argv[1];
        if(name=="removal")removal();else if(name=="observations")observations();
        else if(name=="union_retirement")unionRetirement();
        else if(name=="isolation")isolation();else if(name=="integration")integration();
        else if(name=="limits")limits();else if(name=="root_profile")rootProfile();else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
