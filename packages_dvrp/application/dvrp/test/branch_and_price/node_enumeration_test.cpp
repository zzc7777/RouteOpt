// A07 complete improving-domain tests. The reference enumerator generates all
// ordered elementary routes independently; exact-cover DP below is the oracle.
// In particular, pricing, production dominance and route validators are NOT
// called to decide which route or integer solution ought to remain available.
#include "../cuts/cut_test_support.hpp"
#include "node_enumeration.hpp"
#include "bp_controller.hpp"
#include <iostream>
#include <limits>
#include <numeric>

using namespace CutTest;
namespace {
constexpr double epsilon = 1e-6;
using RouteKey = std::pair<int,std::vector<int>>;

bool same(const StageRoute& a,const StageRoute& b) {
    return a.startKey==b.startKey && a.customerSequence==b.customerSequence;
}
RouteKey coverageKey(const StageRoute& route) {
    auto ids=route.customerSequence;std::sort(ids.begin(),ids.end());
    return {route.startKey,std::move(ids)};
}
bool permitted(const StageRoute& route,const BranchContext& context) {
    if(context.strategy!=BranchStrategy::RyanFoster)return allowed(route,context);
    auto member=[&](const RfElement& x) {
        return x.kind==RfElementKind::ExternalStart ? route.startKey==x.key
            : std::find(route.customerSequence.begin(),route.customerSequence.end(),x.key)!=route.customerSequence.end();
    };
    for(const auto& decision:context.decisions) {
        const auto& rf=std::get<RfDecision>(decision);
        const bool a=member(rf.first),b=member(rf.second);
        if(rf.together ? a!=b : a&&b)return false;
    }
    return true;
}

struct CoverOracle {
    struct Route { const EnumeratedRoute* value{};unsigned mask{}; };
    std::vector<Route> routes;
    std::vector<double> minimum,maximum;
    unsigned full{};

    CoverOracle(const EnumeratedStage& universe,const BranchContext& context,
                const std::vector<RmpColumn>* restrictedPool=nullptr) {
        std::map<int,unsigned> customers,starts;unsigned rows=0;
        for(const auto& c:universe.problem().customers)customers[c.id]=rows++;
        for(const auto& k:universe.problem().externalStarts)starts[k.startKey]=rows++;
        check(rows<=10,"independent exact-cover size guard");full=(1u<<rows)-1;
        for(const auto& route:universe.routes()) {
            if(!permitted(route.route,context))continue;
            if(restrictedPool && !std::any_of(restrictedPool->begin(),restrictedPool->end(),
                    [&](const auto& c){return same(c.route,route.route);}))continue;
            unsigned mask=0;
            for(int id:route.route.customerSequence)mask|=1u<<customers.at(id);
            if(route.route.startKey)mask|=1u<<starts.at(route.route.startKey);
            check(mask!=0,"reference oracle returned empty origin route");
            routes.push_back({&route,mask});
        }
        const double inf=std::numeric_limits<double>::infinity();
        minimum.assign(full+1,inf);maximum.assign(full+1,-inf);minimum[0]=maximum[0]=0;
        // All masks, not only prefixes: minimum[full ^ r.mask] is an independent
        // integer completion certificate for the particular route r.
        for(unsigned mask=0;mask<=full;++mask)if(std::isfinite(minimum[mask]))
            for(const auto& route:routes)if(!(route.mask&mask)) {
                const unsigned next=mask|route.mask;
                minimum[next]=std::min(minimum[next],minimum[mask]+route.value->cost);
                maximum[next]=std::max(maximum[next],maximum[mask]+route.value->cost);
            }
    }
    bool feasible() const {return std::isfinite(minimum[full]);}
};

EnumerationOptions enumerationOptions() {
    EnumerationOptions options;options.enabled=true;options.timeLimitSeconds=20;
    options.maxRelativeGap=1;options.maxLabels=1000000;options.maxRoutes=100000;
    return options;
}

struct ClosedNode {
    std::shared_ptr<const StageData> data;
    RootCgResult cg;
};
ClosedNode closeNode(const StageProblem& stage,const BranchContext& context,
                     PricingBackend backend,bool ng=false,int memoryMode=-1) {
    StageSolveSession session(stage);NodeState node;node.context=context;
    RootCgOptions options(backend);options.timeLimitSeconds=30;
    options.pricing.maxNegativeRoutesPerStart=16;
    options.ng.enabled=ng;options.ng.initialSize=1;
    if(memoryMode>=0 && stage.customers.size()>=3) {
        std::vector<int> ids;for(const auto& c:stage.customers)ids.push_back(c.id);
        node.cuts=session.withRccCuts({ids});
        RouteOpt::Cuts::LmSrcSpec lm;
        for(std::size_t j=0;j<3;++j)lm.customers.push_back(stage.customers[j].id);
        if(memoryMode==0)lm.memory=ids;
        else {
            lm.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;
            for(std::size_t a=0;a<ids.size();++a)for(std::size_t b=a;b<ids.size();++b)
                lm.arcMemory.emplace_back(ids[a],ids[b]);
        }
        node.cuts=session.withLmSrcCuts({lm},node.cuts);
    }
    auto result=DVRP_NodeSolver{}.solve(session,node,options);
    check(result.status==RootCgStatus::LpConverged && result.snapshot &&
          result.snapshot->bound && result.snapshot->lp.duals,result.message);
    check(result.stamp==result.snapshot->lp.stamp,"CG result failed to publish its current closure stamp");
    return {session.data(),std::move(result)};
}

std::size_t auditEnumeration(const EnumeratedStage& universe,const BranchContext& context,
                            const ClosedNode& node,double upper,const EnumerationResult& result) {
    check(result.status==EnumerationStatus::Complete,result.message);
    const CoverOracle full(universe,context),pool(universe,context,&result.columns);
    check(full.feasible(),"test incumbent lacks an independent feasible exact cover");
    check(result.certifiedLowerBound<=full.minimum[full.full]+epsilon,"enumeration lower bound exceeds exact IP");
    close(result.upperBound,upper,"enumeration changed the verified incumbent value");
    const auto& dual=*node.cg.snapshot->lp.duals;
    std::map<RouteKey,double> representatives;
    std::set<std::pair<int,std::vector<int>>> identities;
    for(const auto& column:result.columns) {
        auto found=std::find_if(universe.routes().begin(),universe.routes().end(),
            [&](const auto& r){return same(r.route,column.route);});
        check(found!=universe.routes().end() && permitted(column.route,context),
              "enumeration retained infeasible/non-elementary/wrong-branch route");
        close(column.cost,found->cost,"enumerated physical cost differs from independent oracle");
        check(mixedRc(*found,dual)<=result.reducedCostThreshold+epsilon,
              "retained route exceeds the complete improving-domain RC threshold");
        check(identities.emplace(column.route.startKey,column.route.customerSequence).second,
              "duplicate ordered route in enumeration output");
        const auto key=coverageKey(column.route);
        auto [it,inserted]=representatives.emplace(key,found->cost);
        if(!inserted)it->second=std::min(it->second,found->cost);
    }
    std::size_t necessary=0;
    // Stronger than comparing one optimal objective: every route which belongs
    // to SOME strictly improving integer cover must have an equally cheap or
    // cheaper permitted representative of the SAME start and customer set.
    // This permits valid enumeration dominance between alternative visit orders.
    for(const auto& route:full.routes) {
        const double tail=full.minimum[full.full^route.mask];
        if(!std::isfinite(tail) || route.value->cost+tail>=upper-epsilon)continue;
        const auto found=representatives.find(coverageKey(route.value->route));
        check(found!=representatives.end() && found->second<=route.value->cost+epsilon,
              "lost an ordered-route class needed by a strictly improving integer solution");
        ++necessary;
    }
    const double closedValue=pool.feasible()?std::min(upper,pool.minimum[pool.full]):upper;
    close(closedValue,full.minimum[full.full],"complete enumeration changed integer improvement optimum");
    return necessary;
}

void coverage() {
    auto stage=sample();stage.originStart.remainingCapacity=5;
    stage.externalStarts[0].remainingCapacity=5;stage.externalStarts[1].remainingCapacity=5;
    stage.customers.push_back({11,{4,3},1,0,90,0});
    stage.customers.push_back({17,{1,4},1,0,90,0});
    const auto all=enumerateStage(stage);const BranchContext context{0,BranchStrategy::StartDirectedArc,{}};
    const CoverOracle oracle(all,context);check(oracle.maximum[oracle.full]>oracle.minimum[oracle.full],"coverage fixture has no improving domain");
    std::size_t necessary=0;
    for(auto backend:backends) {
        const auto node=closeNode(stage,context,backend);
        auto result=enumerateImprovingRoutes(node.data,node.cg,oracle.maximum[oracle.full],enumerationOptions(),30);
        necessary+=auditEnumeration(all,context,node,oracle.maximum[oracle.full],result);
        check(result.startsCompleted==3,"not all heterogeneous starts were enumerated");
        check(result.generatedLabels>0,"enumeration did not generate labels");
    }
    check(necessary>100,"same-set/order/start completeness check was vacuous");
    std::cout<<"all ordered subsets, independent improving-cover route checks="<<necessary<<'\n';
}

void resources() {
    auto stage=sample();stage.fixedCostAfterTau=7.25;
    stage.externalStarts[0].remainingCapacity=0;
    stage.externalStarts[1].remainingCapacity=1;stage.externalStarts[1].startTime=20;
    stage.customers[0].dueDate=10;stage.customers[1].serviceTime=4;
    const BranchContext context{11,BranchStrategy::StartDirectedArc,{}};
    for(int variant=0;variant<3;++variant) {
        if(variant==1)stage.customers.clear();
        if(variant==2)stage.externalStarts.clear();
        const auto all=enumerateStage(stage);const CoverOracle oracle(all,context);
        const auto node=closeNode(stage,context,PricingBackend::BucketGraph);
        const auto result=enumerateImprovingRoutes(node.data,node.cg,oracle.maximum[oracle.full],enumerationOptions(),30);
        auditEnumeration(all,context,node,oracle.maximum[oracle.full],result);
        // For a bound-tight domain an empty output is legal: the verified UB
        // already proves the value once the complete improvement pool closes.
        for(const auto& column:result.columns) {
            if(column.route.startKey==3)check(column.route.customerSequence.empty(),"zero remaining capacity reused origin capacity");
            if(column.route.startKey==42)check(std::find(column.route.customerSequence.begin(),column.route.customerSequence.end(),3)==column.route.customerSequence.end(),"late external source reused origin departure time");
        }
    }
    std::cout<<"heterogeneous source capacity/time, direct return, ID collision, fixed cost and empty stage\n";
}

void restrictions() {
    const auto stage=sample();const auto all=enumerateStage(stage);std::size_t runs=0,cutRows=0,branchRows=0;
    for(auto strategy:strategies)for(bool use:{false,true})for(bool direct:{false,true}) {
        const auto arc=direct?projectArc(3,S,D,strategy):projectArc(3,C(3),C(5),strategy);
        const BranchContext context{73,strategy,{ArcDecision{arc,use},
            ArcDecision{projectArc(42,C(5),C(8),strategy),false}}};
        const CoverOracle oracle(all,context);if(!oracle.feasible())continue;
        const bool ng=(runs%2)==0;const int memory=int(runs%2);
        const auto node=closeNode(stage,context,backends[runs%2],ng,memory);
        check(node.cg.cuts && node.cg.cuts->definitions.size()>=2,"RCC/lm memory fixture missing");
        cutRows+=node.cg.cuts->definitions.size();branchRows+=node.cg.snapshot->lp.duals->branches.size();
        const auto result=enumerateImprovingRoutes(node.data,node.cg,oracle.maximum[oracle.full],enumerationOptions(),30);
        auditEnumeration(all,context,node,oracle.maximum[oracle.full],result);++runs;
    }
    check(runs==16 && cutRows>=32 && branchRows>0,"four arc variants/ng explicit-row coverage missing");
    // RF remains a supported baseline: no ng/cuts and no bidirectional pricing
    // flag is requested by the root CG. Enumeration uses its own full domain.
    for(bool together:{false,true}) {
        const BranchContext context{91,BranchStrategy::RyanFoster,
            {RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,5},together}}};
        const CoverOracle oracle(all,context);
        check(oracle.feasible(),"tiny RF fixture has no independent cover");
        const auto node=closeNode(stage,context,PricingBackend::PlainLabeling);
        const auto result=enumerateImprovingRoutes(node.data,node.cg,oracle.maximum[oracle.full],enumerationOptions(),30);
        auditEnumeration(all,context,node,oracle.maximum[oracle.full],result);
    }
    std::cout<<"four arc variants, both children, source/return, Node/Arc memory comparisons="<<runs<<'\n';
}

void interruption() {
    const auto stage=fractional();const auto all=enumerateStage(stage);
    const BranchContext context{0,BranchStrategy::StartDirectedArc,{}};
    const auto node=closeNode(stage,context,PricingBackend::BucketGraph);
    const double upper=40;close(*solveFullLp(all).routeCost,30);close(*solveFullMip(all).routeCost,upper);
    auto options=enumerationOptions();
    auto stopped=enumerateImprovingRoutes(node.data,node.cg,upper,options,0);
    check(stopped.status==EnumerationStatus::TimeLimit && stopped.columns.empty(),"zero hard time budget created completeness evidence");
    options.timeLimitSeconds=0;stopped=enumerateImprovingRoutes(node.data,node.cg,upper,options,30);
    check(stopped.status==EnumerationStatus::TimeLimit && stopped.columns.empty(),"zero enumeration budget ignored");
    options=enumerationOptions();options.maxLabels=1;
    stopped=enumerateImprovingRoutes(node.data,node.cg,upper,options,30);
    check(stopped.status==EnumerationStatus::ResourceLimit && stopped.columns.empty(),"label-capped partial pool was published as complete");
    options=enumerationOptions();options.maxRoutes=1;
    stopped=enumerateImprovingRoutes(node.data,node.cg,upper,options,30);
    check(stopped.status==EnumerationStatus::ResourceLimit && stopped.columns.empty(),"route-capped partial pool was published as complete");
    options=enumerationOptions();options.maxRelativeGap=.01;
    stopped=enumerateImprovingRoutes(node.data,node.cg,upper,options,30);
    check(stopped.status==EnumerationStatus::NotApplicable,"large gap ignored configured enumeration trigger");
    for(int fault=0;fault<3;++fault) {
        auto stale=node.cg;
        if(fault==0)stale.status=RootCgStatus::TimeLimit;
        if(fault==1)stale.snapshot->bound.reset();
        if(fault==2)++stale.snapshot->lp.stamp.modelGeneration;
        stopped=enumerateImprovingRoutes(node.data,stale,upper,enumerationOptions(),30);
        check(stopped.status!=EnumerationStatus::Complete && stopped.columns.empty(),"incomplete or stale node accepted for improvement proof");
    }
    auto changed=stage;changed.customers[0].location.x+=1;
    stopped=enumerateImprovingRoutes(std::make_shared<const StageData>(changed),node.cg,upper,enumerationOptions(),30);
    check(stopped.status!=EnumerationStatus::Complete && stopped.columns.empty(),
          "same numeric stage ID reused a different stage's closure evidence");
    const auto retried=enumerateImprovingRoutes(node.data,node.cg,upper,enumerationOptions(),30);
    auditEnumeration(all,context,node,upper,retried);
    std::cout<<"hard/soft time, label/route cap, gap/stamp checks and clean retry\n";
}

void auditBp(const EnumeratedStage& all,const BpResult& result,double optimum) {
    check(result.status==BpStatus::Optimal && result.incumbent && result.upperBound && result.lowerBound,result.message);
    close(*result.upperBound,optimum);check(*result.lowerBound<=optimum+epsilon,"final pool MIP fabricated a node lower bound");
    auditRoutes(all,result.incumbent->routes,optimum);
    check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"node model leak after enumeration");
}
void finalMip() {
    const auto stage=fractional();const auto all=enumerateStage(stage);std::size_t closed=0;
    for(auto strategy:strategies)for(auto backend:backends) {
        BpOptions options(strategy,backend);options.enumeration=enumerationOptions();
        options.nodeCg.poolMip.enabled=true;options.nodeCg.poolMip.timeLimitSeconds=10;
        options.nodeCg.poolMip.maxSecondsPerStage=30;options.nodeCg.poolMip.maxCallsPerNode=1;
        if(strategy==BranchStrategy::StartDirectedArc && backend==PricingBackend::BucketGraph) {
            options.nodeCg.ng.enabled=true;options.nodeCg.ng.initialSize=8;
            options.nodeCg.ng.adaptive.enabled=true;
        }
        auto result=DVRP_BpController{}.solve(stage,options);auditBp(all,result,40);
        check(result.enumerationCalls>0 && result.enumerationCompletions>0 && result.enumerationClosedNodes>0,
              "LP30/IP40 did not exercise complete enumeration/final MIP closure");
        check(result.poolMipCalls==1&&result.poolMipClosureCalls==1,
              "single per-node pool opportunity was not reserved for the closed root");
        std::size_t closureRecords=0;double poolSeconds=0;
        for(const auto& node:result.nodes){
            for(const auto& iteration:node.iterations)check(!iteration.poolMip,"reserved single slot consumed before CG closure");
            if(node.postCgPoolMip){
                ++closureRecords;poolSeconds+=node.postCgPoolMip->seconds;
                check(node.cgStatus==RootCgStatus::LpConverged&&node.postCgPoolMipWitnessFound,
                      "mature pool executed without a closed Cost LP/verified witness");
                check(!node.postCgPoolMip->witness,"node log retained a duplicate full integer witness");
                close(*node.lpObjective,30);
                check(node.postCgPoolMip->modelsCreated==node.postCgPoolMip->modelsDestroyed&&
                      node.postCgPoolMip->environmentsCreated==node.postCgPoolMip->environmentsDestroyed,
                      "mature-pool model/environment leaked");
            }
        }
        check(closureRecords==1,"closed-pool diagnostic record missing");
        close(poolSeconds,result.poolMipSeconds);
        closed+=result.enumerationClosedNodes;
        auto capped=options;capped.enumeration.maxLabels=1;
        result=DVRP_BpController{}.solve(stage,capped);auditBp(all,result,40);
        check(result.enumerationCalls>0 && result.enumerationCompletions==0 && result.enumerationClosedNodes==0,
              "partial enumeration closed a branch-and-price node");
        auto off=options;off.enumeration.enabled=false;
        result=DVRP_BpController{}.solve(stage,off);auditBp(all,result,40);
        check(result.enumerationCalls==0&&result.poolMipClosureCalls==0,"disabled enumeration invoked its mature-pool reservation");
    }
    // These are deterministic control boundaries; none relies on hitting a
    // particular CPU-time instant inside CPLEX.
    BpOptions boundary(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);
    boundary.enumeration=enumerationOptions();boundary.nodeCg.poolMip.enabled=true;
    boundary.nodeCg.poolMip.maxCallsPerNode=1;boundary.nodeCg.poolMip.timeLimitSeconds=10;
    boundary.nodeCg.poolMip.maxSecondsPerStage=30;
    auto incomplete=boundary;incomplete.nodeCg.maxIterations=1;
    auto result=DVRP_BpController{}.solve(stage,incomplete);
    check(result.status==BpStatus::IterationLimit&&result.poolMipCalls==0&&result.poolMipClosureCalls==0,
          "incomplete node used the mature-pool slot");
    for(const auto& node:result.nodes)check(!node.postCgPoolMip,"incomplete node retained a closure-pool event");
    auto cutoff=boundary;cutoff.searchCutoff=29;
    result=DVRP_BpController{}.solve(stage,cutoff);
    check(result.status==BpStatus::CutoffReached&&result.poolMipCalls==0&&result.poolMipClosureCalls==0,
          "cutoff-pruned closed node spent the reserved mature-pool opportunity");
    for(int cap=0;cap<3;++cap){
        auto zero=boundary;
        if(cap==0)zero.nodeCg.poolMip.maxCallsPerNode=0;
        if(cap==1)zero.nodeCg.poolMip.maxCallsPerStage=0;
        if(cap==2)zero.nodeCg.poolMip.maxSecondsPerStage=0;
        result=DVRP_BpController{}.solve(stage,zero);auditBp(all,result,40);
        check(result.poolMipCalls==0&&result.poolMipClosureCalls==0,"mature-pool reservation bypassed a zero budget");
    }
    auto unusable=boundary;unusable.nodeCg.poolMip.maxColumns=0;
    result=DVRP_BpController{}.solve(stage,unusable);auditBp(all,result,40);
    check(result.poolMipClosureCalls==1&&result.nodes.front().postCgPoolMip&&
          result.nodes.front().postCgPoolMip->status==PoolMipStatus::ResourceLimit&&
          !result.nodes.front().postCgPoolMipWitnessFound,
          "mature restricted-pool limit was not kept advisory");
    // The enum route cap, not the heuristic-pool cap, governs the separately
    // certified final MIP. This prevents the advisory failure closing a node.
    check(result.enumerationCompletions>0&&result.enumerationClosedNodes>0,
          "heuristic pool failure bypassed complete improving-domain closure");
    std::cout<<"LP30/IP40 final MIP closures="<<closed<<"; capped/disabled results agree\n";
}

void randomized() {
    constexpr unsigned seed=20261203;std::mt19937 random(seed);
    std::size_t solves=0,completions=0,adaptiveRuns=0;
    for(int trial=0;trial<12;++trial) {
        auto stage=randomStage(random,trial);if(trial==0)stage=fractional();
        const auto all=enumerateStage(stage);const auto exact=solveFullMip(all);
        try {
            for(auto strategy:strategies)for(auto backend:backends) {
                BpOptions options(strategy,backend);options.enumeration=enumerationOptions();
                options.nodeCg.poolMip.enabled=true;
                options.nodeCg.ng.enabled=(trial%3)!=2;options.nodeCg.ng.initialSize=1;
                options.nodeCg.ng.adaptive.enabled=options.nodeCg.ng.enabled;
                options.nodeCg.pricing.direction=trial%2?PricingDirection::Forward:PricingDirection::Bidirectional;
                options.nodeCg.cuts.mode=trial%3?CutMode::Off:CutMode::Both;
                options.nodeCg.cuts.scope=CutScope::EveryNode;
                options.nodeCg.cuts.lm.memoryMode=trial%2?RouteOpt::Cuts::LmMemoryMode::Node:RouteOpt::Cuts::LmMemoryMode::Arc;
                const auto result=DVRP_BpController{}.solve(stage,options);
                if(exact.solution.status==SolveStatus::Infeasible)
                    check(result.status==BpStatus::Infeasible,result.message);
                else auditBp(all,result,*exact.routeCost);
                completions+=result.enumerationCompletions;
                adaptiveRuns+=options.nodeCg.ng.adaptive.enabled;++solves;
            }
        } catch(const std::exception& e) {save(stage,trial,e.what(),seed);throw;}
    }
    check(solves==96,"randomized comparison count");
    check(adaptiveRuns==64,"A07/A11 combined configuration count");
    std::cout<<"seed="<<seed<<" independent full-MIP comparisons="<<solves
             <<" enumeration completions="<<completions<<" adaptive ng configurations="<<adaptiveRuns<<'\n';
}
}

int main(int argc,char** argv) {
    try {
        const std::string which=argc>1?argv[1]:"";
        if(which=="coverage")coverage();else if(which=="resources")resources();
        else if(which=="restrictions")restrictions();else if(which=="interruption")interruption();
        else if(which=="final_mip")finalMip();else if(which=="random")randomized();
        else throw std::runtime_error("unknown node enumeration test case");
        std::cout<<"PASS node enumeration "<<which<<'\n';return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
