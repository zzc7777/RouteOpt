// Full elementary LP/MIP and physical dynamic replay remain independent oracles.
#include "../cuts/cut_test_support.hpp"
#include "../cuts/cut_dynamic_audit.hpp"
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "solver.hpp"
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
int main(int argc,char** argv){try{if(argc>1&&std::string(argv[1])=="dynamic-real")return realDynamic(argc,argv);check(argc>=2,"case required");std::string mode=argv[1];if(mode=="random-range"){check(argc==4,"random-range first last");random(std::stoi(argv[2]),std::stoi(argv[3]));}else{check(argc==2,"case required");if(mode=="fixtures")fixtures();else if(mode=="random")random();else if(mode=="dynamic")dynamic();else if(mode=="limits")limits();else if(mode=="restricted")restricted();else throw std::runtime_error("unknown case");}std::cout<<mode<<" passed solves="<<solves<<" backward="<<backward<<" joins="<<joins<<" stages="<<stages<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
