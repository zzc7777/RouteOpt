// Independent v4 full-route MIP is the integer oracle, never filtered by production cuts.
#include "cut_test_support.hpp"
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "cut_dynamic_audit.hpp"
#include "solver.hpp"
#include "node_cg_internal.hpp"
#include <iostream>
#include <limits>
using namespace CutTest;
namespace {
constexpr CutMode modes[]{CutMode::Off,CutMode::Rcc,CutMode::LmSrc,CutMode::Both};
std::size_t bpCalls{},submitted{},inherited{},ngChanges{},highCuts{},weightedCuts{};
void verified(const StageProblem& s,const BpResult& r,const MipReferenceResult& expected) {
    check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
    if(expected.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(r.status==BpStatus::Optimal,r.message);
    check(r.incumbent && r.lowerBound && r.upperBound,"missing certified integer result");
    close(*r.upperBound,*expected.routeCost);
    check(*r.lowerBound<=*expected.routeCost+1e-7,"invalid BP lower bound");
    // Independent route universe membership/cost and exact cover, not the production verifier.
    auto all=enumerateStage(s);std::map<int,int> coverage,starts;double cost=0;
    for(const auto& route:r.incumbent->routes){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& a){return a.route.startKey==route.startKey && a.route.customerSequence==route.customerSequence;});
        check(it!=all.routes().end(),"witness absent from independent elementary universe");cost+=it->cost;
        for(int id:route.customerSequence)++coverage[id];if(route.startKey)++starts[route.startKey];}
    for(const auto& c:s.customers)check(coverage[c.id]==1,"customer coverage");
    for(const auto& k:s.externalStarts)check(starts[k.startKey]==1,"external coverage");close(cost,*expected.routeCost);
}
double fullCutLp(const StageProblem& s,const RootCgResult& result) {
    // Elementary sibling fixture: independent full-route matrix and independent cut coefficients.
    check(!result.ng,"sibling LP oracle is elementary only");
    struct Owner{RouteOpt::Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}} owner;
    auto api=[](int n){check(n==0,"full-cut LP API failure");};auto& solver=owner.s;
    api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));api(solver.setEnvTimeLimit(30));
    api(solver.newModel("sibling_independent_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    std::vector<double> rhsValues(s.customers.size()+s.externalStarts.size(),1);
    std::vector<char> senses(rhsValues.size(),'E');
    if(result.cuts)for(const auto& c:result.cuts->definitions){rhsValues.push_back(c.rhs);senses.push_back('L');}
    std::vector<int> zeros(rhsValues.size());
    api(solver.addConstraints(int(zeros.size()),0,zeros.data(),nullptr,nullptr,senses.data(),rhsValues.data(),nullptr));
    std::vector<int> beg,ind;std::vector<double> val,cost;
    for(const auto& r:universe(s,result.context,nullptr)) {
        beg.push_back(int(ind.size()));cost.push_back(r.cost);int row=0;
        auto add=[&](int x){if(x){ind.push_back(row);val.push_back(x);}++row;};
        for(const auto& c:s.customers)add(covers(r.route,c.id));
        for(const auto& k:s.externalStarts)add(r.route.startKey==k.startKey);
        if(result.cuts)for(const auto& c:result.cuts->definitions)add(oracleCut(r.route,*result.cuts,c));
    }
    std::vector<double> lo(cost.size()),hi(cost.size(),RouteOpt::SOLVER_INFINITY);
    api(solver.addVars(int(cost.size()),int(ind.size()),beg.data(),ind.data(),val.data(),cost.data(),lo.data(),hi.data(),nullptr,nullptr));
    api(solver.optimize());int raw=0;api(solver.getStatus(&raw));
    check(RouteOpt::Solver::classifyStatus(raw,false).termination==RouteOpt::SolverTermination::Optimal,"full-cut LP not optimal");
    double objective=0;api(solver.getObjVal(&objective));return objective;
}
void fixtures() {
    auto s=fractional();auto expected=solveFullMip(enumerateStage(s));
    for(auto strategy:strategies)for(auto backend:backends)for(auto mode:modes)for(auto scope:{CutScope::RootOnly,CutScope::EveryNode}) {
        BpOptions o(strategy,backend);o.nodeCg.cuts.mode=mode;o.nodeCg.cuts.scope=scope;
        auto r=DVRP_BpController{}.solve(s,o);verified(s,r,expected);
        if(mode==CutMode::Off)check(r.cutStatistics.calls==0,"off did separation");
        else {check(r.cutStatistics.rounds>0,"automatic cut not submitted");close(*r.nodes[0].lpObjective,40);}
    }
}
void random() {
    std::mt19937 rng(20261118);
    for(int trial=0;trial<100;++trial) {
        auto s=randomStage(rng,trial);const auto expected=solveFullMip(enumerateStage(s));
        for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})for(auto mode:modes) {
            BpOptions o(strategy,backend);o.nodeCg.cuts.mode=mode;
            o.nodeCg.cuts.scope=trial%2?CutScope::RootOnly:CutScope::EveryNode;
            o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1+trial%2;
            try {auto r=DVRP_BpController{}.solve(s,o);++bpCalls;verified(s,r,expected);
                submitted+=r.cutStatistics.rounds;inherited+=r.cutStatistics.inherited;
                ngChanges+=r.ngAugmentations+r.ngMandatoryAugmentations;
                if(backend==PricingBackend::PlainLabeling)check(!r.pricingStatistics.graphBuilds,"plain built bucket graph");
                for(const auto& n:r.nodes){check(n.cutStatistics.rounds<=o.nodeCg.cuts.maxRounds && n.cutStatistics.work<=o.nodeCg.cuts.maxWorkPerNode,"per-node quota reset");
                    if(n.cuts)for(const auto& cut:n.cuts->definitions)if(cut.family==RouteOpt::Cuts::CutFamily::LmSrc){
                        highCuts+=cut.customers.size()>3;weightedCuts+=cut.denominator!=2 || std::any_of(cut.multipliers.begin(),cut.multipliers.end(),[](int v){return v>1;});}
                    if(o.nodeCg.cuts.scope==CutScope::RootOnly && n.depth)check(n.cutRounds.empty(),"RootOnly separated child");
                    if(n.parentId && n.cgStatus){auto it=std::find_if(r.nodes.begin(),r.nodes.end(),[&](const auto& p){return p.context.nodeId==*n.parentId;});
                        check(it!=r.nodes.end() && n.inheritedCuts==it->cuts,"lost parent cut snapshot");}}
            }catch(const std::exception& e){save(s,trial,e.what());throw std::runtime_error("trial="+std::to_string(trial)+" mode="+std::to_string(int(mode))+" ng="+std::to_string(ng)+" "+e.what());}
        }
    }
    check(bpCalls==6400,"random matrix size");
}
void boundaries() {
    for(auto mode:modes) {
        BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);o.nodeCg.cuts.mode=mode;
        auto s=sample();s.customers.clear();verified(s,DVRP_BpController{}.solve(s,o),solveFullMip(enumerateStage(s)));
        s.externalStarts.clear();verified(s,DVRP_BpController{}.solve(s,o),solveFullMip(enumerateStage(s)));
        s=sample();s.customers.resize(1);verified(s,DVRP_BpController{}.solve(s,o),solveFullMip(enumerateStage(s)));
        s.customers[0].dueDate=0;auto r=DVRP_BpController{}.solve(s,o);verified(s,r,solveFullMip(enumerateStage(s)));
        check(!r.cutStatistics.calls,"separator saw Phase-I artificial mass");
        o.strategy=BranchStrategy::RyanFoster;check(DVRP_BpController{}.solve(fractional(),o).status==(mode==CutMode::Off?BpStatus::Optimal:BpStatus::Error),"RF cut policy");
    }
}
void inheritance() {
    // Search a fixed deterministic stream for an actual fractional node AFTER adding a cut.
    // Save the first witness so this case is not satisfied just by an unused payload field.
    std::mt19937 rng(20261121);std::optional<StageProblem> fixture;
    for(int t=0;t<4000 && !fixture;++t) {
        auto s=sample();s.customers.clear();s.externalStarts.clear();s.originStart.remainingCapacity=3;
        for(int j=0;j<5;++j)s.customers.push_back({3+j*7,{double(5+rng()%10),double(rng()%10)},1,0,90,0});
        for(int j=0;j<2;++j)s.externalStarts.push_back({3+j*19,StartKind::External,70+j,{double(rng()%12),double(rng()%8)},double(rng()%12),double(1+rng()%3)});
        BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);o.nodeCg.cuts.mode=CutMode::LmSrc;
        o.nodeCg.cuts.maxRounds=1;o.nodeCg.cuts.maxUpdatesPerRound=1;
        auto r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::Optimal,r.message);
        if(r.cutStatistics.inherited){fixture=s;std::cout<<"inheritance_fixture_trial="<<t<<'\n';}
    }
    check(fixture.has_value(),"no actual inherited cut exercised");const auto& s=*fixture;auto expected=solveFullMip(enumerateStage(s));
    std::size_t inheritedNodes=0,childUpdates=0;
    for(auto strategy:strategies)for(auto backend:backends)for(auto scope:{CutScope::RootOnly,CutScope::EveryNode})for(bool ng:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.cuts.mode=CutMode::LmSrc;o.nodeCg.cuts.scope=scope;
        // This legacy test asserts append-only memory inheritance; A02 has separate lifecycle tests.
        o.nodeCg.cuts.management.enabled=false;
        o.nodeCg.cuts.maxRounds=1;o.nodeCg.cuts.maxUpdatesPerRound=1;o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;
        auto r=DVRP_BpController{}.solve(s,o);verified(s,r,expected);
        for(const auto& n:r.nodes)if(n.parentId && n.cgStatus) {
            auto parent=std::find_if(r.nodes.begin(),r.nodes.end(),[&](const auto& p){return p.context.nodeId==*n.parentId;});
            check(parent!=r.nodes.end() && n.inheritedCuts==parent->cuts,"parent immutable state lost");
            if(n.inheritedCuts){++inheritedNodes;for(const auto& old:n.inheritedCuts->definitions) {
                check(n.cuts!=nullptr,"inherited cuts disabled");auto found=std::find_if(n.cuts->definitions.begin(),n.cuts->definitions.end(),[&](const auto& v){return v.id==old.id;});
                check(found!=n.cuts->definitions.end() && std::includes(found->memory.begin(),found->memory.end(),old.memory.begin(),old.memory.end()),"inherited cut shrunk/deleted");}}
            if(scope==CutScope::RootOnly)check(n.cutRounds.empty() && n.cuts==n.inheritedCuts,"RootOnly modified child state");
            else childUpdates+=n.cutStatistics.rounds;
        }
    }
    check(inheritedNodes>0,"cut inheritance not exercised");
    check(childUpdates>0,"EveryNode did not add a child cut");
    // One shared session; children are solved left/right/left and right/left, warm and cold.
    StageSolveSession session(s);NodeState root{{0,BranchStrategy::StartDirectedArc,{}}};
    RootCgOptions o(PricingBackend::BucketGraph);o.cuts.mode=CutMode::LmSrc;o.cuts.scope=CutScope::EveryNode;
    o.cuts.maxRounds=1;o.cuts.maxUpdatesPerRound=1;
    auto parent=DVRP_NodeSolver{}.solve(session,root,o);check(parent.status==RootCgStatus::LpConverged && parent.cuts,parent.message);
    check(std::any_of(parent.iterations.begin(),parent.iterations.end(),[](const auto& it){
        return it.pricingStatistics && it.pricingWork==RootPricingWork::CutRank1;
    }),"ordinary lm-SRC batch was not counted as Rank-1 pricing");
    auto choice=selectCandidate(s,parent.context,parent.snapshot->lp,parent.snapshot->columns);
    check(choice.status==BranchSelectionStatus::CandidateFound,"fixture root must branch");
    auto children=makeChildren(s,parent.context,choice,7,8);const auto old=parent.cuts->definitions;std::map<int,double> values;
    for(bool automatic:{true,false})for(int side:{0,1,0,1,0})for(bool warm:{false,true}) {
        o.cuts.mode=automatic?CutMode::LmSrc:CutMode::Off;
        NodeState node{side?children.second:children.first,warm?parent.inheritableRoutes:std::vector<RouteId>{},parent.ng,parent.cuts,1};
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        close(*r.snapshot->lp.objective,fullCutLp(s,r));
        // New cuts may differ under degenerate LPs. Compare cold/warm values only with SAME cuts.
        if(!automatic){check(r.cuts==parent.cuts,"off lost inherited cuts");auto [it,inserted]=values.emplace(side,*r.snapshot->lp.objective);if(!inserted)close(*r.snapshot->lp.objective,it->second);}
        check(parent.cuts->definitions.size()==old.size(),"child appended to parent state");
        for(std::size_t i=0;i<old.size();++i)check(parent.cuts->definitions[i].memory==old[i].memory,"child enlarged parent memory");
    }
    std::cout<<"inherited_nodes="<<inheritedNodes<<" child_updates="<<childUpdates<<'\n';
}
void limits() {
    auto s=fractional();const auto expected=solveFullMip(enumerateStage(s));
    BpOptions base(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);base.nodeCg.cuts.mode=CutMode::Both;
    for(int kind=0;kind<9;++kind){auto o=base;
        if(kind==0)o.nodeCg.cuts.maxRounds=0;
        if(kind==1)o.nodeCg.cuts.maxUpdatesPerRound=0;
        if(kind==2)o.nodeCg.cuts.maxWorkPerNode=0;
        if(kind==3)o.nodeCg.cuts.maxWorkPerNode=1;
        if(kind==4)o.nodeCg.cuts.rcc.maxActiveCuts=o.nodeCg.cuts.lm.maxActiveCuts=0;
        if(kind==5){o.nodeCg.cuts.mode=CutMode::LmSrc;o.nodeCg.cuts.lm.maxMemory=1;}
        if(kind==6)o.nodeCg.cuts.maxRounds=1;
        if(kind==7)o.nodeCg.cuts.maxUpdatesPerRound=1;
        if(kind==8)o.inheritParentRoutes=false;
        auto r=DVRP_BpController{}.solve(s,o);verified(s,r,expected);
        for(const auto& n:r.nodes)check(n.cutStatistics.work<=o.nodeCg.cuts.maxWorkPerNode,"work quota overflow");
        if(kind<=5)check(r.cutStatistics.rounds==0,"soft limit still submitted cut");
    }
    for(int kind=0;kind<7;++kind){auto o=base;
        if(kind==0)o.timeLimitSeconds=0;
        if(kind==1)o.nodeCg.maxIterations=0;
        if(kind==2)o.nodeCg.pricing.maxLabels=0;
        if(kind==3)o.maxNodes=0;
        if(kind==4)o.maxCatalogRoutes=0;
        if(kind==5){o.nodeCg.pricing.backend=PricingBackend::BucketGraph;o.nodeCg.pricing.maxGraphNodes=0;}
        if(kind==6)o.nodeCg.cuts.maxLibraryBytes=0;
        auto r=DVRP_BpController{}.solve(s,o);check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"hard failure claimed proof");
        if(r.lowerBound)check(*r.lowerBound<=*expected.routeCost+1e-7,"interrupted bound invalid");
        verified(s,DVRP_BpController{}.solve(s,base),expected);
    }
    // Deterministic interruption AFTER the first committed cut but BEFORE repricing.
    RootCgOptions o(PricingBackend::PlainLabeling);o.cuts.mode=CutMode::LmSrc;
    auto done=DVRP_RootCgController{}.solve(s,o);check(done.status==RootCgStatus::LpConverged,done.message);
    BpDetail::validateConverged(s,done);
    for(int kind=0;kind<4;++kind) {
        auto stale=done;auto copy=std::make_shared<const CutState>(*done.cuts);
        if(kind==0)stale.cuts=copy;
        if(kind==1)stale.snapshot->lp.cuts=copy;
        if(kind==2)stale.snapshot->bound->cuts=copy;
        if(kind==3)stale.snapshot->lp.duals->cuts=copy;
        bool refused=false;try{BpDetail::validateConverged(s,stale);}catch(const std::exception&){refused=true;}
        check(refused,"same revision foreign cut snapshot accepted at BP boundary");
    }
    auto it=std::find_if(done.iterations.begin(),done.iterations.end(),[](const auto& l){return l.action=="commit cuts and rebuild Phase-I";});
    check(it!=done.iterations.end(),"no committed cut iteration");o.maxIterations=it->iteration;
    auto stopped=DVRP_RootCgController{}.solve(s,o);check(stopped.status==RootCgStatus::IterationLimit && !stopped.snapshot && stopped.cuts,"stale closed snapshot survived commit");
    check(stopped.retainedLowerBound && *stopped.retainedLowerBound<=40,"valid scalar lost");
}
void budgetScheduling() {
    namespace Cuts=RouteOpt::Cuts;
    const auto s=fractional();const auto expected=solveFullMip(enumerateStage(s));
    for(auto strategy:strategies)for(auto backend:backends) {
        BpOptions o(strategy,backend);o.nodeCg.cuts.mode=CutMode::Both;
        // The first family deliberately reaches a SOFT quota, not a hard failure.
        o.nodeCg.cuts.rcc.maxCandidates=0;
        auto r=DVRP_BpController{}.solve(s,o);verified(s,r,expected);
        check(r.cutStatistics.newLm>0 && r.cutStatistics.softStops>0,"RCC soft stop starved lm");
        const auto& records=r.nodes.front().cutRounds;
        check(records.size()>=2 && records[0].family==Cuts::CutFamily::Rcc && records[0].status==Cuts::SeparationStatus::SoftLimit &&
            records[1].family==Cuts::CutFamily::LmSrc && records[1].updates>0,"family fallback not connected");
    }
    std::size_t fallback=0,committed=0;
    for(std::size_t cap=100;cap<=3000;cap+=50) {
        RootCgOptions o(PricingBackend::PlainLabeling);o.cuts.mode=CutMode::Both;o.cuts.maxWorkPerNode=cap;
        auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::LpConverged,r.message);
        check(r.cutStatistics.work<=cap && r.cutStatistics.rounds<=o.cuts.maxRounds,"node budget reset/overflow");
        check(r.snapshot->bound->lowerBound<=*expected.routeCost+1e-7,"budgeted cuts invalid bound");
        if(r.cutRounds.size()>=2 && r.cutRounds[0].status==Cuts::SeparationStatus::SoftLimit && r.cutRounds[1].family==Cuts::CutFamily::LmSrc)++fallback;
        if(r.cutStatistics.newLm)++committed;
        for(const auto& rec:r.cutRounds){
            check(rec.work==rec.planningWork+rec.discoveryWork+rec.commitWork,"cut work ledger lost planning/discovery/commit");
            if(rec.updates){check(rec.newRevision>rec.oldRevision && Cuts::usableLmBatch(rec.status),"commit without verified status/revision");
                if(rec.family==Cuts::CutFamily::LmSrc)check(rec.commitWork<=rec.commitReserve,"structural reserve too small");}}
    }
    std::cout<<"budget_samples=59 fallback="<<fallback<<" lm_commits="<<committed<<'\n';
    check(fallback>0 && committed>0,"actual work-cap fallback/commit never exercised");
}
void dynamic() {
    using Input=std::vector<std::vector<double>>;
    const Input three{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    const Input clustered{{0,0,0,0,0,1000,0,0},{1,10,0,1,0,900,20,0},{2,10,0,1,0,900,20,0},{3,10,0,1,0,900,20,0},{4,12,0,1,0,900,0,5},{5,14,0,1,0,900,0,15}};
    for(int example=0;example<2;++example)for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})for(auto mode:modes) {
        const auto& data=example?clustered:three;const double cap=example?2:100;
        BpOptions o(strategy,backend);o.nodeCg.cuts.mode=mode;o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;
        std::size_t calls=0,rounds=0;
        auto run=SimulationDetail::runWithSolver(DynamicController(data,cap),o,[&](const StageProblem& stage,const BpOptions& options){
            auto r=DVRP_BpController{}.solve(stage,options);verified(stage,r,solveFullMip(enumerateStage(stage)));++calls;rounds+=r.cutStatistics.rounds;
            check(r.nodes.front().inheritedCuts==nullptr,"cross-stage cuts reused");return r;});
        check(run.status==SimulationStatus::Completed && calls==3,run.message);
        auditDynamic(data,cap,run);
        if(!example)close(run.finalState.cumulativeActualDistance,28);
        if(example && mode!=CutMode::Off)check(rounds>0,"dynamic did not exercise cuts");
        // Replay committed routes in a fresh state machine, and independently check each phase by MIP above.
        DynamicController replay(data,cap);
        for(const auto& record:run.stages){replay.acceptSolution(record.solution);if(auto next=replay.nextEventTime())replay.advanceTo(*next);else replay.finish();}
        close(replay.state().cumulativeActualDistance,run.finalState.cumulativeActualDistance);
    }
}
enum class ScheduleCase { RccCloses, LmOnly, RccToLm };
void routeoptCutPath(ScheduleCase scenario) {
    using RouteOpt::Cuts::CutFamily;
    using RouteOpt::Cuts::SeparationStatus;
    auto s=fractional();
    if(scenario==ScheduleCase::RccToLm) {
        // Q covers all three demands: no subset needs a second vehicle by capacity.
        // At the shared location service can start at 10 and 20, but not 30.
        // The time windows alone exclude triples, so the half-pair LP violates 3-SRC.
        s.originStart.remainingCapacity=3;
        for(auto& c:s.customers){c.serviceTime=10;c.dueDate=25;}
    }
    const auto all=enumerateStage(s);
    const auto lp=solveFullLp(all);
    const auto oracle=solveFullMip(all);
    check(lp.status==LpReferenceStatus::Optimal && lp.routeCost,lp.message);
    check(oracle.solution.status==SolveStatus::Optimal && oracle.routeCost,"missing integer oracle");
    close(*lp.routeCost,30);close(*oracle.routeCost,40);
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true})for(bool inPlace:{false,true}) {
        std::cerr<<"cut path: strategy="<<int(strategy)<<" backend="<<int(backend)
                 <<" ng="<<ng<<" in_place="<<inPlace<<'\n';
        BpOptions o(strategy,backend);
        o.nodeCg.cuts.mode=scenario==ScheduleCase::LmOnly?CutMode::LmSrc:CutMode::Both;
        o.nodeCg.cuts.scope=CutScope::EveryNode;
        o.nodeCg.cuts.routeoptSchedule=true;o.nodeCg.inPlaceDomainUpdates=inPlace;
        // Legacy work/round caps are deliberately zero: these are not the new
        // scheduler's stopping criterion. Hard stage/library limits still apply.
        o.nodeCg.cuts.maxRounds=o.nodeCg.cuts.maxWorkPerNode=0;
        o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;o.nodeCg.ng.adaptive.enabled=ng;
        const auto r=DVRP_BpController{}.solve(s,o);verified(s,r,oracle);
        check(r.nodes.size()==1 && r.nodes.front().lpObjective,"cut did not close the root");
        const auto& root=r.nodes.front();
        const auto& rounds=root.cutRounds;
        const auto& stats=root.cutStatistics;
        check(stats.stopReason==CutStopReason::IntegerGapClosed,"cut loop missed integer closure");
        close(*root.lpObjective,*oracle.routeCost);close(*r.lowerBound,*oracle.routeCost);
        check(!rounds.empty(),"cut scheduler never attempted separation");
        const auto work=scenario==ScheduleCase::RccCloses?RootPricingWork::CutRcc:RootPricingWork::CutRank1;
        check(std::any_of(root.iterations.begin(),root.iterations.end(),[work](const auto& it){
            return it.pricingStatistics && it.pricingWork==work;
        }),"missing pricing in the expected RouteOpt separation phase");
        if(scenario==ScheduleCase::RccCloses) {
            // With Q=2, RCC already removes the same half-pair solution as 3-SRC.
            check(rounds.size()==1 && rounds.front().family==CutFamily::Rcc &&
                  stats.newRcc>0 && stats.newLm==0,"expected RCC closure before Rank-1");
        } else {
            check(stats.newRcc==0 && stats.newLm>0,"expected an actual lm-SRC update");
            if(scenario==ScheduleCase::LmOnly) {
                check(rounds.size()==1 && rounds.front().family==CutFamily::LmSrc,
                      "lm-only schedule attempted another family");
            } else {
                const auto& first=rounds.front();
                check(first.family==CutFamily::Rcc && first.status==SeparationStatus::Complete &&
                      first.candidateCount==0 && first.updates==0,"expected a natural empty RCC round");
                check(rounds.back().family==CutFamily::LmSrc && rounds.back().oldRevision==first.oldRevision,
                      "empty RCC round did not transition to Rank-1 on the same LP");
            }
        }
        const auto& applied=rounds.back();
        check(applied.updates && applied.boundBefore && applied.boundAfter,"missing certified cut gain");
        close(*applied.boundBefore,*lp.routeCost);close(*applied.boundAfter,*oracle.routeCost);
        if(inPlace)check(r.lpReuse.domainUpdates>0 && r.lpReuse.domainFallbacks==0,"ordinary cut updates cold-built/fell back");
        else check(r.lpReuse.domainUpdates==0,"cold control used in-place updates");
        ++bpCalls;submitted+=stats.rounds;
    }
}
void routeoptSchedule() {
    // Half-pairs with Q=2. A slack pair RCC is retired first. The next
    // separation sees the *new* optimum, not the pricing certificate of the
    // old LP. If Q=3 the time window leaves the LP fractional without a new RCC.
    for(bool add:{true,false})for(bool inPlace:{true,false}) {
        auto instance=fractional();
        if(!add) {
            instance.originStart.remainingCapacity=3;
            for(auto& c:instance.customers){c.serviceTime=10;c.dueDate=25;}
        }
        auto solve=[&](std::size_t limit) {
            StageSolveSession session(instance);NodeState node{{0,BranchStrategy::StartDirectedArc,{}}};
            node.cuts=session.withRccCuts({{3,5}});
            RootCgOptions o(PricingBackend::BucketGraph);
            o.routeoptSchedule=o.cuts.routeoptSchedule=true;o.inPlaceDomainUpdates=inPlace;
            o.cuts.mode=CutMode::Rcc;o.maxIterations=limit;
            return DVRP_NodeSolver{}.solve(session,node,o);
        };
        auto r=solve(300);
        check(r.cutStatistics.retiredRcc==1 && !r.cutRounds.empty(),r.message);
        const auto& first=r.cutRounds.front();
        check(bool(first.referenceBeforeRetirement)==inPlace,"wrong cut reference domain");
        if(inPlace)check(first.oldRevision==*first.referenceBeforeRetirement+1,"retirement origin lost");
        check(first.boundBefore.has_value(),"missing prior cut-loop reference");close(*first.boundBefore,30);
        const auto step=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& it){
            return it.action=="commit cuts on reoptimized retirement LP";
        });
        check((step!=r.iterations.end())==(add && inPlace),"unexpected submission at the retirement LP");
        if(add) {
            check(r.status==RootCgStatus::IntegerGapClosed && r.incumbent && r.retainedLowerBound,r.message);
            close(*r.retainedLowerBound,40);close(r.incumbent->routeCost,40);
            check(std::any_of(r.iterations.begin(),r.iterations.end(),[](const auto& it){
                return it.pricingStatistics && it.pricingWork==RootPricingWork::CutRcc;
            }),"RCC pricing attributed to an earlier domain");
            if(inPlace) {
                check(!step->bound && !step->pricingStatus && step->requestedLpMethod==RmpLpMethod::Dual,
                      "post-retirement LP masqueraded as a closed CG");
                auto stopped=solve(step->iteration);
                check(stopped.status==RootCgStatus::IterationLimit && stopped.retainedLowerBound &&
                      !stopped.snapshot && stopped.cutLoop.pendingCuts && !stopped.cutRounds.front().boundAfter &&
                      !stopped.cutRounds.front().pricedRevision,"unpriced submission leaked a proof");
                close(*stopped.retainedLowerBound,30);
            }
        } else {
            check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound &&
                  r.snapshot->bound->cuts==r.cuts && r.snapshot->lp.stamp==r.snapshot->bound->stamp &&
                  !r.cutLoop.pendingCuts && r.cuts->definitions.empty(),r.message);
            close(*r.snapshot->lp.objective,30);
            close(*r.snapshot->lp.objective,fullCutLp(instance,r));
        }
    }
    {
        NodeCgDetail::Rank1SupportHistory history;
        RmpLpResult lp;lp.lambda={1e-8,.0002,0.,.8};
        std::vector<RmpColumn> columns(4);
        for(int t=0;t<21;++t) {
            for(int i=0;i<4;++i)columns[i].route={0,{10*t+i}};
            NodeCgDetail::rememberRank1Support(history,lp,columns);
        }
        check(history.size()==20 && history.front().size()==2 &&
              history.front()[0].customerSequence==std::vector<int>{13} &&
              history.front()[1].customerSequence==std::vector<int>{11} &&
              history.back()[0].customerSequence==std::vector<int>{203},
              "wrong Rank-1 support cutoff, ordering or eviction");
    }
    const auto s=fractional();const auto oracle=solveFullMip(enumerateStage(s));
    check(oracle.solution.status==SolveStatus::Optimal && oracle.routeCost,"missing recovery oracle");
    // Deterministic per-call soft deadlines, NOT a claim about CPLEX timing.
    for(bool arc:{false,true}) {
        RootCgOptions o(PricingBackend::PlainLabeling);o.cuts.mode=CutMode::LmSrc;o.cuts.routeoptSchedule=true;
        o.cuts.nodeMemoryPricingSeconds=o.cuts.arcMemoryPricingSeconds=0;
        o.cuts.lm.memoryMode=arc?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
        auto r=DVRP_RootCgController{}.solve(s,o);
        check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->lp.objective,r.message);
        check(r.incumbent && r.incumbent->routeCost>=*oracle.routeCost-1e-6,"cut recovery lost physical witness");
        const auto applied=std::find_if(r.cutRounds.begin(),r.cutRounds.end(),[](const auto& row){return row.updates>0;});
        check(applied!=r.cutRounds.end() && applied->logicalRound==1 && !r.cutLoop.pendingCuts,"missing finalized cut batch");
        if(arc) {
            check(applied->rolledBack && !applied->boundAfter && !applied->pricedRevision,"rollback counted as gain");
            check(r.cutStatistics.roundRollbacks==1 && r.cutStatistics.stopReason==CutStopReason::CutRoundRollback,"arc soft stop did not restore checkpoint");
            check(r.snapshot && r.snapshot->bound && r.snapshot->bound->stamp==r.snapshot->lp.stamp,"rollback reused stale proof");
            close(*r.snapshot->lp.objective,30);
        } else {
            check(r.cutStatistics.arcConversions==1,"node soft stop did not convert memory");
            check(r.cuts && std::all_of(r.cuts->definitions.begin(),r.cuts->definitions.end(),[](const auto& c){
                return c.family!=RouteOpt::Cuts::CutFamily::LmSrc || c.memoryMode==RouteOpt::Cuts::LmMemoryMode::Arc;}),"half-converted cut state");
            close(*r.snapshot->lp.objective,40);
            check(!applied->rolledBack && applied->resetBaseline && applied->pricedRevision==r.cuts->revision &&
                applied->boundAfter && *applied->pricedRevision>applied->newRevision,"conversion lost repricing evidence");
            // Re-use a real certified LP to exercise a two-family commit with
            // a slack-drop transition. Revision equality alone is insufficient.
            const auto& lp=r.snapshot->lp;
            auto submitted=std::make_shared<CutState>(*r.cuts);
            r.cutLoop=CutLoopState{};
            r.cutLoop.rank1Phase=true;r.cutLoop.pendingCuts=submitted;
            r.cutRounds.assign(2,CutRoundRecord{});
            r.cutRounds.back().family=RouteOpt::Cuts::CutFamily::LmSrc;
            for(auto& row:r.cutRounds){row.updates=1;row.boundBefore=39.86;row.logicalRound=1;}
            bool rejected=false;
            try{NodeCgDetail::finishCutBatch(r,lp,41.);}
            catch(const std::runtime_error&){rejected=true;}
            check(rejected && !r.cutRounds.front().boundAfter,"same revision from another domain accepted");
            NodeCgDetail::followCutBatch(r,submitted,r.cuts);
            NodeCgDetail::finishCutBatch(r,lp,44.);
            for(const auto& row:r.cutRounds)
                check(row.boundAfter==r.snapshot->bound->lowerBound && row.pricedRevision==r.cuts->revision,
                      "not all submitted families received the certified gain");
            check(!r.cutLoop.pendingCuts,"batch still pending after closure");
            NodeCgDetail::finishCutBatch(r,lp,44.);
            check(!r.cutLoop.stopped && r.cutLoop.tailCounter==1,"repeated the tail-off observation");
        }
        close(*r.snapshot->lp.objective,fullCutLp(s,r));
    }
    CutLoopState state;state.rank1Phase=false;
    check(NodeCgDetail::routeoptCutTailOff(state,10,10.01,1,{20})==CutStopReason::None && state.rank1Phase,"RCC tail did not enter Rank-1 phase");
    check(NodeCgDetail::routeoptCutTailOff(state,10,10.01,1,{20})==CutStopReason::BoundTailOff && state.stopped,"Rank-1 tail did not stop");
}
void rootSchedule() {
    const auto stage=fractional();const auto oracle=solveFullMip(enumerateStage(stage));
    std::size_t checked=0;
    for(auto strategy:strategies)for(auto backend:backends)for(bool ng:{false,true}) {
        BpOptions o(strategy,backend);o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;
        o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1;
        o.nodeCg.cuts.rootSchedule.enabled=true;o.nodeCg.cuts.rootSchedule.maxLmStatesPerCustomer=2;
        auto r=DVRP_BpController{}.solve(stage,o);verified(stage,r,oracle);
        check(r.nodes.front().cutStatistics.rootScheduleUsed,"root profile not connected");
        check(r.nodes.front().cutStatistics.rounds>0,"root profile never submitted a cut");
        for(const auto& node:r.nodes) {
            if(node.depth)check(!node.cutStatistics.rootScheduleUsed,"root profile leaked to descendant");
            for(const auto& rec:node.cutRounds) {
                check(rec.work==rec.planningWork+rec.discoveryWork+rec.commitWork,"root profile work ledger");
                if(rec.updates){check(rec.boundBefore && rec.boundAfter && rec.repricingSeconds,"missing closed repricing observation");
                    check(*rec.boundAfter<=*oracle.routeCost+1e-6,"cut telemetry is not a valid bound");}
                if(rec.family==RouteOpt::Cuts::CutFamily::LmSrc && rec.updates)
                    check(rec.commitWork<=rec.commitReserve,"state quota commit reserve too small");
            }
        }
        ++checked;
    }
    // Deterministic policy stops affect cut strengthening, never LP proof status.
    for(int kind=0;kind<3;++kind) {
        RootCgOptions o(PricingBackend::PlainLabeling);o.cuts.mode=CutMode::LmSrc;
        auto& p=o.cuts.rootSchedule;p.enabled=true;p.minimumRounds=1;p.stagnantRounds=1;
        CutStopReason reason=CutStopReason::None;
        if(kind==0){p.maxRounds=1;reason=CutStopReason::RoundLimit;}
        if(kind==1){p.maxWorkPerNode=0;reason=CutStopReason::WorkLimit;}
        if(kind==2){p.maxUpdatesPerRound=0;reason=CutStopReason::UpdatesDisabled;}
        auto r=DVRP_RootCgController{}.solve(stage,o);
        check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound,r.message);
        check(r.cutStatistics.stopReason==reason,"wrong root cut stop reason");
        check(r.snapshot->bound->lowerBound<=*oracle.routeCost+1e-6,"stopped schedule invalidates lower bound");
    }
    // Replay an actually closed cut snapshot to isolate scheduling from finding
    // an integer solution. No fabricated LP values or cut coefficients.
    StageSolveSession session(stage);NodeState root{{0,BranchStrategy::StartDirectedArc,{}}};
    RootCgOptions first(PricingBackend::PlainLabeling);first.cuts.mode=CutMode::LmSrc;first.cuts.maxRounds=1;
    const auto completed=DVRP_NodeSolver{}.solve(session,root,first);
    check(completed.status==RootCgStatus::LpConverged && completed.incumbent,"policy snapshot did not close");
    for(int kind=0;kind<4;++kind) {
        auto result=completed;auto o=first.cuts;o.rootSchedule.enabled=true;
        auto& p=o.rootSchedule;p.minimumRounds=1;p.stagnantRounds=1;
        double abs=1e-6,rel=1e-8;CutStopReason expected=CutStopReason::IntegerGapClosed;
        if(kind==0){result.incumbent.reset();p.minimumRelativeGain=1;expected=CutStopReason::BoundTailOff;}
        if(kind==1){result.incumbent.reset();p.maxRepricingSeconds=0;expected=CutStopReason::RepricingCost;}
        if(kind==3){abs=rel=0;p.minimumRelativeGain=1;expected=CutStopReason::BoundTailOff;
            check(result.snapshot->bound->lowerBound<result.incumbent->routeCost,"zero-tolerance fixture lacks a rounding guard");}
        auto next=NodeCgDetail::nextCuts(session,result.snapshot->lp,result.snapshot->columns,o,
            NodeCgDetail::Clock::now()+std::chrono::seconds(30),result,abs,rel);
        check(!next && result.cutStatistics.stopReason==expected,"tail-off/verified integer/tolerance policy mismatch");
        check(result.snapshot->bound->lowerBound==completed.snapshot->bound->lowerBound,"scheduler modified proof");
    }
    RootCgOptions bad(PricingBackend::PlainLabeling);bad.cuts.mode=CutMode::Both;bad.cuts.rootSchedule.enabled=true;
    bad.cuts.rootSchedule.minimumRelativeGain=std::numeric_limits<double>::quiet_NaN();
    check(DVRP_RootCgController{}.solve(stage,bad).status==RootCgStatus::Error,"invalid root policy accepted");
    // Legacy explicitly remains identical with root options present but disabled.
    RootCgOptions legacy(PricingBackend::PlainLabeling);legacy.cuts.mode=CutMode::Both;
    auto a=DVRP_RootCgController{}.solve(stage,legacy);legacy.cuts.rootSchedule.maxRounds=0;
    auto b=DVRP_RootCgController{}.solve(stage,legacy);
    check(a.status==b.status && a.cutStatistics.work==b.cutStatistics.work && a.cutStatistics.rounds==b.cutStatistics.rounds,"disabled profile changed legacy work");
    close(*a.snapshot->lp.objective,*b.snapshot->lp.objective);
    std::cout<<"root_schedule_bp_checks="<<checked<<" stop_checks=7\n";
}
void stoppedDynamic() {
    std::vector<std::vector<double>> data{{0,0,0,0,0,1000,0,0},{1,10,0,1,0,900,20,0},{2,10,0,1,0,900,20,0},{3,10,0,1,0,900,20,0},{4,12,0,1,0,900,0,5}};
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);o.nodeCg.cuts.mode=CutMode::LmSrc;
    for(bool keep:{false,true}) {
        auto r=SimulationDetail::runWithSolver(DynamicController(data,2),o,[&](const StageProblem& s,const BpOptions& options){
            auto b=DVRP_BpController{}.solve(s,options);check(b.status==BpStatus::Optimal,b.message);
            check(b.cutStatistics.rounds>0,"forced timeout must follow actual cut work");b.status=BpStatus::TimeLimit;
            if(!keep){b.incumbent.reset();b.upperBound.reset();b.totalUpperBound.reset();b.absoluteGap.reset();b.relativeGap.reset();}return b;});
        check(r.status==SimulationStatus::StoppedTimeLimit && r.stoppedBp && r.stoppedBp->status==BpStatus::TimeLimit,"timeout policy");
        close(r.finalState.cumulativeActualDistance,0);check(r.finalState.servedCustomerIds.empty(),"failed stage partially executed");
        if(keep)check(r.stoppedBp->incumbent.has_value(),"incumbent dropped");
    }
    auto broken=o;broken.nodeCg.cuts.maxLibraryBytes=0;broken.nodeCg.cuts.mode=CutMode::Rcc;
    auto r=DVRP_SimulationController{}.run(DynamicController(data,2),broken);
    check(r.status==SimulationStatus::StoppedError && r.stoppedByBp==BpStatus::ResourceLimit,"real separation resource failure not propagated");
    close(r.finalState.cumulativeActualDistance,0);
}
int dynamicPerformance(int argc,char** argv) {
    check(argc==9,"performance-dynamic input n seconds plain|bucket off|rcc|lm|both root|tree log");
    std::ifstream in(argv[2]);check(bool(in),"dynamic input missing");const auto n=std::stoul(argv[3]);check(n>0&&n<=100,"prefix guard");
    std::vector<std::vector<double>> data;double capacity=0;std::string line;
    while(std::getline(in,line)){std::istringstream row(line);std::vector<double> v;double x;while(row>>x)v.push_back(x);
        if(v.size()==2)capacity=v[1];else if(v.size()==8&&v[0]<=n)data.push_back(v);}
    check(data.size()==n+1,"missing prefix");
    BpOptions o(BranchStrategy::StartDirectedArc,std::string(argv[5])=="plain"?PricingBackend::PlainLabeling:PricingBackend::BucketGraph);
    o.timeLimitSeconds=o.nodeCg.timeLimitSeconds=o.nodeCg.rmp.timeLimitSeconds=o.nodeCg.pricing.timeLimitSeconds=std::stod(argv[4]);
    o.nodeCg.ng.enabled=true;const std::string mode=argv[6],scope=argv[7];
    check(mode=="off"||mode=="rcc"||mode=="lm"||mode=="both","cut mode");check(scope=="root"||scope=="tree","cut scope");
    o.nodeCg.cuts.mode=mode=="off"?CutMode::Off:mode=="rcc"?CutMode::Rcc:mode=="lm"?CutMode::LmSrc:CutMode::Both;
    o.nodeCg.cuts.scope=scope=="root"?CutScope::RootOnly:CutScope::EveryNode;
    std::ofstream log(argv[8]);check(bool(log),"dynamic log");
    auto r=DVRP_SimulationController{}.run(DynamicController(data,capacity,"c3_performance"),o,&log);
    if(r.status==SimulationStatus::Completed)auditDynamic(data,capacity,r);
    else check(r.status==SimulationStatus::StoppedTimeLimit||r.status==SimulationStatus::StoppedError,r.message);
    std::size_t ext=0;for(const auto& s:r.stages)ext=std::max(ext,s.problem.externalStarts.size());
    log<<"AUDIT status="<<simulationStatusName(r.status)<<" stages="<<r.stages.size()<<" max_external="<<ext<<" seconds="<<r.seconds
       <<" actual="<<r.finalState.cumulativeActualDistance<<" verified="<<(r.status==SimulationStatus::Completed)<<'\n';
    return r.status==SimulationStatus::Completed?0:4;
}
}
int main(int argc,char** argv){try{if(argc>1&&std::string(argv[1])=="performance-dynamic")return dynamicPerformance(argc,argv);check(argc==2,"case required");std::string name=argv[1];
    if(name=="routeopt_schedule_rcc")routeoptCutPath(ScheduleCase::RccCloses);
    else if(name=="routeopt_schedule_lm")routeoptCutPath(ScheduleCase::LmOnly);
    else if(name=="routeopt_schedule_transition")routeoptCutPath(ScheduleCase::RccToLm);
    else if(name=="routeopt_schedule")routeoptSchedule();
    else if(name=="fixtures")fixtures();else if(name=="random")random();else if(name=="boundaries")boundaries();else if(name=="limits")limits();else if(name=="dynamic")dynamic();else if(name=="inheritance")inheritance();else if(name=="stopped_dynamic")stoppedDynamic();else if(name=="budget")budgetScheduling();else if(name=="root_schedule")rootSchedule();else throw std::runtime_error("unknown case");
    std::cout<<"PASS "<<name<<" bp_calls="<<bpCalls<<" cut_rounds="<<submitted<<" inherited="<<inherited<<" ng_changes="<<ngChanges<<" high_cuts="<<highCuts<<" weighted_cuts="<<weightedCuts<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
