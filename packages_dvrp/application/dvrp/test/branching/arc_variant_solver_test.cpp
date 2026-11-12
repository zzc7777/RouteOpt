// Full-route models with explicit branch rows; never use production filtering as oracle.
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "solver.hpp"
#include "arc_variant_oracle.hpp"
#include <iostream>
#include <sstream>
#include <limits>
using namespace ArcOracle;
using namespace RouteOpt;
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
void api(int code){check(code==0,"CPLEX API error "+std::to_string(code));}
struct Owner {RouteOpt::Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}};
std::optional<double> full(const EnumeratedStage& all,const BranchContext& c,bool mip){const auto& s=all.problem();const int nc=int(all.routes().size());
    std::vector<double> rhs(s.customers.size()+s.externalStarts.size(),1);for(const auto& d:c.decisions)rhs.push_back(std::get<ArcDecision>(d).use?1:0);
    if(!nc)return std::any_of(rhs.begin(),rhs.end(),[](double x){return x!=0;})?std::nullopt:std::optional<double>(0);
    auto col=[&](const StageRoute& r){std::vector<double>a;for(const auto& x:s.customers)a.push_back(covers(r,x.id));for(const auto& k:s.externalStarts)a.push_back(r.startKey==k.startKey);
        for(const auto& d:c.decisions)a.push_back(coefficient(r,std::get<ArcDecision>(d),c.strategy));return a;};
    Owner owner;auto& solver=owner.s;api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvFeasibilityTol(1e-8,true));api(solver.setEnvIntFeasTol(1e-8,true));api(solver.setEnvMIPGap(0,true));api(solver.setEnvMIPAbsGap(0));api(solver.setEnvTimeLimit(30));
    api(solver.newModel("four_arc_explicit_full",0,nullptr,nullptr,nullptr,nullptr,nullptr));api(solver.setModelSense(SOLVER_MIN_SENSE));
    const int nr=int(rhs.size());std::vector<int> zeros(nr);std::vector<char>senses(nr,SOLVER_EQUAL);
    api(solver.addConstraints(nr,0,zeros.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int>begins,indices;std::vector<double>values,costs;for(const auto& r:all.routes()){begins.push_back(int(indices.size()));costs.push_back(r.cost);auto a=col(r.route);
        for(int h=0;h<nr;++h)if(a[h]){indices.push_back(h);values.push_back(a[h]);}}
    std::vector<double>lo(nc),hi(nc,SOLVER_INFINITY);api(solver.addVars(nc,int(indices.size()),begins.data(),indices.data(),values.data(),costs.data(),lo.data(),hi.data(),nullptr,nullptr));
    if(mip){std::vector<char> types(nc,SOLVER_BINARY);api(solver.setVTypeArray(0,nc,types.data()));}api(solver.updateModel());
    for(int j=0;j<nc;++j){auto a=col(all.routes()[j].route);for(int h=0;h<nr;++h){double actual;api(solver.getCoeff(h,j,actual));close(actual,a[h],"explicit branch coefficient");}}
    api(mip?solver.mipOptimize():solver.optimize());int raw;api(solver.getStatus(&raw));auto status=RouteOpt::Solver::classifyStatus(raw,mip);
    if(status.termination==RouteOpt::SolverTermination::Infeasible)return {};
    check(status.termination==RouteOpt::SolverTermination::Optimal,"full model incomplete");double obj;api(solver.getObjVal(&obj));
    std::vector<double>x(nc),activity(nr);api(solver.getX(0,nc,x.data()));double cost=0;
    for(int j=0;j<nc;++j){check(x[j]>=-1e-8,"negative oracle primal");if(mip)close(x[j],std::round(x[j]),"fractional oracle MIP");auto a=col(all.routes()[j].route);for(int h=0;h<nr;++h)activity[h]+=a[h]*x[j];cost+=x[j]*costs[j];}
    for(int h=0;h<nr;++h)close(activity[h],rhs[h],"oracle row residual");close(cost,obj);return obj;
}
std::size_t bpCalls=0,nodeCalls=0;
void matrix(const StageProblem& s,int trial){const auto all=enumerateStage(s);const auto lp=solveFullLp(all);const auto mip=solveFullMip(all);
    for(auto strategy:strategies)for(auto backend:backends)for(bool heuristic:{false,true}){
        try{BpOptions o(strategy,backend);o.nodeCg.useHeuristicPricing=heuristic;auto r=DVRP_BpController{}.solve(s,o);++bpCalls;
            if(mip.solution.status==SolveStatus::Infeasible)check(r.status==BpStatus::Infeasible,r.message);
            else {check(mip.solution.status==SolveStatus::Optimal&&mip.routeCost,"oracle incomplete");check(r.status==BpStatus::Optimal&&r.incumbent&&r.upperBound&&r.lowerBound,r.message);
                close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-7,"invalid BP lower bound");auditRoutes(all,r.incumbent->routes,*mip.routeCost);
                if(!r.nodes.empty()&&r.nodes.front().lpObjective&&lp.routeCost)close(*r.nodes.front().lpObjective,*lp.routeCost,"root LP differs");}
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
            if(!heuristic)check(!r.lightPricingCalls&&!r.heavyPricingCalls,"heuristic off ignored");
            if(backend==PricingBackend::PlainLabeling)check(!r.pricingStatistics.graphBuilds,"plain built bucket graph");
        }catch(const std::exception& e){saveFailure(s,trial);throw std::runtime_error("trial="+std::to_string(trial)+" strategy="+std::string(branchStrategyName(strategy))+" backend="+std::to_string(int(backend))+" heuristic="+std::to_string(heuristic)+" "+e.what());}
    }
}
StageProblem fractional(){auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;for(auto& c:s.customers)c.location={10,0};return s;}
void random(){std::mt19937 rng(20261111);for(int t=0;t<100;++t)matrix(randomStage(rng,t),t);}
void fixtures(){matrix(fractional(),100);auto s=sample();matrix(s,101);s.customers.clear();matrix(s,102);s.externalStarts.clear();matrix(s,103);
    s=sample();s.customers[0].dueDate=0;matrix(s,104);s=sample();for(auto& c:s.customers){c.location={0,0};c.demand=c.serviceTime=0;}for(auto& k:s.externalStarts)k.location={0,0};matrix(s,105);}
void restricted(){std::mt19937 rng(7611);for(int t=0;t<40;++t){auto s=t==0?sample():randomStage(rng,t);const auto all=enumerateStage(s);
    for(auto strategy:strategies){auto choices=candidates(all,strategy);BranchContext c{7,strategy,{}};
        for(unsigned j=0,n=1+rng()%4;j<n&&!choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;c.decisions.push_back(a);}c=normalizeBranches(s,c);
        auto expected=full(all,c,false);for(auto backend:backends)for(bool heuristic:{false,true}){RootCgOptions o(backend);o.useHeuristicPricing=heuristic;
            auto r=DVRP_RootCgController{}.solve(s,c,o);++nodeCalls;if(!expected)check(r.status==RootCgStatus::LpInfeasible,"missing constrained infeasibility");
            else{check(r.status==RootCgStatus::LpConverged&&r.snapshot,r.message);close(*r.snapshot->lp.objective,*expected,"restricted LP");}}
        if(t<8&&!choices.empty()){auto parent=full(all,c,true);auto left=c,right=c;auto a=choices[rng()%choices.size()];a.use=false;left.decisions.push_back(a);a.use=true;right.decisions.push_back(a);
            auto l=full(all,left,true),r=full(all,right,true);double best=std::min(l.value_or(std::numeric_limits<double>::infinity()),r.value_or(std::numeric_limits<double>::infinity()));
            check(parent.has_value()==std::isfinite(best),"integer partition feasibility");if(parent)close(*parent,best,"integer partition value");}
    }}
}
void inheritance(){auto s=sample();for(auto strategy:strategies)for(auto backend:backends){RootCgOptions o(backend);o.useHeuristicPricing=true;StageSolveSession session(s);
    NodeState root{{0,strategy,{}},{}};auto parent=DVRP_NodeSolver{}.solve(session,root,o);check(parent.status==RootCgStatus::LpConverged,parent.message);
    auto choices=candidates(enumerateStage(s),strategy);check(!choices.empty(),"no candidate fixtures");auto a=choices[choices.size()/2];
    for(bool side:{true,false,true}){a.use=side;BranchContext c{7,strategy,{a}};c=normalizeBranches(s,c);
        auto warm=DVRP_NodeSolver{}.solve(session,{c,parent.inheritableRoutes},o);auto cold=DVRP_RootCgController{}.solve(s,c,o);check(warm.status==cold.status,"sibling inherited status");
        if(warm.status==RootCgStatus::LpConverged)close(*warm.snapshot->lp.objective,*cold.snapshot->lp.objective,"inherited LP");}
}}
void recovery(){auto s=sample();s.customers.resize(2);s.externalStarts.resize(1);const auto all=enumerateStage(s);
    for(auto strategy:strategies){RootCgResult cg;cg.stageId=s.stageId;cg.context={0,strategy,{}};cg.status=RootCgStatus::LpConverged;cg.snapshot.emplace();auto& snap=*cg.snapshot;
        auto& lp=snap.lp;lp.stageId=s.stageId;lp.modelRevision=3;lp.context=cg.context;lp.phase=RmpPhase::Cost;lp.status=RmpLpStatus::OptimalRmp;lp.artificialSum=0;lp.lambda={.4,.6,1};
        StageRoute r{0,{3,5}},empty{3,{}};auto cost=[&](const StageRoute& route){for(const auto& e:all.routes())if(e.route.startKey==route.startKey&&e.route.customerSequence==route.customerSequence)return e.cost;throw std::runtime_error("missing recovery route");};
        double c=cost(r),e=cost(empty);snap.columns={{0,r,c,0},{1,r,c,1},{2,empty,e,2}};lp.objective=c+e;lp.duals.emplace();lp.duals->stageId=s.stageId;lp.duals->modelRevision=3;lp.duals->context=cg.context;lp.duals->phase=lp.phase;
        snap.bound.emplace();auto& b=*snap.bound;b.stageId=s.stageId;b.modelRevision=3;b.context=cg.context;b.phase=lp.phase;b.rowCount=3;b.lowerBound=b.rmpObjective=c+e;b.gap=0;
        auto selection=selectCandidate(s,cg.context,lp,snap.columns);check(selection.status==BranchSelectionStatus::NoFractionalCandidate,selection.message);
        auto recovered=recoverIntegerRoutes(s,cg,selection);check(recovered.status==IntegerRecoveryStatus::Recovered&&recovered.witness,recovered.message);auditRoutes(all,recovered.witness->routes,c+e);
        auto bad=selection;bad.context.nodeId=99;check(recoverIntegerRoutes(s,cg,bad).status==IntegerRecoveryStatus::Error,"stale recovery accepted");
    }
}
void limits(){auto s=fractional();for(auto strategy:strategies)for(auto backend:backends){BpOptions o(strategy,backend);o.timeLimitSeconds=0;auto r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::TimeLimit,"time limit");
    o.timeLimitSeconds=60;o.maxNodes=0;r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::NodeLimit,"node limit");
    o.maxNodes=10000;o.maxCatalogRoutes=0;r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::ResourceLimit,"catalog limit");
    o.maxCatalogRoutes=100000;o.nodeCg.maxIterations=0;r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::IterationLimit,"iteration limit");
    o.nodeCg.maxIterations=10000;o.nodeCg.pricing.maxLabels=0;r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::ResourceLimit,"label limit");
    o.nodeCg.pricing.maxLabels=200000;r=DVRP_BpController{}.solve(s,o);check(r.status==BpStatus::Optimal&&r.incumbent,r.message);close(*r.upperBound,40);
    const auto all=enumerateStage(s);bool stopped=false;
    for(std::size_t count=1;count<r.nodesSolved;++count){auto limited=o;limited.maxNodes=count;auto partial=DVRP_BpController{}.solve(s,limited);
        check(partial.status==BpStatus::NodeLimit,"partial tree incorrectly closed");stopped=true;
        check(partial.lowerBound&&*partial.lowerBound<=40+1e-7,"partial tree lost valid lower bound");
        if(partial.incumbent){check(partial.upperBound&&*partial.upperBound>=40-1e-7,"invalid partial upper bound");auditRoutes(all,partial.incumbent->routes,*partial.upperBound);}}
    check(stopped,"fixture did not exercise an interrupted branch tree");
}}
void dynamic(){const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto strategy:strategies)for(auto backend:backends){BpOptions o(strategy,backend);auto r=DVRP_SimulationController{}.run(DynamicController(input,100,"four_arcs"),o);
        check(r.status==SimulationStatus::Completed&&r.stages.size()==3,"dynamic incomplete");close(r.finalState.cumulativeActualDistance,28);
        for(const auto& stage:r.stages){auto all=enumerateStage(stage.problem);auto mip=solveFullMip(all);check(stage.executed&&mip.routeCost,"stage incomplete");auditRoutes(all,stage.solution.routes,*mip.routeCost);}
        o.timeLimitSeconds=0;r=DVRP_SimulationController{}.run(DynamicController(input,100,"four_arcs"),o);check(r.status!=SimulationStatus::Completed,"timeout executed");close(r.finalState.cumulativeActualDistance,0);
    }
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");std::string name=argv[1];if(name=="random")random();else if(name=="fixtures")fixtures();else if(name=="restricted")restricted();else if(name=="inheritance")inheritance();else if(name=="recovery")recovery();else if(name=="limits")limits();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown case");std::cout<<"BP comparisons="<<bpCalls<<" constrained CG comparisons="<<nodeCalls<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
