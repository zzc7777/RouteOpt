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
    if(!cut.byStart.empty()) {
        auto local=cut;const auto& rule=cut.byStart.at(route.startKey);
        local.byStart.clear();local.memoryMode=rule.memoryMode;
        local.memory=rule.memory;local.arcMemory=rule.arcMemory;
        return independentCoefficient(route,state,local);
    }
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

// Six-column fixture: each vehicle contributes only 0.5. The common
// customer row, for {1,2,3} sees 1.5 > 1 across the three starts.
void perStart() {
    using Mode=Cuts::LmMemoryMode;
    auto s=sample();s.originStart.remainingCapacity=5;
    s.customers.clear();
    for(int i=1;i<=5;++i)s.customers.push_back({i,{10,0},1,0,90,0});
    s.externalStarts={{42,StartKind::External,99,{0,0},10,3},
                      {77,StartKind::External,88,{0,0},10,3}};
    StageSolveSession session(s);
    auto model=session.makeRmp({},{});
    const std::vector<StageRoute> support{{0,{1,3}},{0,{4,5}},{42,{1,4,2}},{42,{}},{77,{2,5,3}},{77,{}}};
    model->addRoutes(support);
    const auto phase=model->solveLp();
    check(phase.status==RmpLpStatus::OptimalRmp && phase.artificialSum,phase.message);
    close(*phase.artificialSum,0);
    model->enterCostPhase();
    const auto lp=model->solveLp();
    check(lp.status==RmpLpStatus::OptimalRmp && lp.lambda.size()==6,lp.message);
    for(double x:lp.lambda)close(x,.5);
    Cuts::LmSrcSeparationOptions options;
    options.perStart=true;options.maxBaseSize=3;options.maxUpdates=8;
    options.startModes={{0,Mode::Node},{42,Mode::Node},{77,Mode::Node}};
    // {2,4,5} is also violated. Isolate the specified base rather than
    // relying on heuristic tie-breaking among equally violated candidates.
    auto selected=[&] {
        auto batch=separateLmSrcCuts(session.data(),lp,model->columns(),options);
        std::erase_if(batch.candidates,[](const auto& candidate){
            return candidate.definition.customers!=std::vector<int>({1,2,3});
        });
        return batch;
    };
    auto batch=selected();
    check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==1,batch.message);
    close(batch.candidates.front().violation,.5);
    auto nodes=session.withSeparatedLmSrcCuts(batch,lp,model->columns());
    check(nodes->definitions.size()==1,"split the global row");
    const auto& c=nodes->definitions.front();
    check(c.rhs==1 && c.customers==std::vector<int>({1,2,3}) && c.byStart.size()==3,"wrong global customer base");
    check(c.byStart.at(0).memory==std::vector<int>({1,2,3}) &&
          c.byStart.at(42).memory==std::vector<int>({1,2,3,4}) &&
          c.byStart.at(77).memory==std::vector<int>({1,2,3,5}),"foreign support leaked into node memory");
    const std::vector<int> seq{1,4,2};
    check(cutCoefficient(c,seq,42)==1 && cutCoefficient(c,seq,77)==0,"key not used for identical sequences");
    NodeCgDetail::Rank1SupportHistory history;
    NodeCgDetail::rememberRank1Support(history,lp,model->columns());
    Cuts::SeparationBudget zero;zero.maxWork=0;
    check(convertLmSrcHistoryToArc(session.data(),nodes,history,zero,77)==nodes,"partial conversion published");
    const auto mixed=convertLmSrcHistoryToArc(session.data(),nodes,history,{},77);
    const auto& x=mixed->definitions.front();
    check(mixed->revision==nodes->revision+1 && x.id==c.id && x.byStart.at(77).memoryMode==Mode::Arc &&
          c.byStart.at(77).memoryMode==Mode::Node && x.byStart.at(42)==c.byStart.at(42) &&
          x.byStart.at(0)==c.byStart.at(0),"conversion affected another start or changed cut identity");
    check(cutCoefficient(x,seq,77)==0,"converted arc memory used another start's support");
    const auto inherited=NodeCgDetail::initialStartModes(s,model->columns(),options,false,
        BidirectionalSplitResource::Time,mixed.get());
    check(inherited.at(42)==Mode::Node && inherited.at(77)==Mode::Arc,"child lost scoped modes");
    options.startModes=inherited;
    batch=selected();
    check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==1,batch.message);
    close(batch.candidates.front().violation,.5);
    const auto direct=session.withSeparatedLmSrcCuts(batch,lp,model->columns());
    for(auto state:{mixed,direct}) {
        const auto& row=state->definitions.front();
        check(row.byStart.at(77).memoryMode==Mode::Arc,"wrong constructed mode");
        double lhs=0;
        for(std::size_t i=0;i<support.size();++i) {
            const auto& route=support[i];
            const auto a=cutCoefficient(row,route.customerSequence,route.startKey);
            check(a==(i%2==0?1:0),"unexpected scoped support coefficient");
            lhs+=a*lp.lambda[i];
        }
        close(lhs,1.5);
    }
}

void perStartSwitch() {
    using Mode=Cuts::LmMemoryMode;
    auto s=fractional();
    s.externalStarts.push_back({42,StartKind::External,99,{0,0},10,0});
    RootCgOptions o(PricingBackend::BucketGraph);
    o.pricing.direction=PricingDirection::Bidirectional;
    o.cuts.mode=CutMode::LmSrc;o.cuts.lm.perStart=true;
    o.routeoptSchedule=o.cuts.routeoptSchedule=true;
    o.cuts.management.enabled=false;
    // The threshold uses a separate mean for each pool, not a stage average.
    std::vector<RmpColumn> lengths(3);
    lengths[0].route.startKey=0;lengths[0].route.customerSequence.resize(9,3);
    lengths[1].route.startKey=42;lengths[1].route.customerSequence.resize(2,3);
    lengths[2].route.startKey=42;
    const auto modes=NodeCgDetail::initialStartModes(s,lengths,o.cuts.lm,true,
        BidirectionalSplitResource::Capacity,nullptr);
    check(modes.at(0)==Mode::Arc && modes.at(42)==Mode::Node,"route-length policy mixed starts");
    const BranchContext ctx{0,BranchStrategy::StartDirectedArc,{}};
    const auto expected=solveFullMip(enumerateStage(s));
    auto solve=[&](const StageProblem& stage){
        auto result=DVRP_RootCgController{}.solve(stage,ctx,o);++cgCalls;
        check(result.status==RootCgStatus::IntegerGapClosed && result.retainedLowerBound &&
              result.pruningUpperBound && result.incumbent,result.message);
        check(result.cutStatistics.newLm>0 && result.cuts,"no real cut round");
        const auto full=solveFullMip(enumerateStage(stage));
        close(*result.retainedLowerBound,*full.routeCost);
        close(*result.pruningUpperBound,*full.routeCost);
        close(result.incumbent->routeCost,*full.routeCost);
        close(fullLp(stage,result),*full.routeCost);
        return result;
    };
    auto regular=solve(s);
    check(regular.cuts->definitions.front().byStart.size()==2,"automatic per-start cut missing");
    // A zero directional allowance deliberately interrupts labeling, not the stage.
    // Each accepted conversion must rebuild the model and re-price on its own.
    o.cuts.nodeMemoryPricingSeconds=0.;
    auto retry=solve(s);
    check(retry.cutStatistics.arcConversions>0 && !retry.cutStatistics.roundRollbacks,"missing scoped retry");
    std::set<int> changed;
    for(const auto& it:retry.iterations)if(it.action.starts_with("convert node cut memory")) {
        auto pos=it.action.find(" start=");
        check(pos!=std::string::npos,"unattributed conversion");
        const int key=std::stoi(it.action.substr(pos+7));
        check(changed.insert(key).second && (key==0 || key==42),"converted a start twice");
    }
    for(const auto& c:retry.cuts->definitions)for(const auto& [key,m]:c.byStart)
        check((m.memoryMode==Mode::Arc)==changed.contains(key),"trial changed the wrong start");
    check(*retry.retainedLowerBound<=*expected.routeCost+1e-7,"scoped retry invalid lower bound");
    o.cuts.nodeMemoryPricingSeconds=6.;
    BpOptions bp(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);
    bp.nodeCg=o;
    verified(s,DVRP_BpController{}.solve(s,bp),expected);
    s.externalStarts.clear();
    const auto one=solve(s);
    o.cuts.lm.perStart=false;
    const auto shared=solve(s);
    check(one.cuts->definitions.front().byStart.empty() && one.cutLoop.startModes.empty(),"one-start C did not reuse A");
    close(*one.pruningUpperBound,*shared.pruningUpperBound);
    close(*one.retainedLowerBound,*shared.retainedLowerBound);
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
    // Two vehicles are still en route with their full capacity committed when
    // three requests appear. Their direct returns remain distinct LP columns.
    const Input twoVehicles{{0,0,0,0,0,1000,0,0},{1,10,0,2,0,900,20,0},{2,10,0,2,0,900,20,0},
                            {3,10,0,1,0,900,0,5},{4,10,0,1,0,900,0,5},{5,10,0,1,0,900,0,5}};
    for(bool scoped:{false,true}) {
        BpOptions config(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);
        auto& cg=config.nodeCg;
        cg.cuts.mode=CutMode::LmSrc;cg.cuts.lm.perStart=scoped;
        cg.routeoptSchedule=cg.cuts.routeoptSchedule=true;
        cg.pricing.direction=PricingDirection::Bidirectional;
        bool checked=false;
        auto run=SimulationDetail::runWithSolver(DynamicController(twoVehicles,2),config,
            [&](const StageProblem& stage,const BpOptions& options){
                auto r=DVRP_BpController{}.solve(stage,options);
                verified(stage,r,solveFullMip(enumerateStage(stage)));
                check(!r.nodes.front().inheritedCuts,"cross-stage cut leak");
                if(stage.currentTime==5) {
                    check(stage.externalStarts.size()==2 && r.cutStatistics.newLm>0,"missing dynamic lm-SRC");
                    for(const auto& round:r.nodes.front().cutRounds)if(round.family==Cuts::CutFamily::LmSrc && round.updates) {
                        check(round.separationByStart.size()==(scoped?3:0),"wrong dynamic start coverage");
                        checked=true;
                    }
                }
                return r;
            });
        check(run.status==SimulationStatus::Completed && checked,run.message);
        auditDynamic(twoVehicles,2,run);
        close(run.finalState.cumulativeActualDistance,80);
    }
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
        else if(name=="per_start")perStart();else if(name=="per_start_switch")perStartSwitch();
        else if(name=="limits")limits();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<" cg_calls="<<cgCalls<<" bp_calls="<<bpCalls<<" arc_rows="<<arcRows
                 <<" actual_reductions="<<reductions<<" dynamic_stages="<<dynamicStages<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
