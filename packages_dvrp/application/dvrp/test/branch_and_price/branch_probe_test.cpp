// A09 application oracle. Branch predicates, full-route LP/MIP and physical
// replay are independent of production branch compilation and probe scoring.
#include "branch_probe.hpp"
#include "bp_controller.hpp"
#include "../cuts/cut_test_support.hpp"
#include "../cuts/cut_dynamic_audit.hpp"
#include "solver.hpp"
#include <array>
#include <iostream>
#include <sstream>
using namespace CutTest;
namespace Cuts=RouteOpt::Cuts;
namespace {
std::size_t bpCalls{},probeCalls{},samples{},completed{},incomplete{},witnesses{},lpAudits{},
    historyHits{},adaptations{},dynamicStages{},heuristicStops{},positivePools{};
constexpr BranchStrategy allStrategies[]{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,
    BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};

bool allowedIndependent(const StageRoute& r,const BranchContext& context) {
    if(context.strategy!=BranchStrategy::RyanFoster)return ArcOracle::allowed(r,context);
    auto contains=[&](RfElement e){return e.kind==RfElementKind::ExternalStart?r.startKey==e.key:
        std::find(r.customerSequence.begin(),r.customerSequence.end(),e.key)!=r.customerSequence.end();};
    for(const auto& d:context.decisions){const auto& rf=std::get<RfDecision>(d);
        const bool a=contains(rf.first),b=contains(rf.second);if(rf.together?a!=b:a&&b)return false;}
    return true;
}
BranchContext sideContext(const BranchContext& parent,const BranchCandidate& candidate,bool side) {
    auto context=parent;auto decision=candidate.decision;
    std::visit([&](auto& d){if constexpr(requires{d.together;})d.together=side;else d.use=side;},decision);
    context.decisions.push_back(std::move(decision));return context;
}
void auditWitness(const StageProblem& s,const IntegerWitness& witness) {
    check(witness.stageId==s.stageId,"foreign probe witness stage");
    auditRoutes(enumerateStage(s),witness.routes,witness.routeCost);
    for(const auto& route:witness.routes)check(allowedIndependent(route,witness.context),"probe witness violates independent branch predicate");
    close(witness.totalPlannedCost,witness.routeCost+s.fixedCostAfterTau);++witnesses;
}
std::vector<EnumeratedRoute> fullUniverse(const StageProblem& s,const BranchContext& context,
    const std::shared_ptr<const NgState>& ng) {
    if(ng)return walks(*ng,context);
    std::vector<EnumeratedRoute> routes;const auto all=enumerateStage(s);
    for(const auto& r:all.routes())if(allowedIndependent(r.route,context))routes.push_back(r);
    return routes;
}

// Independent master over the explicitly supplied pool. Every route/branch/cut
// coefficient is computed from original IDs, not an RMP/pricing helper.
std::optional<double> independentLp(const StageProblem& s,const BranchContext& context,
    const std::shared_ptr<const NgState>& ng,const std::shared_ptr<const CutState>& cuts,
    const std::vector<EnumeratedRoute>& supplied) {
    struct Owner {RouteOpt::Solver solver{};Owner(){solver.env=nullptr;solver.model=nullptr;}
        ~Owner(){if(solver.model)solver.freeModel();if(solver.env)solver.freeEnv();}} owner;
    auto api=[](int code){check(code==0,"independent probe LP API error");};auto& solver=owner.solver;
    api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvTimeLimit(30));api(solver.setEnvFeasibilityTol(1e-8,true));
    api(solver.newModel("a09_independent_pool_lp",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    api(solver.setModelSense(RouteOpt::SOLVER_MIN_SENSE));
    std::vector<double> rhs(s.customers.size()+s.externalStarts.size(),1);
    if(ng)for(const auto& d:context.decisions)rhs.push_back(std::get<ArcDecision>(d).use?1:0);
    std::vector<char> senses(rhs.size(),'E');
    if(cuts)for(const auto& c:cuts->definitions){rhs.push_back(c.rhs);senses.push_back('L');}
    if(rhs.empty())return 0;
    std::vector<int> zeros(rhs.size());
    api(solver.addConstraints(int(rhs.size()),0,zeros.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int> begin,indices;std::vector<double> values,cost;
    for(const auto& entry:supplied) {
        if(ng?!allowedWalk(entry.route,*ng,context):!allowedIndependent(entry.route,context))continue;
        begin.push_back(int(indices.size()));cost.push_back(entry.cost);int row=0;
        auto add=[&](int value){if(value){indices.push_back(row);values.push_back(value);}++row;};
        for(const auto& c:s.customers)add(covers(entry.route,c.id));
        for(const auto& start:s.externalStarts)add(entry.route.startKey==start.startKey);
        if(ng)for(const auto& d:context.decisions)add(coefficient(entry.route,std::get<ArcDecision>(d),context.strategy));
        if(cuts)for(const auto& cut:cuts->definitions)add(oracleCut(entry.route,*cuts,cut));
    }
    std::vector<double> lower(cost.size()),upper(cost.size(),RouteOpt::SOLVER_INFINITY);
    if(!cost.empty())api(solver.addVars(int(cost.size()),int(indices.size()),begin.data(),indices.data(),values.data(),
        cost.data(),lower.data(),upper.data(),nullptr,nullptr));
    api(solver.optimize());int raw=0;api(solver.getStatus(&raw));
    const auto termination=RouteOpt::Solver::classifyStatus(raw,false).termination;
    ++lpAudits;
    if(termination==RouteOpt::SolverTermination::Infeasible)return {};
    check(termination==RouteOpt::SolverTermination::Optimal,"independent pool LP incomplete");
    double objective=0;api(solver.getObjVal(&objective));return objective;
}
std::vector<EnumeratedRoute> snapshotPool(const RootCgResult& parent) {
    std::vector<EnumeratedRoute> out;for(const auto& c:parent.snapshot->columns)out.push_back({c.route,c.cost});return out;
}
StageProblem odd(int count=3) {
    auto s=fractional();s.stageId=909;s.customers.clear();s.externalStarts.clear();
    for(int i=0;i<count;++i)s.customers.push_back({3+7*i,{10,0},1,0,90,0});return s;
}
BranchTestingOptions probing(bool bkf=false) {
    BranchTestingOptions o;o.enabled=true;o.useBkf=bkf;o.lpCandidates=6;o.heuristicCandidates=3;o.exactCandidates=2;
    o.nodeSeconds=6;o.stageSeconds=30;o.lpSeconds=.5;o.heuristicSeconds=1;o.exactSeconds=1;
    o.maxHeuristicIterations=40;o.maxExactIterations=100;return o;
}
void configure(BpOptions& o,int mode,bool quick=false) {
    o.timeLimitSeconds=45;o.nodeCg.timeLimitSeconds=30;o.nodeCg.pricing.bucketCount=7;
    o.branchTesting=probing(mode==3);o.branchTesting.enabled=mode!=0;o.branchTesting.useHistory=mode>=2;
    if(quick){auto& p=o.branchTesting;p.lpCandidates=4;p.heuristicCandidates=2;p.exactCandidates=2;
        p.nodeSeconds=.15;p.stageSeconds=.4;p.lpSeconds=.025;p.heuristicSeconds=.035;p.exactSeconds=.045;
        p.maxHeuristicIterations=8;p.maxExactIterations=20;}
}
struct Parent {
    StageSolveSession session;
    RootCgOptions options;
    NodeState node;
    RootCgResult result;
    BranchSelection selection;
    Parent(const StageProblem& s,BranchStrategy strategy,PricingBackend backend,bool ng=false,
           int cutMode=0,std::size_t nodeId=0,PricingDirection direction=PricingDirection::Forward)
        :session(s),options(backend) {
        options.pricing.bucketCount=7;options.pricing.direction=direction;options.ng.enabled=ng;options.ng.initialSize=1;
        node.context={nodeId,strategy,{}};
        if(cutMode) {
            Cuts::LmSrcSpec spec;for(std::size_t i=0;i<3;++i)spec.customers.push_back(s.customers.at(i).id);
            if(cutMode==1){for(const auto& c:s.customers)spec.memory.push_back(c.id);}
            else {spec.memoryMode=Cuts::LmMemoryMode::Arc;
                for(const auto& a:s.customers)for(const auto& b:s.customers)if(a.id<=b.id)spec.arcMemory.emplace_back(a.id,b.id);}
            node.cuts=session.withLmSrcCuts({spec});
        }
        result=DVRP_NodeSolver{}.solve(session,node,options);
        check(result.status==RootCgStatus::LpConverged && result.snapshot && result.snapshot->bound,result.message);
        selection=selectCandidate(s,result.context,result.snapshot->lp,result.snapshot->columns);
        check(selection.status==BranchSelectionStatus::CandidateFound && selection.candidates.size()>=2,"fixture needs fractional candidates");
    }
};
void auditReport(const StageProblem& s,const RootCgResult& parent,const BranchSelection& selection,
                 const BranchProbeReport& report) {
    ++probeCalls;samples+=report.samples.size();completed+=report.completedSides;incomplete+=report.incompleteSides;
    check(report.completedSides+report.incompleteSides==report.samples.size(),"probe side accounting");
    check(report.resources.modelsCreated==report.resources.modelsDestroyed &&
        report.resources.environmentsCreated==report.resources.environmentsDestroyed,"private probe resource leak");
    check(report.selected && std::any_of(selection.candidates.begin(),selection.candidates.end(),[&](const auto& c){
        return c.decision==report.selected->decision && c.flow==report.selected->flow;}),"probe invented a candidate");
    for(const auto& sample:report.samples) {
        check(std::isfinite(sample.seconds) && sample.seconds>=0,"invalid probe time");
        check(sample.completed==sample.objective.has_value(),"incomplete side exported a score");
        if(sample.objective)check(std::isfinite(*sample.objective),"nonfinite probe score");
        check(std::any_of(selection.candidates.begin(),selection.candidates.end(),[&](const auto& c){
            return c.decision==sample.candidate.decision && c.flow==sample.candidate.flow;}),"stale probe candidate");
    }
    if(report.incumbent){auditWitness(s,*report.incumbent);check(report.firstIntegerSeconds &&
        *report.firstIntegerSeconds<=report.seconds,"probe witness clock");}
    check(parent.snapshot->bound->lowerBound<=*parent.snapshot->lp.objective+1e-7,"parent proof corrupted");
}
BranchProbeReport probe(Parent& p,BranchTestingState& state,const BranchTestingOptions& options,
    double remaining=60,double spent=0,std::size_t catalog=100000) {
    auto r=testBranchCandidates(p.session.data(),p.result,p.selection,p.options,options,state,p.node.depth,
        remaining,spent,std::nullopt,catalog,&p.session);auditReport(p.session.data()->stage,p.result,p.selection,r);return r;
}
void verified(const StageProblem& s,const BpResult& result,const MipReferenceResult& expected) {
    ++bpCalls;check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"formal RMP leak");
    for(const auto& report:result.branchProbes){samples+=report.samples.size();completed+=report.completedSides;incomplete+=report.incompleteSides;
        check(report.resources.modelsCreated==report.resources.modelsDestroyed &&
            report.resources.environmentsCreated==report.resources.environmentsDestroyed,"BP probe leak");}
    historyHits+=result.branchTesting.historyHits;adaptations+=result.branchTesting.bkfAdaptations;
    if(expected.solution.status==SolveStatus::Infeasible){check(result.status==BpStatus::Infeasible,result.message);return;}
    check(result.status==BpStatus::Optimal,result.message);check(result.incumbent && result.lowerBound && result.upperBound,"missing BP proof");
    close(*result.upperBound,*expected.routeCost);check(*result.lowerBound<=*expected.routeCost+1e-7,"probe score leaked into tree bound");
    auditWitness(s,*result.incumbent);
    for(const auto& n:result.nodes)if(n.cgStatus)check(*n.cgStatus!=RootCgStatus::HeuristicProbeFinished,"private stop escaped as formal node result");
}

void fixtures() {
    const auto s=odd();const auto expected=solveFullMip(enumerateStage(s));close(*expected.routeCost,40);
    std::size_t used=0,levels[3]{};
    for(auto strategy:allStrategies)for(auto backend:backends)for(int mode=0;mode<4;++mode) {
        BpOptions o(strategy,backend);configure(o,mode);
        auto result=DVRP_BpController{}.solve(s,o);verified(s,result,expected);
        check(!result.nodes.empty() && result.nodes.front().lpObjective,"root missing");close(*result.nodes.front().lpObjective,30);
        if(!mode)check(result.branchProbes.empty() && result.branchTesting.samples==0,"disabled testing ran");
        else {check(!result.branchProbes.empty(),"fractional fixture did not test branches");++used;
            for(const auto& report:result.branchProbes)for(const auto& sample:report.samples)levels[std::size_t(sample.level)]+=sample.completed;}
    }
    check(used==30 && levels[0] && levels[1] && levels[2],"not all real testing layers completed");
    const auto deep=odd(5);const auto exact=solveFullMip(enumerateStage(deep));std::size_t deeper=0;
    for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})for(auto backend:backends) {
        BpOptions o(strategy,backend);configure(o,3);auto result=DVRP_BpController{}.solve(deep,o);verified(deep,result,exact);
        for(const auto& n:result.nodes)deeper+=n.depth>=2;
        check(result.branchTesting.nodeObservations>0,"formal child observations absent");
    }
    check(deeper>0,"multi-level fixture never reached depth two");
}
void randomCase() {
    std::mt19937 rng(20261209);std::size_t count=0;
    for(int trial=0;trial<40;++trial) {
        auto s=randomStage(rng,trial);s.stageId=909; // Deliberately repeat the same stage ID across independent solves.
        if(trial%8==0){s=odd(3+2*(trial%2));s.externalStarts={{3,StartKind::External,88,{0,0},1,0}};}
        const auto expected=solveFullMip(enumerateStage(s));
        try {
            for(auto backend:backends)for(int mode:{0,3}) {BpOptions o(BranchStrategy::RyanFoster,backend);configure(o,mode,true);
                verified(s,DVRP_BpController{}.solve(s,o),expected);++count;}
            for(std::size_t i=0;i<std::size(strategies);++i)for(auto backend:backends) {
                BpOptions o(strategies[i],backend);configure(o,(trial+int(i))%4,true);
                o.nodeCg.pricing.direction=(trial+int(i))%2?PricingDirection::Bidirectional:PricingDirection::Forward;
                o.nodeCg.ng.enabled=(trial+int(i)/2)%2;o.nodeCg.ng.initialSize=1;
                if(trial%5==0){o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.lm.memoryMode=trial%10?Cuts::LmMemoryMode::Node:Cuts::LmMemoryMode::Arc;}
                verified(s,DVRP_BpController{}.solve(s,o),expected);++count;
            }
        }catch(const std::exception& e){save(s,trial,e.what(),20261209);throw;}
    }
    check(count==480,"random configuration count");
}
std::string cutSignature(const std::shared_ptr<const CutState>& state) {
    std::ostringstream out;if(!state)return "none";out<<state->revision;
    for(const auto& c:state->definitions){out<<':'<<c.id<<','<<int(c.memoryMode)<<','<<c.rhs<<','<<c.denominator;
        for(int i:c.customers)out<<'c'<<i;for(int i:c.memory)out<<'m'<<i;for(int i:c.multipliers)out<<'u'<<i;
        for(auto [a,b]:c.arcMemory)out<<'e'<<a<<','<<b;}return out.str();
}
void auditParentPricing(Parent& p) {
    const auto& s=p.session.data()->stage;const auto& d=*p.result.snapshot->lp.duals;
    auto priced=p.session.pricing().price(d,p.options.pricing);check(priced.status==PricingStatus::Complete,priced.message);
    auto universe=fullUniverse(s,p.result.context,p.result.ng);
    for(const auto& start:priced.starts) {std::optional<double> best;
        for(const auto& r:universe)if(r.route.startKey==start.startKey){const double value=mixedRc(r,d);best=best?std::min(*best,value):value;}
        check(bool(best)==bool(start.minimumReducedCost),"parent pricing feasibility changed");if(best)close(*best,*start.minimumReducedCost);}
}
void isolation() {
    {
        // One physical column uses the undirected edge twice. Under x35=1,
        // it must be selected at 1/2, not 1. Insertion and ng deletion both
        // change the trial matrix; appending and reusing old LP indices fail.
        auto s=sample();s.externalStarts.clear();
        s.customers={{3,{1,0},1,0,90,0},{5,{2,0},1,0,90,0},{8,{3,0},1,0,90,0}};
        auto data=std::make_shared<const StageData>(s);
        RmpOptions ro;ro.ng=makeNgState(data,1);
        BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        DVRP_RmpController trial(data,ctx,ro,{});
        trial.addInitialRoutes();trial.addRoutes({{0,{3,5,3}}});
        trial.solveLp();trial.enterCostPhase();
        const DirectedArc edge{-1,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,5}};
        auto checkPair=[&](double value) {
            const auto pair=trial.testNgArcPair(edge,30.,30.);
            check(pair[0].objective && pair[1].objective,"trial objectives lost");
            close(*pair[0].objective,12.);close(*pair[1].objective,value);
        };
        auto absent=edge;absent.to.customerId=8;
        check(!trial.testNgArcPair(absent,30.,30.)[0].attempted,"absent edge became a trial");
        std::vector<std::size_t> selected{0,1,2};
        check(!trial.cloneFor(ctx,ro,nullptr,false,&selected),"index construction granted trial clone eligibility");
        checkPair(10.);checkPair(10.);
        check(!trial.cloneFor(ctx,ro,nullptr,true,&selected),"trial exported a basis");
        auto copy=trial.cloneFor(ctx,ro,nullptr,false,&selected);
        check(copy && copy->columns().size()==3 && copy->inspectModel().phase==RmpPhase::Feasibility,
              "trial clone did not restart on the requested seed subset");
        trial.addRoutes({{0,{3,5,8}}});checkPair(6.);
        check(trial.updateDomain(makeNgState(data,3),{})==1,"ng did not remove the repeated route");
        checkPair(6.);
        auto unrestricted=trial.solveLp();
        check(unrestricted.objective.has_value(),"trial damaged the unrestricted LP");
        close(*unrestricted.objective,6.);
    }
    {
        // Same destination, two executing vehicles. Source keys cannot be pooled.
        auto s=sample();s.customers={{5,{5,0},1,0,90,0}};
        auto data=std::make_shared<const StageData>(s);
        RmpOptions ro;ro.ng=makeNgState(data,1);
        BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        DVRP_RmpController trial(data,ctx,ro,{});
        trial.addInitialRoutes();trial.solveLp();trial.enterCostPhase();
        for(int key:{3,42}) {
            const DirectedArc edge{key,{ArcEndpointKind::Source,0},{ArcEndpointKind::Customer,5}};
            const auto pair=trial.testNgArcPair(edge,30.,30.);
            check(pair[0].objective && pair[1].objective,"missing start-specific trial");
            close(*pair[0].objective,key==3?8.:12.);
            close(*pair[1].objective,key==3?12.:8.);
        }
    }
    // Work on copied catalog handles. The model-local index, LP index
    // and the session-local route id are three different coordinate systems.
    {
        RootCgSnapshot snap;
        snap.lp.status=RmpLpStatus::OptimalRmp;
        snap.lp.phase=RmpPhase::Cost;
        snap.lp.objective=12.;snap.lp.artificialSum=0.;
        snap.lp.lambda={1.,0.,0.,0.,0.,0.,0.,0.,1.e-12,0.};
        snap.lp.reducedCosts={0.,1.,2.,3.,4.,5.,6.,6.,8.,9.};
        for(std::size_t id=0;id<10;++id)snap.columns.push_back({id,{},0.,static_cast<int>(id)+7});
        const std::vector<RouteId> ids{100,22,34,46,57,63,42,89,104,92};
        auto seeds=ids;
        const auto rc=snap.lp.reducedCosts;
        thinBranchSeeds(snap,seeds);
        check(seeds==std::vector<RouteId>(ids.begin(),ids.end()-1),"wrong quantile, tie, positive entry or route id");
        check(snap.lp.reducedCosts==rc && snap.columns.size()==10,"seed filtering changed parent");
        bool mismatch=false;
        try {thinBranchSeeds(snap,seeds);} catch(const std::invalid_argument&){mismatch=true;}
        check(mismatch,"mismatched snapshot and seeds accepted");
        snap.lp.reducedCosts.assign(10,0.);
        snap.lp.reducedCosts.back()=1.e-12;
        seeds=ids;thinBranchSeeds(snap,seeds);
        check(seeds==ids,"ignored positive cleanup tolerance");
    }
    for(int cutMode:{1,2}) {
        Parent p(odd(5),BranchStrategy::AggregatedUndirectedEdge,PricingBackend::BucketGraph,
                 true,cutMode,0,PricingDirection::Bidirectional);
        p.options.addInitialRoutes=false;
        StageSolveSession privateStage(p.session.data());
        p.session.observeRouteLength(p.result.snapshot->columns);
        const auto length=p.session.averageRouteLength();
        privateStage.seedBranchProbePricing(p.session);
        close(privateStage.averageRouteLength(),length);
        check(!privateStage.routeCount() && !privateStage.upperBound(),"test setup copied routes or witness");
        privateStage.observeRouteLength(std::span<const RmpColumn>(p.result.snapshot->columns).first(1));
        close(p.session.averageRouteLength(),length);
        bool foreign=false;
        try {StageSolveSession separate(p.session.data()->stage);separate.seedBranchProbePricing(p.session);}
        catch(const std::invalid_argument&) {foreign=true;}
        check(foreign,"reused trial pricing from another stage instance");
        auto options=probing();options.heuristicCandidates=options.exactCandidates=1;
        BranchTestingState cold(p.result.stageId,p.result.context.strategy),reuse(p.result.stageId,p.result.context.strategy);
        const auto before=p.result.snapshot->lp.lambda;
        const auto original=probe(p,cold,options);
        p.options.routeoptSchedule=true;
        const auto shared=probe(p,reuse,options);
        check(shared.resources.modelsCreated==1 && original.resources.modelsCreated>1,"LP probes did not share a private matrix");
        check(shared.completedSides>0 && shared.samples.size()==original.samples.size(),"shared LP trial coverage");
        for(std::size_t i=0;i<shared.samples.size();++i) {
            const auto& a=original.samples[i];const auto& b=shared.samples[i];
            check(a.level==ProbeLevel::Lp && b.level==a.level && a.side==b.side &&
                  a.candidate.decision==b.candidate.decision && a.completed==b.completed,"different trial status/side");
            const auto expected=independentLp(p.session.data()->stage,sideContext(p.result.context,b.candidate,b.side),
                p.result.ng,p.result.cuts,snapshotPool(p.result));
            check(expected.has_value()==b.completed,"independent trial disagrees on feasibility");
            if(b.completed) {close(*a.objective,*b.objective);close(*expected,*b.objective);}
        }
        check(before==p.result.snapshot->lp.lambda,"private LP modified formal parent");
        // The LP layer's restored matrix can seed the forbidden-edge CG trial.
        // The other side introduces an ng equality and must still cold-build.
        options.heuristicCandidates=2;
        BranchTestingState warm(p.result.stageId,p.result.context.strategy);
        const auto paired=probe(p,warm,options);
        check(paired.cgMatrixClones==2 && paired.cgMatrixFallbacks==2,"unexpected private CG template reuse");
        check(before==p.result.snapshot->lp.lambda,"private CG modified formal parent");
        auditParentPricing(p);
    }
    for(bool ng:{false,true})for(int cutMode:{1,2})for(std::size_t id:{1u,2u}) {
        Parent p(odd(5),BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph,ng,cutMode,id,PricingDirection::Bidirectional);
        p.options.addInitialRoutes=false;p.options.poolMip.enabled=true; // Probe must force this OFF.
        p.options.cuts.mode=CutMode::Both;p.options.cuts.lm.shrinkMemory=true;
        p.session.poolMipUsage().calls=3;p.session.poolMipUsage().seconds=.125;
        const auto catalog=p.session.routeCount(),models=p.session.resources()->modelsCreated;
        const auto cuts=p.result.cuts;const auto signature=cutSignature(cuts);const auto lambda=p.result.snapshot->lp.lambda;
        const auto ngState=p.result.ng;const auto memories=ngState?ngState->neighborhoods:std::vector<RouteOpt::routeOptLong>{};
        BranchTestingState history(p.result.stageId,p.result.context.strategy);auto options=probing();
        for(int repeat=0;repeat<2;++repeat) {
            const auto report=probe(p,history,options);check(report.completedSides>0,"isolation performed no completed probe");
            for(const auto& sample:report.samples)if(sample.level==ProbeLevel::Lp && sample.completed) {
                const auto expected=independentLp(p.session.data()->stage,sideContext(p.result.context,sample.candidate,sample.side),
                    p.result.ng,p.result.cuts,snapshotPool(p.result));check(expected.has_value(),"completed LP independently infeasible");close(*expected,*sample.objective);
            }
            check(p.session.routeCount()==catalog && p.session.resources()->modelsCreated==models,"probe mutated formal route/model ownership");
            check(p.session.poolMipUsage().calls==3 && p.session.poolMipUsage().seconds==.125,"probe consumed formal pool-MIP budget");
            check(p.result.cuts==cuts && cutSignature(cuts)==signature && p.result.snapshot->lp.lambda==lambda,"parent cut/LP snapshot changed");
            check(p.result.ng==ngState && (!ngState || ngState->neighborhoods==memories),"probe strengthened parent ng");
            auditParentPricing(p);
        }
        historyHits+=history.statistics().historyHits;
    }
    // Separate solves deliberately reuse stage/node/customer IDs with different geometry.
    auto a=odd(),b=odd();for(auto& c:b.customers)c.location={7,0};
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);configure(o,3);
    const auto first=DVRP_BpController{}.solve(a,o),other=DVRP_BpController{}.solve(b,o),again=DVRP_BpController{}.solve(a,o);
    verified(a,first,solveFullMip(enumerateStage(a)));verified(b,other,solveFullMip(enumerateStage(b)));
    verified(a,again,solveFullMip(enumerateStage(a)));close(*first.upperBound,*again.upperBound);
}
void phaseOne() {
    {
        // A time-only 0-3-5-0 column costs 4 but carries twice the
        // vehicle capacity. It may score a trial, never improve the UB.
        auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=1;
        s.customers={{3,{1,0},1,0,90,0},{5,{2,0},1,0,90,0}};
        StageSolveSession privateStage(s),formalStage(s);
        RootCgOptions o(PricingBackend::BucketGraph);
        o.useHeuristicPricing=true;o.routeoptSchedule=true;o.rmp.relaxCapacity=true;
        o.ng.enabled=true;o.ng.initialSize=2;
        NodeState node;node.context={0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto probe=DVRP_NodeSolver{}.solve(privateStage,node,o,DVRP_NodeSolver::Mode::HeuristicProbe);
        check(probe.status==RootCgStatus::HeuristicProbeFinished && probe.snapshot && !probe.snapshot->bound &&
              !probe.cutStatistics.newRcc && (!probe.cuts||probe.cuts->definitions.empty()),"trial changed the row domain");
        close(*probe.snapshot->lp.objective,4.);
        if(probe.incumbent) {auditWitness(s,*probe.incumbent);close(probe.incumbent->routeCost,6.);}
        const auto complete=DVRP_NodeSolver{}.solve(formalStage,node,o);
        check((complete.status==RootCgStatus::LpConverged||complete.status==RootCgStatus::IntegerGapClosed)
              && complete.cutStatistics.newRcc && complete.incumbent,"formal capacity repair skipped");
        auditWitness(s,*complete.incumbent);close(complete.incumbent->routeCost,6.);
    }
    Parent p(odd(),BranchStrategy::RyanFoster,PricingBackend::PlainLabeling);
    auto& snapshot=*p.result.snapshot;std::vector<RmpColumn> retained;std::vector<double> weights,rc;
    // Zero-valued singleton columns are unnecessary to certify the parent LP30,
    // but missing in each child pool. The complete child model remains feasible.
    for(std::size_t i=0;i<snapshot.columns.size();++i)if(snapshot.lp.lambda[i]>1e-8) {
        auto c=snapshot.columns[i];c.id=retained.size();retained.push_back(c);weights.push_back(snapshot.lp.lambda[i]);
        rc.push_back(snapshot.lp.reducedCosts.at(i));
    }
    snapshot.columns=std::move(retained);snapshot.lp.lambda=std::move(weights);snapshot.lp.reducedCosts=std::move(rc);
    p.selection=selectCandidate(p.session.data()->stage,p.result.context,snapshot.lp,snapshot.columns);
    check(p.selection.candidates.size()>=2,"Phase-I fixture lost candidates");
    p.options.addInitialRoutes=false;auto options=probing();options.heuristicCandidates=1;options.exactCandidates=1;
    BranchTestingState history(p.result.stageId,p.result.context.strategy);const auto report=probe(p,history,options);
    check(!report.samples.empty() && report.completedSides==0,"deficient pools were scored as feasible");
    for(const auto& sample:report.samples) {
        const auto context=sideContext(p.result.context,sample.candidate,sample.side);
        check(!independentLp(p.session.data()->stage,context,{}, {},snapshotPool(p.result)),"expected deficient child pool");
        const auto full=independentLp(p.session.data()->stage,context,{}, {},fullUniverse(p.session.data()->stage,context,{}));
        check(full.has_value(),"true child unexpectedly infeasible");close(*full,40);++positivePools;
    }
    check(history.statistics().samples==0,"positive artificial mass entered history as cost lift");
    StageSolveSession privateSession(p.session.data());NodeState child;
    child.context=sideContext(p.result.context,p.selection.candidates.front(),true);child.context.nodeId=7;
    RootCgOptions co(PricingBackend::PlainLabeling);co.useHeuristicPricing=true;
    const auto heuristic=DVRP_NodeSolver{}.solve(privateSession,child,co,DVRP_NodeSolver::Mode::HeuristicProbe);
    check(heuristic.status==RootCgStatus::HeuristicProbeFinished && heuristic.snapshot && !heuristic.snapshot->bound,
        "heuristic-only probe exported closure");
    for(const auto& iteration:heuristic.iterations)check(!iteration.pricingStatus || iteration.pricingLevel!=PricingLevel::Exact,"heuristic probe ran EXACT");
    ++heuristicStops;
    const auto full=DVRP_NodeSolver{}.solve(privateSession,child,co);check(full.status==RootCgStatus::LpConverged,full.message);
    close(*full.snapshot->lp.objective,40);
}
void limits() {
    Parent p(odd(),BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);const auto options=probing();
    for(int kind=0;kind<4;++kind) {auto o=options;if(kind==0)o.nodeSeconds=0;if(kind==1)o.stageSeconds=0;
        BranchTestingState history(p.result.stageId,p.result.context.strategy);
        const auto report=probe(p,history,o,kind==2?0:60,kind==3?o.stageSeconds:0);
        check(report.samples.empty() && report.resources.modelsCreated==0 && !report.incumbent,"zero allowance performed work");}
    for(int kind=0;kind<3;++kind) {auto o=options;o.lpSeconds=0;auto original=p.options;
        if(kind==0)p.options.pricing.maxLabels=0;if(kind==1)p.options.maxIterations=1;
        BranchTestingState history(p.result.stageId,p.result.context.strategy);
        const auto report=probe(p,history,o,60,0,kind==2?0:100000);
        check(report.completedSides==0,"limited probe exported completed score");if(report.incumbent)auditWitness(p.session.data()->stage,*report.incumbent);
        p.options=original;const auto retry=probe(p,history,options);check(retry.completedSides>0,"retry after probe limit failed");
    }
    auto stale=p.selection;++stale.modelRevision;BranchTestingState history(p.result.stageId,p.result.context.strategy);
    bool rejected=false;try{(void)testBranchCandidates(p.session.data(),p.result,stale,p.options,options,history,0,60,0,{},100000);}
    catch(const std::exception&){rejected=true;}check(rejected,"stale selection accepted");
    check(probe(p,history,options).completedSides>0,"retry after rejected snapshot failed");
    auto s=odd();const auto expected=solveFullMip(enumerateStage(s));
    for(int kind=0;kind<3;++kind) {BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(o,3);
        if(kind==0)o.timeLimitSeconds=0;if(kind==1)o.maxNodes=1;if(kind==2)o.nodeCg.pricing.maxLabels=0;
        const auto stopped=DVRP_BpController{}.solve(s,o);check(stopped.status!=BpStatus::Optimal && stopped.status!=BpStatus::Infeasible,"interruption invented proof");
        if(stopped.lowerBound)check(*stopped.lowerBound<=*expected.routeCost+1e-7,"interrupted probe raised unsafe bound");
        if(stopped.incumbent)auditWitness(s,*stopped.incumbent);
        if(kind==1)check(stopped.status==BpStatus::NodeLimit && stopped.nodesSolved==1 && stopped.remainingNodes==2,"probes consumed formal node quota");
        BpOptions retry(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(retry,3);verified(s,DVRP_BpController{}.solve(s,retry),expected);
    }
}
void bkf() {
    Parent p(odd(),BranchStrategy::RyanFoster,PricingBackend::PlainLabeling);
    BranchTestingState history(p.result.stageId,p.result.context.strategy);auto options=probing(true);
    const auto first=probe(p,history,options);check(first.completedSides>0 && history.statistics().samples>0,"BKF calibration lacks actual samples");
    // Calibrate with an actual complete child CG, not fabricated score/time input.
    StageSolveSession childSession(p.session.data());NodeState child;
    child.context=sideContext(p.result.context,*first.selected,true);child.context.nodeId=9;
    const auto solved=DVRP_NodeSolver{}.solve(childSession,child,p.options);
    check(solved.status==RootCgStatus::LpConverged && solved.incumbent,"calibration child did not close");
    const double lift=*solved.snapshot->lp.objective-*p.result.snapshot->lp.objective;check(lift>0,"calibration has no positive lift");
    history.observeNode(lift,1,true,first.choices[0].count,first.choices[0].alpha,solved.seconds);
    const auto second=testBranchCandidates(p.session.data(),p.result,p.selection,p.options,options,history,0,60,0,
        solved.incumbent->routeCost,100000);auditReport(p.session.data()->stage,p.result,p.selection,second);
    check(history.statistics().historyHits>0 && history.statistics().bkfAdaptations>0,"actual calibrated BKF/history did not adapt");
    historyHits+=history.statistics().historyHits;adaptations+=history.statistics().bkfAdaptations;
    BranchTestingState cold(p.result.stageId,p.result.context.strategy);
    check(cold.statistics().samples==0 && cold.statistics().historyHits==0 && cold.statistics().bkfAdaptations==0,"new same-ID stage inherited statistics");
}
void dynamic() {
    using Input=std::vector<std::vector<double>>;
    const Input three{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    const Input clustered{{0,0,0,0,0,1000,0,0},{1,10,0,1,0,900,20,0},{2,10,0,1,0,900,20,0},
        {3,10,0,1,0,900,20,0},{4,12,0,1,0,900,0,5},{5,14,0,1,0,900,0,15}};
    for(int example=0;example<2;++example)for(int mode=0;mode<4;++mode) {
        const auto& input=example?clustered:three;const double capacity=example?2:100;
        BpOptions o(mode==0?BranchStrategy::RyanFoster:strategies[mode-1],mode%2?PricingBackend::BucketGraph:PricingBackend::PlainLabeling);
        configure(o,mode);o.nodeCg.ng.enabled=mode>=2;o.nodeCg.ng.initialSize=1;
        if(mode==3)o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        std::size_t calls=0,tested=0;
        const auto run=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,
            [&](const StageProblem& s,const BpOptions& options){auto result=DVRP_BpController{}.solve(s,options);
                verified(s,result,solveFullMip(enumerateStage(s)));++calls;++dynamicStages;tested+=result.branchProbes.size();return result;});
        check(run.status==SimulationStatus::Completed && calls==3,run.message);auditDynamic(input,capacity,run);
        if(!example)close(run.finalState.cumulativeActualDistance,28);else if(mode)check(tested>0,"dynamic branch probes never executed");
    }
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(o,3);
    for(bool keep:{false,true}) {
        const auto stopped=SimulationDetail::runWithSolver(DynamicController(clustered,2),o,
            [&](const StageProblem& s,const BpOptions& options){auto result=DVRP_BpController{}.solve(s,options);
                verified(s,result,solveFullMip(enumerateStage(s)));check(!result.branchProbes.empty(),"forced timeout follows no actual probe");
                result.status=BpStatus::TimeLimit;if(!keep){result.incumbent.reset();result.upperBound.reset();result.totalUpperBound.reset();result.absoluteGap.reset();result.relativeGap.reset();}
                return result;});
        check(stopped.status==SimulationStatus::StoppedTimeLimit && stopped.stoppedBp,"dynamic timeout not propagated");
        close(stopped.finalState.cumulativeActualDistance,0);check(stopped.finalState.servedCustomerIds.empty(),"timeout probe plan dispatched");
        check(stopped.stoppedBp->incumbent.has_value()==keep,"timeout witness retention");
    }
}
}
int main(int argc,char** argv) {
    try {check(argc==2,"case required");const std::string name=argv[1];
        if(name=="fixtures")fixtures();else if(name=="random")randomCase();else if(name=="isolation")isolation();
        else if(name=="phase_one")phaseOne();else if(name=="limits")limits();else if(name=="bkf")bkf();
        else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<" bp_calls="<<bpCalls<<" direct_probe_calls="<<probeCalls<<" samples="<<samples
            <<" completed="<<completed<<" incomplete="<<incomplete<<" witnesses="<<witnesses<<" lp_audits="<<lpAudits
            <<" history_hits="<<historyHits<<" bkf_adaptations="<<adaptations<<" positive_pools="<<positivePools
            <<" heuristic_stops="<<heuristicStops<<" dynamic_stages="<<dynamicStages<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
