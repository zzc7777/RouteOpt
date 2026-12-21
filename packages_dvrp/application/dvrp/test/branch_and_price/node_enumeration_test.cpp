// A07 complete improving-domain tests. The reference enumerator generates all
// ordered elementary routes independently; exact-cover DP below is the oracle.
// In particular, pricing, production dominance and route validators are NOT
// called to decide which route or integer solution ought to remain available.
#include "../cuts/cut_test_support.hpp"
#include "node_enumeration.hpp"
#include "bp_controller.hpp"
#include "pool_mip.hpp"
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
                     PricingBackend backend,bool ng=false,int memoryMode=-1,bool single=false) {
    StageSolveSession session(stage);NodeState node;node.context=context;
    RootCgOptions options(backend);options.timeLimitSeconds=30;
    options.pricing.maxNegativeRoutesPerStart=16;
    options.ng.enabled=ng;options.ng.initialSize=1;
    options.rmp.relaxCapacity=single;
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
        double referenceRc=mixedRc(*found,dual);
        if(auto it=dual.capacityDuals.find(column.route.startKey);it!=dual.capacityDuals.end()) {
            for(int id:column.route.customerSequence)for(const auto& c:universe.problem().customers)
                if(c.id==id)referenceRc-=it->second*c.demand;
        }
        check(referenceRc<=result.reducedCostThreshold+epsilon,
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
    for(int variant:{0,1,2}) {
        auto s=sample();s.fixedCostAfterTau=3.4567;
        if(variant==0){s.externalStarts.clear();s.customers.resize(1);}
        if(variant==1)s.externalStarts.clear();
        std::vector<StageRoute> routes;
        for(const auto& c:s.customers)routes.push_back({0,{c.id}});
        for(const auto& start:s.externalStarts)routes.push_back({start.startKey,{}});
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        auto confirmed=validateIntegerRoutes(s,ctx,routes);
        const auto all=enumerateStage(s);
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,0,true);
        auto opts=enumerationOptions();opts.ngCompletion=true;
        const auto u=confirmed.routeCost;
        auto legacy=enumerateImprovingRoutes(node.data,node.cg,u,opts,30);
        auto trial=[&](double seconds){return enumerateImprovingRoutes(node.data,node.cg,u,opts,seconds,nullptr,&confirmed);};
        auto narrow=trial(30);
        auditEnumeration(all,ctx,node,u,legacy);
        auditEnumeration(all,ctx,node,u,narrow);
        check(legacy.reducedCostThreshold-narrow.reducedCostThreshold>.09999 &&
              legacy.reducedCostThreshold-narrow.reducedCostThreshold<.1,"witness did not tighten grid safely");
        if(!variant)check(legacy.columns.size()==1 && narrow.columns.empty(),"tie interval not distinguished");
        auto interrupted=trial(0);
        check(interrupted.status==EnumerationStatus::TimeLimit && interrupted.columns.empty(),"expired grid search used");
        confirmed.routeCost+=.1;
        check(trial(30).status==EnumerationStatus::Error,"mismatched witness accepted");
        confirmed.routeCost=u;confirmed.routes.pop_back();
        check(trial(30).status==EnumerationStatus::Error,"incomplete witness accepted");
    }
    // Half tables can skip the visit comparison only with a resource
    // proof for this start. A relaxed-capacity LP must not rely on load.
    for(double service:{0.,26.}) {
        auto s=sample();
        for(auto& c:s.customers)c.serviceTime=service;
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        check(oracle.feasible(),"visit-certificate fixture infeasible");
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,1,true);
        for(double u:{oracle.maximum[oracle.full],oracle.minimum[oracle.full]}) {
            auto opts=enumerationOptions();
            const auto base=enumerateImprovingRoutes(node.data,node.cg,u,opts,30);
            opts.ngCompletion=true;
            const auto improved=enumerateImprovingRoutes(node.data,node.cg,u,opts,30);
            auditEnumeration(all,ctx,node,u,base);auditEnumeration(all,ctx,node,u,improved);
            std::map<RouteKey,double> a,b;
            for(const auto& c:base.columns)a.emplace(coverageKey(c.route),c.cost);
            for(const auto& c:improved.columns)b.emplace(coverageKey(c.route),c.cost);
            check(a==b,"ng visit certificate changed physical route coverage");
        }
    }
    // The table uses the true pricing policy. The final enumeration still
    // has to agree with the independent physical-route exact-cover oracle.
    for(int mode:{0,1})for(bool multi:{false,true}) {
        auto s=sample();s.originStart.remainingCapacity=2;
        if(!multi)s.externalStarts.clear();
        else {
            s.externalStarts[0].remainingCapacity=0;
            s.externalStarts[1].remainingCapacity=1;
        }
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        check(oracle.feasible(),"missing physical improvement oracle");
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,mode,true);
        check(node.cg.snapshot->lp.duals->relaxCapacity,"missing relaxed pricing in closure");
        auto o=enumerationOptions();o.ngCompletion=true;
        for(double upper:{oracle.maximum[oracle.full],oracle.minimum[oracle.full]}) {
            const auto result=enumerateImprovingRoutes(node.data,node.cg,upper,o,30);
            auditEnumeration(all,ctx,node,upper,result);
            check(result.completionLabels>1 && result.completionChecks>0,"unused relaxed support");
        }
    }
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
    // (3,5) must occur in this order for the cheap two-stop route. At the
    // other location, 8 and 10 have simultaneous appointments and cannot
    // share a route. The walk DP can collect both duals; timed labels cannot.
    {
        auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;
        s.customers={{3,{10,0},1,10,10,1},{5,{10,0},1,20,20,1},
                     {8,{-10,0},1,15,15,1},{10,{-10,0},1,15,15,1}};
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true);
        const auto upper=oracle.minimum[oracle.full];
        auto opts=enumerationOptions();
        const auto plain=enumerateImprovingRoutes(node.data,node.cg,upper,opts,30);
        opts.ngCompletion=true;
        const auto priced=enumerateImprovingRoutes(node.data,node.cg,upper,opts,30);
        auditEnumeration(all,ctx,node,upper,plain);auditEnumeration(all,ctx,node,upper,priced);
        check(priced.fixedArcs>plain.fixedArcs,"timed ng bounds excluded no extra arcs");
        check(priced.columns.size()==plain.columns.size(),"timed arc filter lost a representative");
    }
    // At the 50 split, suffixes (5) and (5,8) end service at 5 no later
    // than 80 and 54 respectively. The depot can reach both, but prefix
    // (3) reaches 5 at 59: skip the early bin, not the later one.
    {
        auto s=sample();s.externalStarts.clear();
        s.customers={{3,{1,0},1,49,49,0},{5,{11,0},1,51,80,0},{8,{12,0},1,55,55,0}};
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true);
        auto opts=enumerationOptions();opts.ngCompletion=true;
        const auto upper=oracle.maximum[oracle.full];
        const auto result=enumerateImprovingRoutes(node.data,node.cg,upper,opts,30);
        auditEnumeration(all,ctx,node,upper,result);
        // Four depot joins (5), (8), (5,8), (8,5), plus (3) -> (5).
        check(result.joinChecks==5 && result.columns.size()==5,
              "enumeration did not skip the expired suffix bin or lost a feasible join");
    }
    {
        auto s=sample();s.externalStarts.clear();
        s.customers={{3,{3,0},1,1,81,4},{5,{5,0},1,6,90,0},{8,{1,0},1,0,19,0},
                     {10,{3,0},0,50,75,0},{19,{1,3},1,12,72,7}};
        const auto all=enumerateStage(s);
        std::size_t cases=0,loans=0;
        for(auto strategy:strategies)for(bool use:{false,true})for(int mode:{0,1})for(bool single:{false,true}) {
            const auto edge=projectArc(0,C(3),C(5),strategy);
            const BranchContext ctx{0,strategy,{ArcDecision{edge,use}}};
            const CoverOracle oracle(all,ctx);
            check(oracle.feasible(),"five-customer branch fixture lacks a cover");
            const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,mode,single);
            const auto& dual=*node.cg.snapshot->lp.duals;
            // A zero-side restriction forbids the arc in pricing. Only a
            // required arc has a positive-side equality and a dual price.
            check(dual.branches.size()==std::size_t(use) && (!use || dual.branches.count(edge)==1) &&
                  dual.cuts && dual.cutDuals.size()>=2,"unexpected branch/cut prices");
            DVRP_PricingController price(node.data,ctx);
            price.bindNg(dual.ng);price.bindCuts(dual.cuts);
            PricingOptions p;p.level=PricingLevel::Exact;p.backend=PricingBackend::BucketGraph;
            p.routeoptSupply=true;p.frontierJoins=true;p.direction=PricingDirection::Bidirectional;
            p.resourceCertifiedVisitDominance=true;
            auto opts=enumerationOptions();opts.ngCompletion=true;
            using Key=std::pair<RouteKey,int>;
            auto key=[&](const StageRoute& r){return Key{coverageKey(r),coefficient(r,ArcDecision{edge,use},strategy)};};
            for(double ub:{oracle.minimum[oracle.full],oracle.maximum[oracle.full]}) {
                const auto plain=enumerateImprovingRoutes(node.data,node.cg,ub,opts,30);
                auditEnumeration(all,ctx,node,ub,plain);
                std::map<Key,double> expected;
                for(const auto& route:all.routes())
                    if(permitted(route.route,ctx) && mixedRc(route,dual)<=plain.reducedCostThreshold) {
                        auto [i,added]=expected.emplace(key(route.route),route.cost);
                        if(!added)i->second=std::min(i->second,route.cost);
                    }
                auto compare=[&](bool eligible) {
                    const auto priced=price.price(dual,p);
                    check(priced.status==PricingStatus::Complete && priced.candidates.empty(),
                          "closed LP failed exact price");
                    const auto got=enumerateImprovingRoutes(node.data,node.cg,ub,opts,30,&price);
                    auditEnumeration(all,ctx,node,ub,got);
                    check((got.reusedLabels!=0)==eligible && got.reusedLabels<=got.completionLabels,
                          "wrong pricing resource policy for closed pool");
                    std::map<Key,double> actual;
                    for(const auto& c:got.columns)
                        check(actual.emplace(key(c.route),c.cost).second,"repeated branch representative");
                    check(actual.size()==expected.size(),"missing independent branch signature in RC band");
                    for(const auto& [k,cost]:expected)
                        close(actual.at(k),cost,"incorrect branch representative cost");
                    ++cases;loans+=eligible;
                };
                p.splitResource=BidirectionalSplitResource::Time;
                for(double f:{.1,.5,.9}) {p.meetingFraction=f;compare(true);}
                if(!single) {
                    p.splitResource=BidirectionalSplitResource::Capacity;
                    p.meetingFraction=.5;compare(false);
                }
            }
        }
        check(cases==224 && loans==192,"missing completion matrix checks");
        std::cout<<"five-customer branch completion checks="<<cases<<" donated="<<loans<<'\n';
    }
    // A closed, unconstrained full-graph price can donate its two pools
    // once. Completion must cover the same physical representatives as
    // rebuilding from scratch; changing even a single dual rejects a loan.
    for(int mode:{0,1})for(bool multi:{false,true}) {
        auto s=sample();
        if(!multi)s.externalStarts.clear();
        s.customers={{3,{3,0},1,46,46,4},{5,{5,0},1,55,90,0},
                     {8,{1,0},1,0,19,0},{10,{3,0},0,50,75,0}};
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        check(oracle.feasible(),"reusable support fixture infeasible");
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,mode,true);
        const auto& duals=*node.cg.snapshot->lp.duals;
        DVRP_PricingController price(node.data,ctx);
        price.bindNg(duals.ng);price.bindCuts(duals.cuts);
        PricingOptions p;p.level=PricingLevel::Exact;p.backend=PricingBackend::BucketGraph;
        p.routeoptSupply=true;p.frontierJoins=true;p.direction=PricingDirection::Bidirectional;
        p.resourceCertifiedVisitDominance=true;
        auto o=enumerationOptions();o.ngCompletion=true;
        auto key=[](const EnumerationResult& r){
            std::map<RouteKey,double> costs;
            for(const auto& c:r.columns)costs.emplace(coverageKey(c.route),c.cost);
            return costs;
        };
        for(double u:{oracle.maximum[oracle.full],oracle.minimum[oracle.full]}) {
            const auto plain=enumerateImprovingRoutes(node.data,node.cg,u,o,30);
            auditEnumeration(all,ctx,node,u,plain);
            auto take=[&](bool expected) {
                const auto result=enumerateImprovingRoutes(node.data,node.cg,u,o,30,&price);
                auditEnumeration(all,ctx,node,u,result);
                check((result.reusedLabels>0)==expected,"wrong closed-pricing buffer reuse");
                check(result.reusedLabels<=result.completionLabels && key(result)==key(plain),
                      "reused ng halves changed coverage or support accounting");
            };
            for(double f:{0.,.46,.50,.94,1.}) {
                p.meetingFraction=f;
                check(price.price(duals,p).status==PricingStatus::Complete,"donor price incomplete");
                take(!multi);take(false);
            }
            auto other=duals;other.customers.begin()->second-=.01;
            check(price.price(other,p).status==PricingStatus::Complete,"other price incomplete");
            take(false);
            check(price.price(duals,p).status==PricingStatus::Complete,"donor price incomplete");
            price.bindNg(duals.ng);take(false);
            check(price.price(duals,p).status==PricingStatus::Complete,"donor price incomplete");
            auto limited=p;limited.timeLimitSeconds=0.;
            check(price.price(duals,limited).status==PricingStatus::TimeLimit,"test cutoff did not fire");
            take(false);
        }
    }
    // Completion exactly at the origin split, an immediate crossing in
    // each direction, waits, and a co-located zero-demand request.
    for(int mode:{0,1}) {
        auto s=sample();
        s.customers={{3,{3,0},1,46,46,4},{5,{5,0},1,55,90,0},
                     {8,{1,0},1,0,19,0},{10,{3,0},0,50,75,0}};
        s.externalStarts[0].startTime=12;s.externalStarts[1].startTime=82;
        const BranchContext ctx{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const auto all=enumerateStage(s);const CoverOracle oracle(all,ctx);
        check(oracle.feasible(),"crossing completion fixture infeasible");
        auto o=enumerationOptions();o.ngCompletion=true;
        const auto node=closeNode(s,ctx,PricingBackend::BucketGraph,true,mode);
        for(double u:{oracle.maximum[oracle.full],oracle.minimum[oracle.full]}) {
            const auto split=enumerateImprovingRoutes(node.data,node.cg,u,o,30);
            const auto plain=enumerateImprovingRoutes(node.data,node.cg,u,enumerationOptions(),30);
            auditEnumeration(all,ctx,node,u,split);
            auditEnumeration(all,ctx,node,u,plain);
            auto prices=[](const auto& result) {
                std::map<RouteKey,double> costs;
                for(const auto& c:result.columns)costs.emplace(coverageKey(c.route),c.cost);
                return costs;
            };
            check(prices(split)==prices(plain),"frontier missed late/waiting/equal-time representative");
            check(split.candidateRoutes<=plain.candidateRoutes,"duplicate crossing candidates increased");
        }
    }
    {
        auto one=sample();one.externalStarts.clear();
        one.originStart.remainingCapacity=20;
        const auto all=enumerateStage(one);
        const BranchContext context{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const CoverOracle oracle(all,context);
        check(oracle.feasible(),"single-start completion quota oracle infeasible");
        const auto node=closeNode(one,context,PricingBackend::BucketGraph,true,1);
        auto o=enumerationOptions();o.ngCompletion=true;
        const auto upper=oracle.maximum[oracle.full];
        auto trial=[&]{return enumerateImprovingRoutes(node.data,node.cg,upper,o,30);};
        const auto whole=trial();
        auditEnumeration(all,context,node,upper,whole);
        o.maxLabels=whole.generatedLabels+whole.completionLabels;
        check(whole.completionLabels>1 && whole.generatedLabels>1,"expected both label pools");
        check(std::string(whole.enumerationStep)=="done","complete enumeration missing step marker");
        auditEnumeration(all,context,node,upper,trial());
        --o.maxLabels;
        const auto tight=trial();
        check(std::string(tight.enumerationStep)!="done","incomplete enumeration reported final step");
        check(tight.status==EnumerationStatus::ResourceLimit && tight.columns.empty(),
              "completion and search incorrectly had separate quotas");
    }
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
        // Exercise both kinds of memory with ng support regardless of which
        // child (including an empty continuation) the ordinary fixture uses.
        for(const int mode:{0,1}) {
            const auto priced=closeNode(stage,context,backends[mode],true,mode);
            auto o=enumerationOptions();o.ngCompletion=true;
            const auto filtered=enumerateImprovingRoutes(priced.data,priced.cg,oracle.maximum[oracle.full],o,30);
            auditEnumeration(all,context,priced,oracle.maximum[oracle.full],filtered);
            check(filtered.completionLabels>0&&filtered.completionChecks>0,"ng completion table not consulted");
            if(filtered.columns.size()>1) {
                auto bounded=o;
                bounded.maxRoutes=filtered.columns.size()-1;
                const auto fewer=enumerateImprovingRoutes(priced.data,priced.cg,oracle.maximum[oracle.full],bounded,30);
                check(fewer.status==EnumerationStatus::ResourceLimit && fewer.columns.empty(),
                      "ng table exposed partial representatives after route limit");
            }
            const auto tight=enumerateImprovingRoutes(priced.data,priced.cg,oracle.minimum[oracle.full],o,30);
            auditEnumeration(all,context,priced,oracle.minimum[oracle.full],tight);
            // The support tests are safe for every route in the RC band,
            // not just the optimum or the witnesses used to enter the node.
            for(const auto* sample:{&filtered,&tight}) {
                // A different split can permute first-discovery IDs. Compare
                // costs indexed by the full integer-model signature instead.
                const auto plain=enumerateImprovingRoutes(priced.data,priced.cg,sample->upperBound,enumerationOptions(),30);
                check(plain.status==EnumerationStatus::Complete,"reference enumeration incomplete");
                check(sample->fixedArcs>=plain.fixedArcs,"lost baseline arc filter");
                auto grouped=[&](const EnumerationResult& routes) {
                    std::map<std::pair<RouteKey,std::vector<int>>,double> costs;
                    for(const auto& col:routes.columns) {
                        std::vector<int> signature;
                        for(const auto& [arc,dual]:priced.cg.snapshot->lp.duals->branches)
                            signature.push_back(coefficient(col.route,ArcDecision{arc,true},context.strategy));
                        check(costs.emplace(std::make_pair(coverageKey(col.route),signature),col.cost).second,
                              "duplicate start/coverage/branch representative");
                    }
                    return costs;
                };
                check(grouped(*sample)==grouped(plain),"split or tag changed a branch representative");
                std::map<RouteKey,double> expected,observed;
                auto cheapest=[](auto& index,const auto& column) {
                    auto [it,fresh]=index.emplace(coverageKey(column.route),column.cost);
                    if(!fresh)it->second=std::min(it->second,column.cost);
                };
                for(const auto& route:all.routes())if(permitted(route.route,context) &&
                    mixedRc(route,*priced.cg.snapshot->lp.duals)<=sample->reducedCostThreshold)
                    cheapest(expected,route);
                for(const auto& column:sample->columns)cheapest(observed,column);
                check(expected.size()==observed.size(),"RC-band representative coverage differs");
                for(const auto& [key,minimum]:expected)
                    close(observed.at(key),minimum,"wrong cheapest cost per start and customer set");
            }
            const auto stopped=enumerateImprovingRoutes(priced.data,priced.cg,oracle.maximum[oracle.full],o,0);
            check(stopped.status==EnumerationStatus::TimeLimit&&stopped.columns.empty(),"time-limited table exposed routes");
            o.maxLabels=1;
            const auto interrupted=enumerateImprovingRoutes(priced.data,priced.cg,oracle.maximum[oracle.full],o,30);
            check(interrupted.status==EnumerationStatus::ResourceLimit&&interrupted.columns.empty(),
                  "partial ng support table used as a certificate");
        }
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
    for(bool external:{false,true}) {
        auto s=sample();if(!external)s.externalStarts.clear();
        s.customers.push_back({10,{3,0},1,4,90,0});
        s.customers.push_back({19,{1,3},1,0,90,0});
        StageSolveSession session(s);
        const auto& stage=session.data()->stage;
        const auto all=enumerateStage(stage);
        const BranchContext context{0,BranchStrategy::AggregatedUndirectedEdge,{}};
        const CoverOracle oracle(all,context);
        auto cuts=session.withRccCuts({{3,5,8,10,19}});
        RouteOpt::Cuts::LmSrcSpec one,weighted;
        one.customers=one.memory={3};
        weighted.customers={3,5,8,10,19};weighted.multipliers={2,2,2,1,1};weighted.denominator=3;
        weighted.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;
        cuts=session.withLmSrcCuts({one,weighted},cuts);
        std::vector<RmpColumn> cols;std::size_t extra=0;
        for(const auto& r:all.routes()) {
            cols.push_back({cols.size(),r.route,r.cost,0});
            int sum=0;for(int id:r.route.customerSequence)sum+=id<=8?2:1;
            extra+=!r.route.customerSequence.empty();extra+=sum>=3;
        }
        PoolMipOptions opts;opts.timeLimitSeconds=30;
        const auto old=solvePoolMip(stage,context,cols,opts,30);
        const auto full=solvePoolMip(stage,context,cols,opts,30,cuts.get());
        check(full.poolOptimal && old.poolOptimal && full.witness && old.witness &&
              full.recoveredRows==2 && !old.recoveredRows && full.nonzeros==old.nonzeros+extra,
              "invalid enumeration rows or missing independent exact cover");
        close(full.witness->routeCost,oracle.minimum[oracle.full],"recovered rows changed best cost");
        close(old.witness->routeCost,oracle.minimum[oracle.full],"ordinary pool changed best cost");
        const auto inspected=solvePoolMip(stage,context,cols,opts,30,cuts.get(),
            PoolInspection{oracle.minimum[oracle.full],{}});
        check(inspected.witness && inspected.inspectionRounds && inspected.recoveredRows==2,
              "inspection ignored the final model's inequality rows");
        close(inspected.witness->routeCost,oracle.minimum[oracle.full],"inspection changed optimal integer cost");
        const auto foreign=solvePoolMip(s,context,cols,opts,30,cuts.get());
        check(foreign.status==PoolMipStatus::Error && !foreign.poolLowerBound,"foreign cuts accepted");
        opts.maxNonzeros=full.nonzeros-1;
        const auto shortPool=solvePoolMip(stage,context,cols,opts,30,cuts.get());
        check(shortPool.status==PoolMipStatus::ResourceLimit && !shortPool.poolLowerBound &&
              !shortPool.poolOptimal,"partial restored matrix certified a bound");
    }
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
                options.enumeration.ngCompletion=true;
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
