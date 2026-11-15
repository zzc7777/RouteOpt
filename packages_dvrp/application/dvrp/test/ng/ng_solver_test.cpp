// Full bounded-walk LP is independent of production RMP, branch compiler and CG.
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "solver.hpp"
#include "ng_oracle.hpp"
#include <iostream>
using namespace NgOracle;
using namespace RouteOpt;
namespace RouteOpt::Application::DVRP::RootCgDetail {
    void validatePricingResult(const StageProblem&,const RmpLpResult&,const PricingResult&,PricingBackend);
}
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
void api(int code){check(!code,"CPLEX API error "+std::to_string(code));}
struct Owner {Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}};
std::optional<double> full(const NgState& ng,const BranchContext& c) {
    const auto& s=ng.data->stage;const auto routes=walks(ng,c);
    const int nr=int(s.customers.size()+s.externalStarts.size()+c.decisions.size()),nc=int(routes.size());
    if(!nr)return 0;if(!nc)return {};
    Owner owner;auto& solver=owner.s;api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));api(solver.setEnvFeasibilityTol(1e-8,true));api(solver.setEnvTimeLimit(30));
    api(solver.newModel("ng_walk_oracle",0,nullptr,nullptr,nullptr,nullptr,nullptr));api(solver.setModelSense(SOLVER_MIN_SENSE));
    std::vector<double> rhs(s.customers.size()+s.externalStarts.size(),1);for(const auto& d:c.decisions)rhs.push_back(std::get<ArcDecision>(d).use?1:0);
    std::vector<int> zero(nr);std::vector<char>senses(nr,SOLVER_EQUAL);api(solver.addConstraints(nr,0,zero.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int>beg,ind;std::vector<double>val,cost,lo(nc),hi(nc,SOLVER_INFINITY);
    for(const auto& r:routes) {
        beg.push_back(int(ind.size()));cost.push_back(r.cost);int h=0;
        auto add=[&](int n){if(n){ind.push_back(h);val.push_back(n);}++h;};
        for(const auto& x:s.customers)add(covers(r.route,x.id));for(const auto& k:s.externalStarts)add(r.route.startKey==k.startKey);
        for(const auto& d:c.decisions)add(coefficient(r.route,std::get<ArcDecision>(d),c.strategy));
    }
    api(solver.addVars(nc,int(ind.size()),beg.data(),ind.data(),val.data(),cost.data(),lo.data(),hi.data(),nullptr,nullptr));api(solver.updateModel());api(solver.optimize());
    int raw;api(solver.getStatus(&raw));auto status=Solver::classifyStatus(raw,false);
    if(status.termination==SolverTermination::Infeasible)return {};
    check(status.termination==SolverTermination::Optimal,"full ng LP incomplete");double obj;api(solver.getObjVal(&obj));return obj;
}
StageProblem fractional(){auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;for(auto& c:s.customers)c.location={10,0};return s;}
std::size_t bpCalls{},cgCalls{},augmentations{},mandatory{},fallbacks{};
void matrix(const StageProblem& s,int trial) {
    const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
    for(auto strategy:strategies)for(auto backend:backends)for(bool heuristic:{false,true})for(int mode:{0,1,2}) {
        BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=heuristic;o.nodeCg.ng.enabled=mode!=0;o.nodeCg.ng.initialSize=mode==2?8:1+trial%2;
        try {auto r=DVRP_BpController{}.solve(s,o);++bpCalls;
            if(mip.solution.status==SolveStatus::Infeasible)check(r.status==BpStatus::Infeasible,r.message);
            else {check(mip.routeCost && r.status==BpStatus::Optimal && r.incumbent && r.lowerBound && r.upperBound,r.message);
                close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-7,"invalid ng BP bound");auditRoutes(all,r.incumbent->routes,*mip.routeCost);}
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
            if(backend==PricingBackend::PlainLabeling)check(!r.pricingStatistics.graphBuilds,"plain built graph");
        }catch(const std::exception& e){saveFailure(s,trial);throw std::runtime_error("trial="+std::to_string(trial)+" strategy="+branchStrategyName(strategy)+" backend="+std::to_string(int(backend))+" mode="+std::to_string(mode)+" "+e.what());}
    }
}
void coefficients() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=10;auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);
    BranchContext c{7,BranchStrategy::AggregatedUndirectedEdge,{ArcDecision{{-1,C(3),C(5)},true}}};c=normalizeBranches(s,c);
    RmpOptions o;o.ng=ng;DVRP_RmpController rmp(data,c,o,{});
    const std::vector<StageRoute> routes{{0,{3,5,3}},{0,{5}},{0,{8}}};
    check(!routeAllowed(routes[1],c),"counterexample not outside old per-route filter");rmp.addRoutes(routes);
    auto model=rmp.inspectModel();check(model.rows.size()==4 && model.columns.size()==7,"new artificial row missing");
    auto coeff=[&](int col,int row){for(auto [h,v]:model.columns[col].coefficients)if(h==row)return v;return 0.;};
    close(coeff(4,0),2);close(coeff(4,3),2);close(coeff(5,1),1);close(coeff(5,3),0);
    auto lp=rmp.solveLp();check(lp.status==RmpLpStatus::OptimalRmp && *lp.artificialSum<1e-7,lp.message);rmp.enterCostPhase();lp=rmp.solveLp();
    close(lp.lambda[0],.5);close(lp.lambda[1],.5);close(lp.lambda[2],1);check(lp.duals->branches.size()==1,"branch dual missing");
    auto selection=selectCandidate(s,c,lp,rmp.columns());
    check(selection.status==BranchSelectionStatus::CandidateFound,"ng candidate rejected legitimate LP");
    // Consumer unit fixture only: zero is a valid cost LB, NOT a claim this RMP is closed.
    RootCgResult snapshot;snapshot.stageId=s.stageId;snapshot.context=c;snapshot.ng=ng;snapshot.status=RootCgStatus::LpConverged;
    RootCgBound b;b.stageId=s.stageId;b.context=c;b.modelRevision=lp.modelRevision;b.stamp=lp.stamp;b.phase=lp.phase;b.rowCount=4;b.rmpObjective=*lp.objective;b.gap=*lp.objective;
    snapshot.snapshot=RootCgSnapshot{lp,rmp.columns(),b};
    auto recovery=recoverIntegerRoutes(s,snapshot,selection);
    check(recovery.status==IntegerRecoveryStatus::NotRecovered,"ng LP column was subjected to elementary 1-side filter during recovery");
    DVRP_PricingController p(data,c);p.bindNg(ng);PricingOptions po;auto answer=p.price(*lp.duals,po);check(answer.status==PricingStatus::Complete,answer.message);
    auto oracle=walks(*ng,c);for(const auto& k:answer.starts){double best=1e100;for(const auto& r:oracle)if(r.route.startKey==k.startKey)best=std::min(best,rc(r,*lp.duals));close(*k.minimumReducedCost,best);}
    DVRP_RmpController sameDomain(data,c,o,{});sameDomain.addRoutes(routes);sameDomain.solveLp();sameDomain.enterCostPhase();auto fresh=sameDomain.solveLp();
    bool rejected=false;try{RootCgDetail::validatePricingResult(s,fresh,answer,PricingBackend::PlainLabeling);}catch(...){rejected=true;}
    check(rejected,"pricing proof from another RMP generation accepted");
    auto bad=*lp.duals;bad.branches.clear();check(p.price(bad,po).status==PricingStatus::Error,"missing branch dual accepted");
    auto ng2=fullNgState(*ng);RmpOptions o2;o2.ng=ng2;DVRP_RmpController newer(data,c,o2,{});auto other=newer.solveLp();check(other.stamp!=lp.stamp,"new model reuses evidence identity");
}
void random(){std::mt19937 rng(20261114);for(int t=0;t<100;++t)matrix(randomStage(rng,t),t);}
void fixtures(){matrix(fractional(),100);matrix(sample(),101);auto s=sample();s.customers.clear();matrix(s,102);s.externalStarts.clear();matrix(s,103);s=sample();s.customers[0].dueDate=0;matrix(s,104);}
void restricted() {
    std::mt19937 rng(891114);
    for(int t=0;t<50;++t) {
        auto s=t?randomStage(rng,t):sample();const auto elementary=enumerateStage(s);
        for(auto strategy:strategies) {
            auto choices=candidates(elementary,strategy);BranchContext c{9,strategy,{}};
            for(int j=0;j<3&&!choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;c.decisions.push_back(a);}c=normalizeBranches(s,c);
            auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1+t%2);auto expected=full(*ng,c);
            for(auto backend:backends)for(bool heuristic:{false,true}) {
                RootCgOptions o(backend);o.ng.enabled=true;o.ng.initialSize=1+t%2;o.ng.maxAugmentationRounds=0;o.useHeuristicPricing=heuristic;
                auto r=DVRP_RootCgController{}.solve(s,c,o);++cgCalls;
                if(!expected)check(r.status==RootCgStatus::LpInfeasible,r.message);
                else {check(r.status==RootCgStatus::LpConverged && r.snapshot,r.message);close(*r.snapshot->lp.objective,*expected,"fixed ng LP differs");check(r.snapshot->bound->lowerBound<=*expected+1e-7,"invalid ng bound");
                    check(r.snapshot->bound->rowCount==s.customers.size()+s.externalStarts.size()+ngBranchRows(c).size(),"bound omitted branch rows");}
            }
        }
    }
}
void augmentation() {
    auto s=sample();s.externalStarts.clear();s.customers.push_back({17,{10,0},1,0,90,0});
    s.originStart.remainingCapacity=4;for(auto& c:s.customers)c.location={10,0};
    for(auto backend:backends)for(int mode=0;mode<4;++mode) {
        StageSolveSession session(s);auto ng=makeNgState(session.data(),1);
        const auto strategy=mode<2?BranchStrategy::StartDirectedArc:BranchStrategy::StartUndirectedEdge;
        NodeState node{{0,strategy,{}},session.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng};
        RootCgOptions o(backend);o.ng.enabled=true;o.ng.initialSize=1;o.ng.maxAugmentationRounds=mode==1?3:0;
        o.ng.augmentationTimeFraction=1;o.ng.minimumRelativeImprovement=0;o.addInitialRoutes=false;
        if(mode==3)o.ng.mandatoryRoundsBeforeFull=0;
        auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        close(*r.snapshot->lp.objective,20);check(r.snapshot->bound->lowerBound<=20,"augmentation bound");
        if(mode==0) {
            bool repeated=false;for(std::size_t j=0;j<r.snapshot->columns.size();++j)
                if(r.snapshot->lp.lambda[j]>0&&hasRepeatedCustomers(r.snapshot->columns[j].route))repeated=true;
            check(repeated && selectCandidate(s,node.context,r.snapshot->lp,r.snapshot->columns).status==BranchSelectionStatus::CandidateFound,"ng LP was forced elementary before safe branching");
        } else {
            check(r.ngFilteredColumns>0,"invalid old columns not filtered");
            if(mode==1)check(r.ngAugmentations>0,"ordinary augmentation unexercised");
            else check(r.ngMandatoryAugmentations>0,"mandatory augmentation unexercised");
            if(mode==3)check(r.ngFullFallbacks>0,"full memory fallback unexercised");
        }
        check(ng->revision==1&&ng->neighborhoods[1].count()==1,"parent snapshot mutated");
        if(mode==3) {
            auto rebuild=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& it){return it.action=="mandatory ng refinement";});
            check(rebuild!=r.iterations.end(),"missing rebuild checkpoint");o.maxIterations=rebuild->iteration;
            auto interrupted=DVRP_NodeSolver{}.solve(session,node,o);
            check(interrupted.status==RootCgStatus::IterationLimit&&interrupted.retainedLowerBound
                &&*interrupted.retainedLowerBound<=20&&!interrupted.snapshot,"rebuild interruption lost bound or kept stale closure");
        }
        augmentations+=r.ngAugmentations;mandatory+=r.ngMandatoryAugmentations;fallbacks+=r.ngFullFallbacks;
    }
}
void inheritance() {
    auto s=sample();for(auto strategy:strategies)for(auto backend:backends) {
        StageSolveSession session(s);RootCgOptions o(backend);o.ng.enabled=true;o.ng.initialSize=1;
        NodeState root{{0,strategy,{}},{},{}};auto parent=DVRP_NodeSolver{}.solve(session,root,o);check(parent.status==RootCgStatus::LpConverged,parent.message);
        auto original=parent.ng->neighborhoods;const int key=aggregate(strategy)?-1:0;
        for(bool side:{true,false,true}) {BranchContext c{7,strategy,{ArcDecision{{key,C(3),C(5)},side}}};c=normalizeBranches(s,c);
            auto warm=DVRP_NodeSolver{}.solve(session,{c,parent.inheritableRoutes,parent.ng},o);
            auto cold=DVRP_NodeSolver{}.solve(session,{c,{},parent.ng},o);check(warm.status==cold.status,"sibling ng status mismatch");
            if(warm.status==RootCgStatus::LpConverged)close(*warm.snapshot->lp.objective,*cold.snapshot->lp.objective);
            check(original==parent.ng->neighborhoods,"child mutated parent ng");}
        StageSolveSession other(s);check(DVRP_NodeSolver{}.solve(other,{{0,strategy,{}},{},parent.ng},o).status==RootCgStatus::Error,"cross-session ng accepted");
    }
}
void limits(){for(auto strategy:strategies)for(auto backend:backends) {
    auto s=fractional();BpOptions o(strategy,backend);o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
    for(int k=0;k<5;++k){auto x=o;if(k==0)x.timeLimitSeconds=0;if(k==1)x.maxNodes=0;if(k==2)x.maxCatalogRoutes=0;if(k==3)x.nodeCg.maxIterations=0;if(k==4)x.nodeCg.pricing.maxLabels=0;
        auto r=DVRP_BpController{}.solve(s,x);check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"interruption claimed proof");check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"failure leaked model");}
    auto good=DVRP_BpController{}.solve(s,o);check(good.status==BpStatus::Optimal,good.message);close(*good.upperBound,40);
    o.maxNodes=1;auto partial=DVRP_BpController{}.solve(s,o);check(partial.status==BpStatus::NodeLimit&&partial.lowerBound&&*partial.lowerBound<=40,"node interruption loses bound");
}BpOptions rf(BranchStrategy::RyanFoster,PricingBackend::PlainLabeling);rf.nodeCg.ng.enabled=true;check(DVRP_BpController{}.solve(sample(),rf).status==BpStatus::Error,"RF ng silently enabled");}
void dynamic(){const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto strategy:strategies)for(auto backend:backends){BpOptions o(strategy,backend);o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
        auto r=DVRP_SimulationController{}.run(DynamicController(input,100,"ng_three_events"),o);check(r.status==SimulationStatus::Completed&&r.stages.size()==3,r.message);close(r.finalState.cumulativeActualDistance,28);
        for(const auto& stage:r.stages){auto all=enumerateStage(stage.problem);auto mip=solveFullMip(all);check(stage.executed&&mip.routeCost,"incomplete dynamic stage");auditRoutes(all,stage.solution.routes,*mip.routeCost);}
        o.timeLimitSeconds=0;r=DVRP_SimulationController{}.run(DynamicController(input,100,"ng_stop"),o);check(r.status!=SimulationStatus::Completed,"timeout continued");close(r.finalState.cumulativeActualDistance,0);
    }
    std::mt19937 rng(20261114);std::size_t audited=0;
    for(int t=0;t<8;++t) {
        std::vector<std::vector<double>> rows{{0,0,0,0,0,1000,0,0}};
        for(int i=1;i<=5;++i)rows.push_back({double(i),double(1+rng()%10),double(rng()%4),1,0,900,double(rng()%20),i<=3?0.:i==4?5.:15.});
        for(auto strategy:strategies)for(auto backend:backends) {
            BpOptions o(strategy,backend);o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;
            auto r=DVRP_SimulationController{}.run(DynamicController(rows,3,"ng_random_events"),o);check(r.status==SimulationStatus::Completed,r.message);
            for(const auto& stage:r.stages){auto all=enumerateStage(stage.problem);auto mip=solveFullMip(all);check(stage.executed&&mip.routeCost,"random dynamic oracle");auditRoutes(all,stage.solution.routes,*mip.routeCost);++audited;}
        }
    }
    std::cout<<"random dynamic runs=64 audited stages="<<audited<<'\n';
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");std::string name=argv[1];if(name=="coefficients")coefficients();else if(name=="random")random();else if(name=="fixtures")fixtures();else if(name=="restricted")restricted();else if(name=="augmentation")augmentation();else if(name=="inheritance")inheritance();else if(name=="limits")limits();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown test");std::cout<<"BP="<<bpCalls<<" CG="<<cgCalls<<" augmentation="<<augmentations<<" mandatory="<<mandatory<<" fallback="<<fallbacks<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
