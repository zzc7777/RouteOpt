// A11 bounded tests. Route universes and integer audits are independent of ng CG.
#include "bp_controller.hpp"
#include "node_cg_internal.hpp"
#include "simulation_controller.hpp"
#include "ng_oracle.hpp"
#include <iostream>
#include <limits>
using namespace NgOracle;
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
StageProblem fractional() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;
    for(auto& c:s.customers)c.location={10,0};
    // A zero-cost singleton is disconnected from the fractional customer triangle.
    s.customers.push_back({17,{0,0},2,0,90,0});return s;
}
RootCgOptions options(PricingBackend backend) {
    RootCgOptions o(backend);o.ng.enabled=true;o.ng.initialSize=8;
    o.ng.adaptive.enabled=true;o.ng.adaptive.softTimeFactor=10000;
    o.ng.adaptive.hardTimeFactor=10000;return o;
}
void memory() {
    auto s=sample();s.originStart.remainingCapacity=10;
    s.customers.push_back({17,{7,0},1,0,90,0});
    s.customers.push_back({24,{9,0},1,0,90,0});
    auto data=std::make_shared<const StageData>(s);auto old=makeNgState(data,5);
    const std::vector<StageRoute> routes{{0,{3,5}},{3,{5,8}},{42,{8,17}},{0,{17,3}},{0,{3,24}}};
    auto reduced=reduceNgBySupport(*old,routes,{.5,.5,.5,.5,0});
    check(bool(reduced)&&reduced->revision>old->revision,"support reduction missing");
    check(reduced->neighborhoods.at(data->index.at(24)).count()==1,"zero-weight edge retained");
    check(reduced->neighborhoods.at(data->index.at(3)).count()==3,"customer/start ID collision");
    const auto all=enumerateStage(s);
    for(const auto& route:all.routes()) {
        check(allowedWalk(route.route,*old,{}),"old memory removed elementary route");
        check(allowedWalk(route.route,*reduced,{}),"reduction removed elementary route");
    }
    // Independent cycle criterion: i is forgotten on 3-5-8-17-3 after shrinking.
    StageRoute cycle{0,{3,5,8,17,3}};
    check(!allowedWalk(cycle,*old,{})&&allowedWalk(cycle,*reduced,{}),"reduction did not enlarge the walk domain");
    auto stronger=strengthenNgSupport(*reduced,{cycle},5,0);
    check(bool(stronger)&&!allowedWalk(cycle,*stronger,{}),"shortest cycle not removed beyond soft length");
    check(!strengthenNgSupport(*reduced,{cycle},1,8),"atomic cap bypassed");
    auto restored=restoreNgState(*stronger,*old);
    check(restored->revision>stronger->revision&&restored->neighborhoods==old->neighborhoods,"rollback reused identity or wrong memory");
    check(old->revision==1&&old->neighborhoods.at(1).count()==5,"parent memory mutated");
    bool bad=false;try{auto other=makeNgState(std::make_shared<const StageData>(s),5);restoreNgState(*restored,*other);}catch(...){bad=true;}
    check(bad,"cross-stage rollback accepted");
    auto overflow=*restored;overflow.revision=std::numeric_limits<std::size_t>::max();bad=false;
    try{restoreNgState(overflow,*old);}catch(...){bad=true;}check(bad,"revision overflow accepted");
    auto noSupport=reduceNgBySupport(*old,{},{});check(bool(noSupport),"empty LP support reduction missing");
    for(int i=1;i<=data->n();++i)check(noSupport->neighborhoods[i].count()==1,"self memory lost");
}
void recovery() {
    NodeCgDetail::NgProgress progress;progress.referenceSeconds=30.;
    progress.observeDssrPass(3.);close(progress.referenceSeconds,3.);
    ++progress.recoveryRounds;progress.observeDssrPass(7.);
    ++progress.recoveryRounds;progress.observeDssrPass(1.);
    close(progress.referenceSeconds,7.);
    auto s=fractional();const auto all=enumerateStage(s);const auto full=solveFullLp(all);
    check(full.routeCost.has_value(),"full LP oracle failed");close(*full.routeCost,30);
    for(auto backend:backends) {
        StageSolveSession session(s);NodeState root{{0,BranchStrategy::StartDirectedArc,{}}};
        auto o=options(backend);auto answer=DVRP_NodeSolver{}.solve(session,root,o);
        check(answer.status==RootCgStatus::LpConverged&&answer.snapshot,answer.message);
        close(*answer.snapshot->lp.objective,*full.routeCost);
        check(answer.ngReductions==1&&answer.ngMemoryEntriesRemoved>0,"actual CG reduction not exercised");
        check(answer.ngRollbacks==0,"ample-budget reduction rolled back");
        check(std::any_of(answer.iterations.begin(),answer.iterations.end(),[](const auto& it){
            return it.ngDecision=="recovered" && it.ngPassSeconds>=0. && it.ngReferenceSeconds>0.;
        }),"missing successful ng recovery observation");
        check(std::any_of(answer.iterations.begin(),answer.iterations.end(),[](const auto& it){
            return it.pricingStatistics && it.pricingWork==RootPricingWork::NgRecovery;
        }),"missing pricing on the reduced domain");
        check(answer.snapshot->bound&&answer.snapshot->bound->lowerBound<=*full.routeCost+1e-6,"recovered bound invalid");
        const auto oldRevision=answer.ng->revision;const auto memory=answer.ng->neighborhoods;
        for(bool side:{false,true,false}) {
            BranchContext branch{7,BranchStrategy::StartDirectedArc,{ArcDecision{{0,C(3),C(5)},side}}};
            branch=normalizeBranches(s,branch);
            auto warm=DVRP_NodeSolver{}.solve(session,{branch,answer.inheritableRoutes,answer.ng},o);
            auto cold=DVRP_NodeSolver{}.solve(session,{branch,{},answer.ng},o);
            check(warm.status==cold.status,"sibling adaptive status differs");
            if(warm.status==RootCgStatus::LpConverged)close(*warm.snapshot->lp.objective,*cold.snapshot->lp.objective);
            check(answer.ng->revision==oldRevision&&answer.ng->neighborhoods==memory,"child changed parent memory");
        }
    }
}
void rollback() {
    for(auto backend:backends) {
        auto s=fractional();StageSolveSession session(s);auto original=makeNgState(session.data(),8);
        NodeState root{{0,BranchStrategy::StartDirectedArc,{}},{},original};auto o=options(backend);
        o.ng.adaptive.softTimeFactor=0;o.ng.adaptive.hardTimeFactor=0;
        auto r=DVRP_NodeSolver{}.solve(session,root,o);
        check(r.status==RootCgStatus::LpConverged&&r.snapshot,r.message);close(*r.snapshot->lp.objective,30);
        check(r.ngReductions==1&&r.ngRollbacks==1,"deterministic reduction rollback missing");
        check(r.ng->revision>original->revision+1&&r.ng->neighborhoods==original->neighborhoods,"rollback identity/content wrong");
        const auto rolled=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& it){return it.ngRolledBack;});
        check(rolled!=r.iterations.end()&&r.iterations.back().iteration>rolled->iteration,"rollback returned an old closure");
        check(rolled->ngDecision=="rollback" && rolled->ngReferenceSeconds>0. && rolled->ngPassSeconds>=0.,
              "rollback was reported as a completed ng pass");
        check(std::any_of(rolled+1,r.iterations.end(),[](const auto& it){
            return it.pricingStatistics && it.pricingWork==RootPricingWork::NgRollback;
        }),"missing pricing on the restored domain");

        // A selective augmentation filters both old non-elementary columns.
        // Rollback must restore those exact stage RouteIds, not merely seed singletons.
        auto c=sample();c.externalStarts.clear();c.originStart.remainingCapacity=4;
        c.customers.push_back({17,{10,0},1,0,90,0});for(auto& x:c.customers)x.location={10,0};
        StageSolveSession cycleSession(c);auto sparse=makeNgState(cycleSession.data(),1);
        auto ids=cycleSession.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}});
        NodeState cyclic{{0,BranchStrategy::StartDirectedArc,{}},ids,sparse};o.ng.initialSize=1;o.addInitialRoutes=false;
        auto a=DVRP_NodeSolver{}.solve(cycleSession,cyclic,o);
        check(a.status==RootCgStatus::LpConverged&&a.snapshot,a.message);close(*a.snapshot->lp.objective,20);
        check(a.ngAugmentations==1&&a.ngRollbacks==1&&a.ngFilteredColumns>=2,"augmentation rollback not exercised");
        for(auto id:ids)check(std::find(a.inheritableRoutes.begin(),a.inheritableRoutes.end(),id)!=a.inheritableRoutes.end(),"rollback lost saved RouteId");
        check(a.ng->neighborhoods==sparse->neighborhoods&&sparse->revision==1,"augmentation rollback changed parent");
        auto hard=o;hard.timeLimitSeconds=0;auto stopped=DVRP_NodeSolver{}.solve(cycleSession,cyclic,hard);
        check(stopped.status==RootCgStatus::TimeLimit&&!stopped.snapshot,"hard cutoff became recoverable soft rollback");
        auto retry=DVRP_NodeSolver{}.solve(cycleSession,cyclic,o);
        // callPricingAtBeg is once per successful root, not once per solve().
        // The zero-second stop above precedes beginRootNg and cannot reopen it.
        check(retry.status==RootCgStatus::LpConverged&&retry.snapshot&&!retry.rootNgPreprocessStarted&&
              !retry.ngRollbacks&&cycleSession.rootNgState()==RootNgRunState::Completed,
              "completed root preprocessing restarted");
        close(*retry.snapshot->lp.objective,20);
        check(retry.ng->neighborhoods==sparse->neighborhoods,"retry changed saved ng");
        for(auto id:ids)check(std::find(retry.inheritableRoutes.begin(),retry.inheritableRoutes.end(),id)!=
            retry.inheritableRoutes.end(),"retry lost saved RouteId");

        // Interrupt *inside* the first root, then re-use that exact session.
        StageSolveSession first(c);auto memory=makeNgState(first.data(),1);
        const auto saved=first.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}});
        NodeState initial{{0,BranchStrategy::StartDirectedArc,{}},saved,memory};
        auto limited=o;limited.pricing.maxLabels=0;
        auto interrupted=DVRP_NodeSolver{}.solve(first,initial,limited);
        check(interrupted.status==RootCgStatus::ResourceLimit&&interrupted.snapshot&&
              !interrupted.snapshot->bound&&!interrupted.retainedLowerBound,
              "the first incomplete pricing should retain the LP only: "+interrupted.message);
        check(interrupted.rootNgPreprocessStarted&&first.rootNgState()==RootNgRunState::Interrupted,
              "interrupted root was marked complete");
        auto fresh=DVRP_NodeSolver{}.solve(first,initial,o);
        check(fresh.status==RootCgStatus::LpConverged&&fresh.snapshot&&fresh.rootNgPreprocessStarted&&
              fresh.ngAugmentations==1&&fresh.ngRollbacks==1&&first.rootNgState()==RootNgRunState::Completed,
              "failed call contaminated retry: "+fresh.message);
        close(*fresh.snapshot->lp.objective,20);
        check(memory->revision==1&&fresh.ng->neighborhoods==memory->neighborhoods,"retry mutated parent ng");
        for(auto id:saved)check(std::find(fresh.inheritableRoutes.begin(),fresh.inheritableRoutes.end(),id)!=
            fresh.inheritableRoutes.end(),"retry rollback lost RouteId");
    }
}
void matrix() {
    std::mt19937 rng(20261203);std::vector<StageProblem> stages{fractional(),sample()};
    for(int i=0;i<6;++i)stages.push_back(randomStage(rng,i));
    std::size_t calls=0;
    for(const auto& s:stages) {
        const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        for(auto strategy:strategies)for(auto backend:backends) {
            BpOptions o(strategy,backend);o.nodeCg=options(backend);o.nodeCg.ng.initialSize=2;
            auto r=DVRP_BpController{}.solve(s,o);++calls;
            if(mip.solution.status==SolveStatus::Infeasible)check(r.status==BpStatus::Infeasible,r.message);
            else {
                check(r.status==BpStatus::Optimal&&r.incumbent&&r.upperBound&&r.lowerBound&&mip.routeCost,r.message);
                close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-6,"adaptive BP invalid bound");
                auditRoutes(all,r.incumbent->routes,*mip.routeCost);
            }
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"adaptive model leak");
            if(backend==PricingBackend::PlainLabeling)check(!r.pricingStatistics.graphBuilds,"plain built graph");
        }
    }
    std::cout<<"independent BP/MIP comparisons="<<calls<<'\n';
}
void dynamic() {
    const std::vector<std::vector<double>> rows{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},
        {2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto strategy:strategies)for(auto backend:backends) {
        BpOptions o(strategy,backend);o.nodeCg=options(backend);o.nodeCg.ng.initialSize=1;
        auto r=DVRP_SimulationController{}.run(DynamicController(rows,100,"adaptive_ng_events"),o);
        check(r.status==SimulationStatus::Completed&&r.stages.size()==3,r.message);close(r.finalState.cumulativeActualDistance,28);
        for(const auto& stage:r.stages) {const auto all=enumerateStage(stage.problem);const auto mip=solveFullMip(all);
            check(stage.executed&&mip.routeCost,"stage not executed");auditRoutes(all,stage.solution.routes,*mip.routeCost);}
        o.timeLimitSeconds=0;r=DVRP_SimulationController{}.run(DynamicController(rows,100,"adaptive_ng_hard_stop"),o);
        check(r.status!=SimulationStatus::Completed,"hard timeout executed stage");close(r.finalState.cumulativeActualDistance,0);
    }
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"case required");std::string name=argv[1];
        if(name=="memory")memory();else if(name=="recovery")recovery();else if(name=="rollback")rollback();
        else if(name=="matrix")matrix();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown test");
        std::cout<<"adaptive ng "<<name<<" passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
