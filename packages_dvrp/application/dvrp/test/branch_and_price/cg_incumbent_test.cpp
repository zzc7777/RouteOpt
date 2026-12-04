// A01: mid-CG integer witnesses. Full elementary enumeration is an independent
// membership/cost oracle; it never supplies columns to production CG or BP.
#include "bp_controller.hpp"
#include "integer_witness.hpp"
#include "stage_reference.hpp"
#include "simulation_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
using RouteOpt::TOLERANCE;
namespace {
void check(bool ok,const std::string& why) { if(!ok)throw std::runtime_error(why); }
void close(double a,double b) { check(std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<1e-6,"cost mismatch"); }
template<class F> void rejects(F f) {
    bool bad=false;try{f();}catch(const std::invalid_argument&){bad=true;}
    check(bad,"corrupt LP metadata was not rejected");
}
StageProblem sample() {
    StageProblem s;s.stageId=801;s.originStart={0,StartKind::Origin,0,{0,0},0,2};
    s.returnDepot={{0,0},100};s.fixedCostAfterTau=7;
    s.customers={{3,{10,0},1,0,90,0},{8,{10,0},1,0,90,0},{17,{10,0},1,0,90,0}};
    return s;
}
void audit(const EnumeratedStage& all,const IntegerWitness& witness) {
    const auto& s=all.problem();check(witness.stageId==s.stageId,"witness belongs to another stage");
    std::map<int,int> customers,starts;double cost=0;
    for(const auto& c:s.customers)customers[c.id]=0;
    for(const auto& k:s.externalStarts)starts[k.startKey]=0;
    for(const auto& r:witness.routes) {
        const auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& candidate){
            return candidate.route.startKey==r.startKey&&candidate.route.customerSequence==r.customerSequence;
        });
        check(it!=all.routes().end(),"witness route outside independently enumerated feasible universe");
        cost+=it->cost;
        for(int id:r.customerSequence)++customers.at(id);
        if(r.startKey)++starts.at(r.startKey);
    }
    for(const auto& [id,n]:customers)check(n==1,"independent customer coverage failed");
    for(const auto& [id,n]:starts)check(n==1,"independent external-start coverage failed");
    close(cost,witness.routeCost);close(cost+s.fixedCostAfterTau,witness.totalPlannedCost);
}
struct Fixture {RmpLpResult lp;std::vector<RmpColumn> columns;};
Fixture fixture(const StageProblem& s,const BranchContext& context,
                std::vector<StageRoute> routes,std::vector<double> weights) {
    Fixture f;f.lp.stageId=s.stageId;f.lp.context=context;f.lp.phase=RmpPhase::Cost;
    f.lp.status=RmpLpStatus::OptimalRmp;f.lp.artificialSum=0;f.lp.modelRevision=13;
    f.lp.artificial.resize(s.customers.size()+s.externalStarts.size());f.lp.lambda=std::move(weights);
    for(std::size_t j=0;j<routes.size();++j)
        f.columns.push_back({j,std::move(routes[j]),999.,int(101+j*7)});
    // Deliberately false cached costs/objective: only independent route geometry may form a UB.
    f.lp.objective=999.;f.lp.routeCost=999.;f.lp.totalPlannedCost=1006.;return f;
}
void screen() {
    auto s=sample();s.customers.resize(2);
    s.externalStarts={{3,StartKind::External,99,{0,0},0,0}}; // key 3 is also a customer ID.
    BranchContext ctx{17,BranchStrategy::StartDirectedArc,{}};
    auto f=fixture(s,ctx,{{0,{3,8}},{3,{}}},{1,1});
    const auto all=enumerateStage(s);
    auto get=[&]{return captureLpIntegerWitness(s,ctx,f.lp,f.columns);};
    auto w=get();check(w.has_value(),"valid intermediate integer LP lost");audit(all,*w);close(w->routeCost,20);
    f.lp.phase=RmpPhase::Feasibility;check(!get(),"Phase-I objective mistaken for incumbent");f.lp.phase=RmpPhase::Cost;
    f.lp.status=RmpLpStatus::TimeLimit;check(!get(),"unfinished solver LP was consumed");f.lp.status=RmpLpStatus::Error;
    check(!get(),"failed solver LP was consumed");f.lp.status=RmpLpStatus::OptimalRmp;
    f.lp.artificialSum=1;check(!get(),"artificial mass accepted");f.lp.artificialSum=0;
    f.lp.artificial[0]=1;check(!get(),"artificial vector ignored");f.lp.artificial[0]=0;
    f.lp.lambda[0]=.5;check(!get(),"fractional LP prematurely rounded");f.lp.lambda[0]=2;
    check(!get(),"route multiplicity two accepted");f.lp.lambda[0]=-1;check(!get(),"negative weight accepted");
    f.lp.lambda[0]=1-TOLERANCE*.25;w=get();check(w.has_value(),"near-one complete proposal rejected");audit(all,*w);
    f.lp.lambda={1,0};check(!get(),"missing external direct return accepted");f.lp.lambda={1,1};
    auto bad=f;bad.lp.stageId++;rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.lp.context.nodeId++;rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.lp.lambda.pop_back();rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.columns[0].id=2;rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.lp.lambda[0]=std::numeric_limits<double>::quiet_NaN();rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.lp.artificialSum=std::numeric_limits<double>::infinity();rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    bad=f;bad.lp.artificial[0]=std::numeric_limits<double>::quiet_NaN();rejects([&]{captureLpIntegerWitness(s,ctx,bad.lp,bad.columns);});
    for(auto invalid:std::vector<StageRoute>{{0,{3}},{0,{3,3,8}},{0,{3,999}},{42,{3,8}},{0,{}}}) {
        bad=f;bad.columns[0].route=invalid;
        check(!captureLpIntegerWitness(s,ctx,bad.lp,bad.columns),"structurally invalid route accepted");
    }
    auto tight=s;tight.originStart.remainingCapacity=1;
    check(!captureLpIntegerWitness(tight,ctx,f.lp,f.columns),"capacity violation accepted");
    tight=s;tight.customers[0].dueDate=9;
    check(!captureLpIntegerWitness(tight,ctx,f.lp,f.columns),"time-window violation accepted");
    tight=s;tight.returnDepot.deadline=19;
    check(!captureLpIntegerWitness(tight,ctx,f.lp,f.columns),"late return accepted");
    auto restricted=ctx;
    restricted.decisions={ArcDecision{{0,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,8}},false}};
    bad=f;bad.lp.context=restricted;
    check(!captureLpIntegerWitness(s,restricted,bad.lp,bad.columns),"forbidden arc accepted");
    restricted={18,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,8},false}}};
    bad=f;bad.lp.context=restricted;
    check(!captureLpIntegerWitness(s,restricted,bad.lp,bad.columns),"RF apart restriction accepted");
    // Relaxed ng columns remain proposals, even if all their values are integers.
    auto ngStage=s;ngStage.originStart.remainingCapacity=3;
    bad=fixture(ngStage,ctx,{{0,{3,8,3}},{3,{}}},{1,1});
    bad.lp.ng=makeNgState(std::make_shared<const StageData>(ngStage),1);
    check(!captureLpIntegerWitness(ngStage,ctx,bad.lp,bad.columns),"non-elementary ng route became executable");
    // Empty customer sequence is legal for an external continuation, not for an origin route.
    auto empty=s;empty.customers.clear();bad=fixture(empty,ctx,{{3,{}}},{1});
    auto emptyWitness=captureLpIntegerWitness(empty,ctx,bad.lp,bad.columns);
    check(emptyWitness.has_value(),"external-only witness lost");audit(enumerateStage(empty),*emptyWitness);
    empty.externalStarts.clear();bad=fixture(empty,ctx,{},{});
    emptyWitness=captureLpIntegerWitness(empty,ctx,bad.lp,bad.columns);
    check(emptyWitness&&emptyWitness->routes.empty(),"zero-route empty-stage witness lost");
    // The owned witness cannot alias the mutable LP/column storage.
    f.columns[0].route.customerSequence.clear();f.lp.lambda.clear();audit(all,*w);
}
constexpr BranchStrategy strategies[]{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,
    BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
void limits() {
    const auto s=sample();const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    check(mip.solution.status==SolveStatus::Optimal&&mip.routeCost,"MIP oracle incomplete");close(*mip.routeCost,40);
    for(auto backend:backends) {
        RootCgOptions cgOptions(backend);cgOptions.maxIterations=2;
        auto root=DVRP_RootCgController{}.solve(s,cgOptions);
        check(root.status==RootCgStatus::IterationLimit&&root.incumbent,"CG iteration cutoff lost early witness");
        close(root.incumbent->routeCost,60);audit(all,*root.incumbent);
        check(!root.retainedLowerBound&&root.snapshot&&!root.snapshot->bound,"raw RMP cost became a lower bound");
        check(root.firstIntegerSeconds&&*root.firstIntegerSeconds>=0&&*root.firstIntegerSeconds<=root.seconds,"missing CG witness timestamp");
        cgOptions.maxIterations=1;const auto phaseOne=DVRP_RootCgController{}.solve(s,cgOptions);
        check(phaseOne.status==RootCgStatus::IterationLimit&&!phaseOne.incumbent&&!phaseOne.firstIntegerSeconds,
              "capture crossed the explicitly deferred Phase-I boundary");
        for(int stop=0;stop<3;++stop) {
            BpOptions o(BranchStrategy::StartDirectedArc,backend);o.nodeCg.useHeuristicPricing=false;
            if(stop==0)o.nodeCg.maxIterations=2;
            if(stop==1)o.nodeCg.pricing.maxLabels=0;
            if(stop==2)o.nodeCg.pricing.timeLimitSeconds=0;
            const auto r=DVRP_BpController{}.solve(s,o);
            const auto expected=stop==0?BpStatus::IterationLimit:stop==1?BpStatus::ResourceLimit:BpStatus::TimeLimit;
            check(r.status==expected,r.message);check(r.incumbent&&r.upperBound&&r.lowerBound,"interrupted BP lost bounds/witness");
            close(*r.upperBound,60);close(*r.lowerBound,0);audit(all,*r.incumbent);
            check(r.remainingNodes==1&&r.stoppedNode,"unfinished active partition dropped");
            check(r.firstIncumbentSeconds&&*r.firstIncumbentSeconds<=r.seconds,"interrupted BP lost witness time");
            check(r.cgIntegerImprovements>0,"interrupted CG improvement count lost");
            check(toStageSolution(r).status!=SolveStatus::Optimal,"interruption became executable optimal solution");
            if(stop==2)check(toStageSolution(r).status==SolveStatus::TimeLimitWithSolution,"timeout witness incorrectly mapped");
        }
        BpOptions o(BranchStrategy::StartDirectedArc,backend);o.maxNodes=1;
        auto r=DVRP_BpController{}.solve(s,o);
        check(r.status==BpStatus::NodeLimit&&r.nodesSplit==1&&r.remainingNodes==2,r.message);
        check(r.incumbent&&r.upperBound&&r.lowerBound,"root intermediate incumbent lost on tree cutoff");
        audit(all,*r.incumbent);check(*r.upperBound>=40&&*r.lowerBound<=30,"cutoff confused UB with complete-LP bound");
        // Fresh solve must not reuse the preceding stage's witness merely because stageId is unchanged.
        auto impossible=s;impossible.customers[0].dueDate=5;o.maxNodes=100;
        auto no=DVRP_BpController{}.solve(impossible,o);
        check(no.status==BpStatus::Infeasible&&!no.incumbent&&!no.firstIncumbentSeconds,"incumbent leaked into a fresh session");
        std::vector<std::vector<double>> input{{0,0,0,0,0,100,0,0},{1,10,0,1,0,90,0,0},
            {2,10,0,1,0,90,0,0},{3,10,0,1,0,90,0,0}};
        BpOptions timed(BranchStrategy::StartDirectedArc,backend);timed.nodeCg.useHeuristicPricing=false;
        timed.nodeCg.pricing.timeLimitSeconds=0;
        auto simulation=DVRP_SimulationController{}.run(DynamicController(input,2),timed);
        check(simulation.status==SimulationStatus::StoppedTimeLimit&&simulation.stoppedBp
              &&simulation.stoppedBp->incumbent,"real interrupted CG witness lost by dynamic loop");
        check(simulation.solves.size()==1&&!simulation.solves[0].accepted,"timeout incumbent was dispatched");
        close(simulation.finalState.cumulativeActualDistance,0);
        check(simulation.finalState.servedCustomerIds.empty(),"failed stage committed customer service");
    }
}
void fractional() {
    auto s=sample();const auto all=enumerateStage(s);const auto lp=solveFullLp(all);const auto mip=solveFullMip(all);
    check(lp.status==LpReferenceStatus::Optimal&&lp.routeCost&&mip.routeCost,"oracle incomplete");
    close(*lp.routeCost,30);close(*mip.routeCost,40);
    for(auto backend:backends) {
        RootCgOptions o(backend);o.pricing.maxNegativeRoutesPerStart=16;
        auto r=DVRP_RootCgController{}.solve(s,{0,BranchStrategy::StartDirectedArc,{}},o);
        check(r.status==RootCgStatus::LpConverged&&r.snapshot&&r.snapshot->lp.objective&&r.incumbent,r.message);
        close(*r.snapshot->lp.objective,30);audit(all,*r.incumbent);
        check(r.incumbent->routeCost>=40,"fractional final LP accepted as integer witness");
        check(std::any_of(r.snapshot->lp.lambda.begin(),r.snapshot->lp.lambda.end(),[](double x){return x>TOLERANCE&&x<1-TOLERANCE;}),"fixture did not end fractional");
        check(!captureLpIntegerWitness(s,r.context,r.snapshot->lp,r.snapshot->columns),"fractional final LP captured");
        check(std::any_of(r.iterations.begin(),r.iterations.end(),[](const auto& i){return i.integerImproved&&i.integerRouteCost.has_value();}),"mid-iteration witness unreported");
        check(r.retainedLowerBound&&*r.retainedLowerBound<=30,"RMP witness contaminated bound");
        o.cuts.mode=CutMode::Both;o.cuts.scope=CutScope::EveryNode;
        auto cut=DVRP_RootCgController{}.solve(s,{0,BranchStrategy::StartDirectedArc,{}},o);
        check(cut.status==RootCgStatus::LpConverged&&cut.incumbent,r.message);audit(all,*cut.incumbent);
        check(cut.cutStatistics.rounds>0,"fixture did not rebuild for cuts");
        check(std::count_if(cut.iterations.begin(),cut.iterations.end(),[](const auto& i){return i.phase==RmpPhase::Feasibility;})>=2,"cut model was not rebuilt");
        close(cut.incumbent->routeCost,40);
        const auto committed=std::find_if(cut.iterations.begin(),cut.iterations.end(),[](const auto& i){return i.action=="commit cuts and rebuild Phase-I";});
        check(committed!=cut.iterations.end(),"no deterministic rebuild cutoff");
        o.maxIterations=std::size_t(committed-cut.iterations.begin())+1;
        auto interrupted=DVRP_RootCgController{}.solve(s,{0,BranchStrategy::StartDirectedArc,{}},o);
        check(interrupted.status==RootCgStatus::IterationLimit&&interrupted.incumbent&&!interrupted.snapshot,
              "rebuild cutoff failed to preserve owned witness separately from snapshot");
        audit(all,*interrupted.incumbent);
        check(interrupted.retainedLowerBound&&*interrupted.retainedLowerBound<=40,"rebuild cutoff lost valid bound");
    }
}
void modes() {
    for(int external=0;external<2;++external) {
        auto s=sample();if(external)s.externalStarts={{3,StartKind::External,99,{9,0},3,2},{42,StartKind::External,98,{0,0},0,0}};
        const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        check(mip.solution.status==SolveStatus::Optimal&&mip.routeCost,"oracle incomplete");
        for(auto strategy:strategies)for(auto backend:backends)for(int enhanced=0;enhanced<(strategy==BranchStrategy::RyanFoster?1:2);++enhanced) {
            BpOptions o(strategy,backend);
            if(enhanced){o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;
                o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.pricing.direction=PricingDirection::Bidirectional;}
            auto r=DVRP_BpController{}.solve(s,o);
            check(r.status==BpStatus::Optimal&&r.incumbent&&r.upperBound&&r.lowerBound,r.message);
            close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-7,"invalid certified bound");audit(all,*r.incumbent);
            check(r.firstIncumbentSeconds&&*r.firstIncumbentSeconds>=0&&*r.firstIncumbentSeconds<=r.seconds,"BP witness time missing");
            check(r.cgIntegerImprovements>0,"intermediate integer capture not exercised");
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
        }
    }
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"case required");const std::string c=argv[1];
        if(c=="screen")screen();else if(c=="limits")limits();else if(c=="fractional")fractional();else if(c=="modes")modes();
        else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<c<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
