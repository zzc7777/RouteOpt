// A06 independent bounded-walk/elementary and integer set-partitioning oracles.
// The expected minima, route costs, branch and cut coefficients do not use the
// production bound, label extension, dominance, or column feasibility kernels.
#include "../cuts/cut_test_support.hpp"
#include "safe_arc_filter.hpp"
#include <functional>
#include <iostream>
#include <limits>

using namespace CutTest;
namespace P=RouteOpt::Application::DVRP::PricingDetail;
namespace {
std::size_t calls{},routeChecks{},integerChecks{},deleted{},fallbacks{},certificates{},jumps{};
struct Expected {
    std::map<int,double> minimum;
    std::map<std::pair<int,std::vector<int>>,std::pair<double,double>> routes;
    Expected(const std::vector<EnumeratedRoute>& all,const RmpDuals& d) {
        minimum[0]=P::INF;
        for(auto [key,y]:d.externalStarts)minimum[key]=P::INF;
        for(const auto& r:all){const auto value=mixedRc(r,d);minimum.at(r.route.startKey)=std::min(minimum.at(r.route.startKey),value);
            routes.emplace(std::make_pair(r.route.startKey,r.route.customerSequence),std::make_pair(r.cost,value));}
    }
};
void verify(const PricingResult& r,const Expected& expected) {
    ++calls;check(r.status==PricingStatus::Complete,r.message);check(r.starts.size()==expected.minimum.size(),"safe-arcs missing start");
    std::set<int> seen;
    auto witness=[&](const PricedRoute& w){auto it=expected.routes.find({w.route.startKey,w.route.customerSequence});
        check(it!=expected.routes.end(),"safe-arcs witness outside independent universe");close(w.cost,it->second.first);close(w.reducedCost,it->second.second);++routeChecks;};
    for(const auto& k:r.starts){check(seen.insert(k.startKey).second,"duplicate priced start");const auto best=expected.minimum.at(k.startKey);
        check(k.hasFeasibleRoute==std::isfinite(best),"safe-arcs changed original route existence");
        if(std::isfinite(best)){check(k.minimumReducedCost && k.bestRoute,"missing exact min/witness");close(*k.minimumReducedCost,best,"safe-arcs changed full-domain minimum");witness(*k.bestRoute);}
        else check(!k.minimumReducedCost && !k.bestRoute,"restricted graph invented original infeasibility witness");}
    for(const auto& w:r.candidates){check(w.reducedCost<-1e-5,"nonnegative safe-arc candidate");witness(w);}
    deleted+=r.statistics.safeArcsRemoved;fallbacks+=r.statistics.safeArcFallbacks;
    certificates+=r.statistics.safeArcCertificates;jumps+=r.statistics.safeArcJumps;
}
// Enumerate all sets of elementary routes by selecting the first uncovered
// customer/external equality. Each complete selection occurs exactly once.
double integerSolutions(const EnumeratedStage& all,const BranchContext& ctx,
    const std::function<void(const std::vector<std::size_t>&,double)>& visit={}) {
    const auto& s=all.problem();std::map<int,unsigned> customer,external;
    unsigned bit=0;for(const auto& c:s.customers)customer[c.id]=bit++;
    for(const auto& k:s.externalStarts)external[k.startKey]=bit++;
    check(bit<16,"integer oracle size guard");const unsigned full=(1u<<bit)-1;
    std::vector<unsigned> masks(all.routes().size());
    for(std::size_t r=0;r<all.routes().size();++r){const auto& route=all.routes()[r].route;if(!allowed(route,ctx))continue;
        for(int id:route.customerSequence)masks[r]|=1u<<customer.at(id);
        if(route.startKey)masks[r]|=1u<<external.at(route.startKey);}
    double best=P::INF;std::vector<std::size_t> chosen;
    std::function<void(unsigned,double)> dfs=[&](unsigned covered,double cost){
        if(covered==full){best=std::min(best,cost);if(visit)visit(chosen,cost);return;}
        unsigned first=1;while(covered&first)first<<=1;
        for(std::size_t r=0;r<masks.size();++r)if((masks[r]&first) && !(masks[r]&covered)){
            chosen.push_back(r);dfs(covered|masks[r],cost+all.routes()[r].cost);chosen.pop_back();}};
    dfs(0,0);return best;
}
double simpleUpper(const StageProblem& s) {
    // An actual feasible original-domain solution: one origin route per client,
    // and an empty return for every mandatory external vehicle.
    const auto all=enumerateStage(s);double sum=0;
    for(const auto& c:s.customers){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& r){return r.route.startKey==0 && r.route.customerSequence==std::vector<int>{c.id};});
        check(it!=all.routes().end(),"singleton UB fixture infeasible");sum+=it->cost;}
    for(const auto& k:s.externalStarts){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& r){return r.route.startKey==k.startKey && r.route.customerSequence.empty();});
        check(it!=all.routes().end(),"external UB fixture infeasible");sum+=it->cost;}
    return sum;
}
struct Fixture {
    std::shared_ptr<const StageData> data;
    BranchContext context;
    std::shared_ptr<const NgState> ng;
    std::shared_ptr<const CutState> cuts;
    RmpDuals dual;
    Fixture(const StageProblem& s,BranchContext c,bool relaxed,bool withCuts,int serial)
        :data(std::make_shared<const StageData>(s)),context(normalizeBranches(s,c)) {
        if(relaxed)ng=makeNgState(data,1);
        RouteOpt::Cuts::CutId next=1;
        if(withCuts){cuts=appendRccCuts(data,{},allSets(s),next);cuts=appendLmSrcCuts(data,cuts,rank1Specs(s,serial),next);}
        dual.stageId=s.stageId;dual.modelRevision=31;dual.context=context;dual.phase=RmpPhase::Cost;
        dual.ng=ng;dual.cuts=cuts;dual.stamp={77,ng?ng->revision:0,cuts?cuts->revision:0};
        for(const auto& x:s.customers)dual.customers[x.id]=double((x.id*7+serial*11)%37)-8;
        for(const auto& k:s.externalStarts)dual.externalStarts[k.startKey]=double((k.startKey+serial*3)%17)-5;
        if(ng)for(const auto& a:ngBranchRows(context))dual.branches[a]=serial%2?2.75:-1.25;
        if(cuts)for(const auto& row:cuts->definitions)dual.cutDuals[row.id]=serial%3?-double(1+row.id%4):-.000000001;
    }
};
StageProblem dense(int serial=0) {
    auto s=sample();s.stageId=700+serial;s.fixedCostAfterTau=10000+serial;s.originStart.remainingCapacity=4;
    s.customers.push_back({17,{8,3},1,0,90,1});
    if(serial%3==0){for(auto& c:s.customers)c.demand=0;for(auto& k:s.externalStarts)k.remainingCapacity=0;}
    return s;
}
StageProblem jumpStage() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=3;
    // i->j alone costs 40. Visiting k before i contributes dual 20 but
    // consumes service time 20: the useful i->j bucket occurs strictly later.
    s.customers={{3,{10,0},1,0,90,0},{5,{-10,0},1,0,90,0},{8,{10,0},1,0,10,20}};
    return s;
}
void direct() {
    P::BucketGraph graph;graph.customers=2;graph.lower={0,10,20,30};
    P::StartArcFilter filter;filter.startKey=42;filter.customers=2;filter.bucketCount=4;filter.nextBins.resize(16);
    auto at=[&](int i,int j,int b)->int&{return filter.nextBins[(b*2+i-1)*2+j-1];};
    for(int b=0;b<4;++b)for(int i=1;i<=2;++i)for(int j=1;j<=2;++j)at(i,j,b)=b;
    at(1,2,0)=at(1,2,1)=2;at(1,2,3)=-1;
    for(double t:{0.,std::nextafter(10.,0.),10.,std::nextafter(20.,0.)}){
        const auto moved=filter.departure(1,2,t,graph,true);check(moved.has_value(),"jump omitted next surviving bucket");close(*moved,20);
        check(!filter.departure(1,2,t,graph,false),"disabled jump traversed deleted bucket");}
    close(*filter.departure(1,2,20,graph,true),20);close(*filter.departure(1,2,29,graph,true),29);
    check(!filter.departure(1,2,30,graph,true),"last deleted bucket invented jump");
    close(*filter.departure(0,2,4,graph,true),4);close(*filter.departure(1,3,4,graph,true),4);
    close(*filter.departure(2,1,4,graph,true),4);
    check(graph.lower==std::vector<double>({0,10,20,30}),"filter mutated shared graph");
    auto stage=sample();stage.customers.resize(2);stage.externalStarts.clear();
    Fixture f(stage,{},false,false,0);P::PreparedStage data(f.data,{});
    PricingOptions o;o.safeArcs.enabled=true;o.safeArcs.jumpArcs=false;
    P::Budget budget{P::Clock::now(),o};PricingStatistics stats;P::Work w(data,stage.originStart,f.dual,budget,stats);
    w.safeFilter=&filter;w.filterGraph=&graph;
    P::Label earlier,later;earlier.vertex=later.vertex=1;earlier.time=4;later.time=5;earlier.visited.set(1);later.visited.set(1);
    check(!w.dominates(earlier,later),"no-jump same-bin unequal-time dominance can lose a later surviving extension");
    o.safeArcs.jumpArcs=true;check(w.dominates(earlier,later),"jump failed to restore ordinary resource dominance");
    o.safeArcs.jumpArcs=false;later.time=earlier.time;check(w.dominates(earlier,later),"no-jump rejected safe equal-time dominance");
}
void safety() {
    std::size_t builds=0,removed=0,solutions=0,finiteDeletedRoutes=0;
    for(int trial=0;trial<13;++trial){auto s=trial==12?jumpStage():dense(trial);if(trial%4==1)for(auto& c:s.customers)c.location.x*=3;
        const auto elementary=enumerateStage(s);const double optimum=integerSolutions(elementary,{});
        check(std::isfinite(optimum),"safety fixture has no integer UB");
        for(auto strategy:strategies)for(bool relaxed:{false,true})for(bool cutsOn:{false,true}){
            BranchContext ctx{std::size_t(trial),strategy,{}};
            if(trial%2)ctx.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},false});
            if(trial%3==2)ctx.decisions.push_back(ArcDecision{{0,S,C(8)},true});
            Fixture f(s,ctx,relaxed,cutsOn,trial);
            if(trial==12){for(auto& [id,y]:f.dual.customers)y=id==8?20:0;for(auto& [id,y]:f.dual.cutDuals)y=0;}
            P::PreparedStage data(f.data,f.context);data.ng=f.ng;data.cuts=f.cuts;
            PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=trial==12?10:4+trial%4;
            P::Budget budget{P::Clock::now(),o};PricingStatistics stats;P::RoundCosts costs(data,f.dual,budget);
            P::Work work(data,s.originStart,f.dual,budget,stats,nullptr,&costs,false);const auto graph=P::buildBucketGraph(work);
            const auto before=graph.lower;const auto masks=P::buildSafeArcFilters(data,f.dual,costs,budget,stats,graph,optimum+trial%3,10000000);
            check(masks.has_value(),"ordinary small bound hit work cap");++builds;removed+=masks->removed;
            const auto all=universe(s,f.context,f.ng);double trueMin=0;
            for(const auto& r:all)trueMin=std::min(trueMin,mixedRc(r,f.dual));
            check(masks->minimumReducedCost<=trueMin+1e-7,"delta is not a lower bound on every start route");
            std::vector<bool> routeDeleted(elementary.routes().size());
            auto starts=s.externalStarts;starts.push_back(s.originStart);
            auto usesDeleted=[&](const EnumeratedRoute& r,bool checkBound=true){const auto* filter=masks->find(r.route.startKey);check(filter,"missing start-specific filter");
                const auto it=std::find_if(starts.begin(),starts.end(),[&](const auto& k){return k.startKey==r.route.startKey;});
                auto pos=it->location;double time=it->startTime;int from=0;bool hit=false;
                for(int id:r.route.customerSequence){const int to=f.data->index.at(id);if(from){const auto bin=graph.bin(time);
                    const auto index=(bin*s.customers.size()+from-1)*s.customers.size()+to-1;
                    if(filter->nextBins.at(index)!=int(bin))hit=true;}
                    const auto& c=s.customers[to-1];time=std::max(time+NgOracle::distance(pos,c.location),c.readyTime)+c.serviceTime;from=to;pos=c.location;}
                if(hit && checkBound){check(filter->deletedMinimum<=mixedRc(r,f.dual)+1e-6,"deleted-domain bound exceeds an independently enumerated route");++finiteDeletedRoutes;}
                return hit;};
            for(const auto& r:all)usesDeleted(r);
            for(std::size_t i=0;i<elementary.routes().size();++i)routeDeleted[i]=usesDeleted(elementary.routes()[i],false);
            integerSolutions(elementary,f.context,[&](const auto& chosen,double cost){if(cost>optimum+trial%3+1e-7)return;
                ++solutions;++integerChecks;for(auto r:chosen)check(!routeDeleted[r],"safe fixing removed route in an integer solution at/below UB");});
            check(graph.lower==before,"bound builder mutated base graph");
        }}
    check(builds==208 && removed>0 && solutions>0 && finiteDeletedRoutes>0,"safety did not exercise finite-cost removal/integer selections");
    std::cout<<"builds="<<builds<<" removed="<<removed<<" checked integer selections="<<solutions<<" deleted feasible routes="<<finiteDeletedRoutes<<'\n';
}
void exact() {
    for(int trial=0;trial<12;++trial){auto s=dense(trial);const auto elementary=enumerateStage(s);const double upper=integerSolutions(elementary,{});
        for(auto strategy:strategies)for(bool relaxed:{false,true})for(bool cutsOn:{false,true}){
            BranchContext ctx{std::size_t(trial),strategy,{}};
            if(trial%2)ctx.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:42,C(3),C(5)},false});
            if(trial%3==2)ctx.decisions.push_back(ArcDecision{{0,S,C(8)},true});
            Fixture f(s,ctx,relaxed,cutsOn,trial);const Expected expected(universe(s,f.context,f.ng),f.dual);
            DVRP_PricingController engine(f.data,f.context);engine.bindNg(f.ng);engine.bindCuts(f.cuts);
            for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})for(bool enabled:{false,true}){
                PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=3+trial%5;o.direction=direction;
                o.safeArcs.enabled=enabled;o.incumbentRouteCost=upper;o.maxNegativeRoutesPerStart=8;
                o.meetingFraction=double(trial%5)/4;o.balanceBidirectional=false;o.shareBackwardLabels=trial%2;
                const auto r=engine.price(f.dual,o);verify(r,expected);
                if(!enabled)check(!r.statistics.safeArcBuilds && !r.statistics.safeArcsRemoved,"disabled safe fixing ran");
            }
        }}
    const auto s=jumpStage();Fixture f(s,{},false,false,0);
    for(auto& [id,y]:f.dual.customers)y=id==8?20:0;
    const Expected expected(universe(s,{},nullptr),f.dual);
    std::size_t actualJumps=0;
    for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})for(bool jump:{false,true}){
        DVRP_PricingController engine(s);PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=10;
        o.safeArcs.enabled=true;o.safeArcs.jumpArcs=jump;o.incumbentRouteCost=40;o.direction=direction;o.balanceBidirectional=false;
        const auto r=engine.price(f.dual,o);verify(r,expected);check(r.statistics.safeArcsRemoved>0,"jump fixture has no deleted bucket arcs");
        if(jump)actualJumps+=r.statistics.safeArcJumps;else check(!r.statistics.safeArcJumps,"disabled jumps still executed");
    }
    check(actualJumps>0,"no production resource jump was executed");
    check(deleted>0 && certificates+fallbacks>0,"enabled pricing never consumed a reduced graph");
}
void boundaries() {
    std::vector<StageProblem> stages;
    auto s=sample();for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;c.readyTime=25;c.dueDate=25;}
    for(auto& k:s.externalStarts){k.location={0,0};k.remainingCapacity=0;k.startTime=25;}
    stages.push_back(s);
    for(double time:{std::nextafter((100.+1e-6)/4,0.),(100.+1e-6)/4,std::nextafter((100.+1e-6)/4,100.)}){
        auto t=sample();t.currentTime=time;t.originStart.startTime=time;for(auto& c:t.customers){c.location={0,0};c.readyTime=time;c.dueDate=time;c.serviceTime=0;c.demand=0;}
        for(auto& k:t.externalStarts){k.location={0,0};k.startTime=time;k.remainingCapacity=0;}stages.push_back(t);}
    s=sample();s.customers={{3,{50,0},1,0,1,0}};s.externalStarts={{42,StartKind::External,99,{50,0},0,1}};stages.push_back(s);
    // Origin has no route, while the external vehicle covers both customers.
    // Its removed origin buckets cannot certify a no-route claim: a real
    // full-graph fallback is mandatory even though this fixture is feasible.
    s.customers.push_back({5,{50,0},1,0,1,0});s.externalStarts.front().remainingCapacity=2;stages.push_back(s);
    s=sample();s.customers.clear();stages.push_back(s);s.externalStarts.clear();stages.push_back(s);
    for(std::size_t i=0;i<stages.size();++i){const auto& stage=stages[i];Fixture f(stage,{},false,false,int(i));
        for(auto& [id,y]:f.dual.customers)y=-3;for(auto& [key,y]:f.dual.externalStarts)y=-4;
        const Expected expected(universe(stage,{},nullptr),f.dual);DVRP_PricingController engine(stage);
        for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})for(bool jump:{false,true}){
            PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=4;o.safeArcs.enabled=true;o.safeArcs.jumpArcs=jump;
            o.incumbentRouteCost=1000;o.direction=direction;o.balanceBidirectional=false;verify(engine.price(f.dual,o),expected);}
        // Shift only an external equality dual on the SAME controller/cache.
        if(!stage.externalStarts.empty()){f.dual.externalStarts.begin()->second+=13;PricingOptions o;o.backend=PricingBackend::BucketGraph;
            o.safeArcs.enabled=true;o.incumbentRouteCost=1000;verify(engine.price(f.dual,o),Expected(universe(stage,{},nullptr),f.dual));}
    }
    check(fallbacks>0,"missing-route reduced domain never exercised full-graph proof fallback");
}
void limits() {
    const auto s=dense();Fixture f(s,{},false,false,0);const Expected expected(universe(s,{},nullptr),f.dual);
    DVRP_PricingController engine(f.data,{});PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=7;o.safeArcs.enabled=true;o.incumbentRouteCost=simpleUpper(s);
    o.safeArcs.maxWork=0;auto soft=engine.price(f.dual,o);verify(soft,expected);
    check(soft.statistics.safeArcSoftStops>0 && !soft.statistics.safeArcsRemoved,"soft work exhaustion published partial deletion");
    o.safeArcs.maxWork=10000000;
    for(int limit=0;limit<2;++limit){auto stopped=o;if(limit==0)stopped.timeLimitSeconds=0;else stopped.maxLabels=1;
        auto r=engine.price(f.dual,stopped);check(r.status==(limit?PricingStatus::ResourceLimit:PricingStatus::TimeLimit),"hard interruption changed status");
        check(r.starts.empty() && r.candidates.empty(),"hard interrupted safe graph leaked exact evidence");}
    verify(engine.price(f.dual,o),expected);
    o.incumbentRouteCost.reset();auto missing=engine.price(f.dual,o);verify(missing,expected);check(!missing.statistics.safeArcBuilds,"no incumbent still built cost filter");
    o.incumbentRouteCost=simpleUpper(s);o.backend=PricingBackend::PlainLabeling;auto plain=engine.price(f.dual,o);verify(plain,expected);check(!plain.statistics.safeArcBuilds,"plain labeling used bucket fixing");
    o.backend=PricingBackend::BucketGraph;auto phase=f.dual;phase.phase=RmpPhase::Feasibility;
    auto feasibility=engine.price(phase,o);verify(feasibility,Expected(universe(s,{},nullptr),phase));check(!feasibility.statistics.safeArcBuilds,"Phase-I used incumbent gap");
    auto search=f.dual;search.heuristicOnly=true;o.level=PricingLevel::Heavy;
    auto heuristic=engine.price(search,o);check(heuristic.starts.empty() && !heuristic.statistics.safeArcBuilds,"smoothed search supplied a gap proof");
    // One controller/cache survives all these calls. Numeric masks must not.
    o.level=PricingLevel::Exact;auto changed=f.dual;changed.customers.begin()->second+=31;changed.externalStarts.begin()->second-=17;
    verify(engine.price(changed,o),Expected(universe(s,{},nullptr),changed));
    o.cacheBucketGraph=false;auto uncached=engine.price(changed,o);verify(uncached,Expected(universe(s,{},nullptr),changed));
    check(uncached.statistics.graphBuilds>0,"disabled topology cache still reused graph");
    o.cacheBucketGraph=true;o.bucketCount=3;auto resized=engine.price(changed,o);verify(resized,Expected(universe(s,{},nullptr),changed));
    check(resized.statistics.graphBuilds>0,"changed bucket count retained wrong topology");
    o.maxGraphNodes=0;auto tooSmall=engine.price(changed,o);
    check(tooSmall.status==PricingStatus::ResourceLimit && tooSmall.starts.empty() && tooSmall.candidates.empty(),"cached graph bypassed reduced graph-node budget");
    o.maxGraphNodes=100000;verify(engine.price(changed,o),Expected(universe(s,{},nullptr),changed));
    const auto ng=makeNgState(f.data,1);engine.bindNg(ng);changed.ng=ng;changed.stamp.ngRevision=ng->revision;
    verify(engine.price(changed,o),Expected(universe(s,{},ng),changed));
    RouteOpt::Cuts::CutId next=1;auto cuts=appendRccCuts(f.data,{},allSets(s),next);cuts=appendLmSrcCuts(f.data,cuts,rank1Specs(s),next);
    engine.bindCuts(cuts);changed.cuts=cuts;changed.stamp.cutRevision=cuts->revision;
    for(const auto& c:cuts->definitions)changed.cutDuals[c.id]=-1.5;
    verify(engine.price(changed,o),Expected(universe(s,{},ng),changed));
    BranchContext child{0,BranchStrategy::StartDirectedArc,{ArcDecision{{42,C(3),C(5)},false},ArcDecision{{0,S,C(8)},true}}};
    child=normalizeBranches(s,child);engine.bindContext(child);changed.context=child;
    for(const auto& a:ngBranchRows(child))changed.branches[a]=2.25;
    verify(engine.price(changed,o),Expected(universe(s,child,ng),changed));
    // Same numeric node id, a genuinely different branch restriction.
    child.decisions={ArcDecision{{42,C(3),C(5)},true}};child=normalizeBranches(s,child);
    engine.bindContext(child);changed.context=child;changed.branches.clear();for(const auto& a:ngBranchRows(child))changed.branches[a]=-3.75;
    verify(engine.price(changed,o),Expected(universe(s,child,ng),changed));
    changed.phase=RmpPhase::Feasibility;auto phaseReset=engine.price(changed,o);verify(phaseReset,Expected(universe(s,child,ng),changed));
    check(!phaseReset.statistics.safeArcBuilds,"bound mask survived a Cost-to-Phase-I change");
    engine.bindContext({});engine.bindCuts({});engine.bindNg({});verify(engine.price(f.dual,o),expected);
}
}
int main(int argc,char** argv){try{check(argc==2,"expected A06 test group");const std::string name=argv[1];
    if(name=="direct")direct();else if(name=="safety")safety();else if(name=="exact")exact();else if(name=="boundaries")boundaries();else if(name=="limits")limits();else throw std::runtime_error("unknown A06 filter group");
    std::cout<<"PASS safe-arcs "<<name<<" calls="<<calls<<" witnesses="<<routeChecks<<" integer="<<integerChecks
        <<" removed="<<deleted<<" certificates="<<certificates<<" fallbacks="<<fallbacks<<" jumps="<<jumps<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
