// Independent allowed-route enumeration and segmented-floor cut oracle.
// No production backward propagation, join, or dominance is used by the oracle.
#include "../cuts/cut_test_support.hpp"
#include "bidirectional_internal.hpp"
#include <iostream>
using namespace CutTest;
namespace {
std::size_t calls{},witnesses{},bucketChecks{},bucketSkips{},suffixSkips{},indexReuses{},capacityStarts{},capacityStops{};
// Compute the independent answer ONCE per fixed (universe, dual), not once per
// implementation being compared. No production pricing or coefficient code.
struct Expected {
    std::map<int,double> minima;
    std::map<std::pair<int,std::vector<int>>,std::pair<double,double>> routes;
    Expected(const std::vector<EnumeratedRoute>& all,const RmpDuals& dual) {
        minima[0]=std::numeric_limits<double>::infinity();
        for(const auto& [key,value]:dual.externalStarts)minima[key]=std::numeric_limits<double>::infinity();
        for(const auto& r:all) {
            const auto rc=mixedRc(r,dual);
            minima.at(r.route.startKey)=std::min(minima.at(r.route.startKey),rc);
            check(routes.emplace(std::make_pair(r.route.startKey,r.route.customerSequence),std::make_pair(r.cost,rc)).second,"oracle duplicate route");
        }
    }
};
void verify(const PricingResult& result,const Expected& expected) {
    check(result.status==PricingStatus::Complete,result.message);++calls;
    check(result.starts.size()==expected.minima.size(),"missing start result");std::set<int> seen;
    for(const auto& start:result.starts) {
        check(seen.insert(start.startKey).second,"duplicate start result");
        const auto best=expected.minima.at(start.startKey);
        check(start.hasFeasibleRoute==std::isfinite(best),"bidirectional feasibility differs");
        if(start.hasFeasibleRoute){check(start.minimumReducedCost.has_value()&&start.bestRoute.has_value(),"missing minimum witness");close(*start.minimumReducedCost,best,"bidirectional minimum differs");close(start.bestRoute->reducedCost,*start.minimumReducedCost,"minimum witness mismatch");}
        else check(!start.minimumReducedCost && !start.bestRoute,"infeasible start has a witness");
    }
    auto audit=[&](const PricedRoute& r) {
        auto it=expected.routes.find({r.route.startKey,r.route.customerSequence});
        check(it!=expected.routes.end(),"joined route is outside independent universe");close(r.cost,it->second.first);close(r.reducedCost,it->second.second);++witnesses;
    };
    for(const auto& r:result.candidates)audit(r);
    for(const auto& r:result.starts)if(r.bestRoute)audit(*r.bestRoute);
}
void verify(const PricingResult& r,const std::vector<EnumeratedRoute>& all,const RmpDuals& dual){verify(r,Expected(all,dual));}
void exercise(const StageProblem& s,int trial,std::mt19937& rng,bool thorough,bool execute=true,bool bucketBounds=false,
              BidirectionalSplitResource splitResource=BidirectionalSplitResource::Time) {
    auto data=std::make_shared<const StageData>(s);const auto elementary=enumerateStage(s);
    for(auto strategy:strategies) {
        BranchContext ctx{std::size_t(trial),strategy,{}};auto choices=candidates(elementary,strategy);
        for(int i=0;i<trial%4&&!choices.empty();++i){auto a=choices[rng()%choices.size()];a.use=rng()%2;ctx.decisions.push_back(a);}
        ctx=normalizeBranches(s,ctx);
        for(bool relaxed:{false,true})for(bool withCuts:{false,true}) {
            auto ng=relaxed?makeNgState(data,1+trial%2):nullptr;
            RouteOpt::Cuts::CutId next=1;std::shared_ptr<const CutState> cuts;
            if(withCuts){cuts=appendRccCuts(data,{},allSets(s),next);cuts=appendLmSrcCuts(data,cuts,rank1Specs(s,trial),next);}
            const auto all=execute?universe(s,ctx,ng):std::vector<EnumeratedRoute>{};
            DVRP_PricingController p(data,ctx);p.bindNg(ng);p.bindCuts(cuts);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
                RmpDuals d;d.stageId=s.stageId;d.context=ctx;d.phase=phase;d.ng=ng;d.cuts=cuts;d.stamp={71,ng?ng->revision:0,cuts?cuts->revision:0};
                for(const auto& c:s.customers)d.customers[c.id]=double(int(rng()%61)-20)/3;
                for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(int(rng()%21)-10)/3;
                if(ng)for(const auto& arc:ngBranchRows(ctx))d.branches[arc]=double(int(rng()%51)-25)/3;
                if(cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=trial%3?-double(rng()%9):-1e-10;
                if(!execute)continue; // Consume the same RNG stream without repeating unselected pricing calls.
                const Expected expected(all,d);
                for(auto backend:backends) {
                    PricingOptions o;o.backend=backend;o.bucketCount=1+trial%7;o.maxNegativeRoutesPerStart=16;o.balanceBidirectional=false;
                    o.bidirectionalBucketBounds=bucketBounds;o.splitResource=splitResource;
                    verify(p.price(d,o),expected);
                    o.direction=PricingDirection::Bidirectional;
                    const std::vector<double> splits=thorough?std::vector<double>{0.,0.3,0.5,1.}:std::vector<double>{double(trial%5)/4};
                    for(double split:splits)for(bool share:{false,true}) {
                        o.meetingFraction=split;o.shareBackwardLabels=share;
                        const auto r=p.price(d,o);
                        try {verify(r,expected);}catch(const std::exception& e){throw std::runtime_error(std::string(e.what())+" trial="+std::to_string(trial)+" strategy="+branchStrategyName(strategy)+" ng="+std::to_string(relaxed)+" cuts="+std::to_string(withCuts)+" split="+std::to_string(split)+" bucket="+std::to_string(backend==PricingBackend::BucketGraph));}
                        check(r.direction==PricingDirection::Bidirectional,"wrong actual direction");
                        check(r.statistics.backwardGroups>0,"backward search was not run");
                        if(backend==PricingBackend::PlainLabeling)check(!r.statistics.graphBuilds&&!r.statistics.graphCacheHits,"plain built graph");
                        if(!bucketBounds || backend==PricingBackend::PlainLabeling)
                            check(!r.statistics.joinBucketBoundChecks&&!r.statistics.joinBucketBoundSkips&&!r.statistics.joinSuffixBoundSkips&&!r.statistics.backwardIndexReuses,"disabled/plain path used bucket join bounds");
                        bucketChecks+=r.statistics.joinBucketBoundChecks;bucketSkips+=r.statistics.joinBucketBoundSkips;
                        suffixSkips+=r.statistics.joinSuffixBoundSkips;indexReuses+=r.statistics.backwardIndexReuses;
                        capacityStarts+=r.statistics.capacitySplitStarts;capacityStops+=r.statistics.capacityFrontierStops;
                        if(splitResource==BidirectionalSplitResource::Time)
                            check(!r.statistics.capacitySplitStarts&&!r.statistics.capacityFrontierStops,"Time used capacity split");
                        else check(r.statistics.capacitySplitStarts==s.externalStarts.size()+1,"capacity split did not cover each start");
                    }
                }
            }
        }
    }
}
void random(int first=0,int last=100) {
    check(first>=0&&first<last&&last<=100,"invalid random range");
    std::mt19937 rng(20261127);
    for(int t=0;t<100;++t){auto s=randomStage(rng,t);
        if(t%5==0)while(s.customers.size()<5){int i=int(s.customers.size());s.customers.push_back({201+i*11,{double(i+1),double(i%3)},1,0,50,0});}
        try{exercise(s,t,rng,false,t>=first&&t<last);}catch(const std::exception& e){save(s,t,e.what(),20261127);throw;}}
}
void fixtures() {
    std::mt19937 rng(20261127);auto s=sample();exercise(s,0,rng,true);
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;c.readyTime=0;}
    for(auto& k:s.externalStarts){k.location={0,0};k.remainingCapacity=0;k.startTime=80;}
    exercise(s,4,rng,true);
    s=sample();for(auto& c:s.customers){c.readyTime=40;c.dueDate=60;c.serviceTime=5;}
    exercise(s,8,rng,true);s.customers.clear();exercise(s,0,rng,true);s.externalStarts.clear();exercise(s,0,rng,true);
}
RmpDuals simpleDuals(const StageProblem& s) {
    RmpDuals d;d.stageId=s.stageId;d.phase=RmpPhase::Cost;
    for(const auto& c:s.customers)d.customers[c.id]=0;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=0;
    return d;
}
void routeoptFrontier() {
    using RouteOpt::Application::DVRP::PricingDetail::BidirectionalWorkspace;
    BidirectionalWorkspace feedback;
    auto adjust=[&](unsigned f,unsigned b,double expected) {
        feedback.liveForward=f;feedback.liveBackward=b;
        feedback.adjustMeeting(feedback.balancedFraction,true);
        check(std::abs(feedback.balancedFraction-expected)<1e-12,"wrong surviving-label feedback");
    };
    adjust(120,100,.5);    // strict threshold
    adjust(121,100,.4);
    adjust(200,100,.32);
    adjust(100,150,.352);  // relative +10% after direction change
    adjust(0,0,.352);
    adjust(1,0,.3344);     // -5%
    feedback.adjustMeeting(.5,false);
    check(std::abs(feedback.balancedFraction-.4)<1e-12,"new split inherited direction decay");
    // Late windows leave the forward customer lists empty. The backward
    // group moves the split once; rejected calls and child probes cannot.
    for(auto backend:backends) {
        auto stage=sample();
        for(auto& c:stage.customers)c.readyTime=80;
        auto dual=simpleDuals(stage);
        PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
        o.routeoptSupply=true;o.frontierJoins=true;o.balanceBidirectional=true;
        DVRP_PricingController engine(stage);
        auto priceAt=[&](double t) {
            const auto r=engine.price(dual,o);
            verify(r,universe(stage,dual.context,{}),dual);
            check(std::abs(r.statistics.meetingPoint-t)<1e-9,"stale or non-root meeting feedback");
        };
        priceAt(50);
        const auto quota=o.maxLabels;o.maxLabels=0;
        check(engine.price(dual,o).status==PricingStatus::ResourceLimit,"expected interrupted pricing");
        o.maxLabels=quota;
        dual.context={7,BranchStrategy::StartDirectedArc,{ArcDecision{{3,C(3),C(5)},false}}};
        engine.bindContext(dual.context);
        priceAt(60);priceAt(60);
        dual.context={};engine.bindContext(dual.context);priceAt(60);priceAt(72);
        o.balanceBidirectional=false;priceAt(50);
        o.balanceBidirectional=true;o.meetingFraction=.4;priceAt(40);
    }
    std::mt19937 rng(20261208);
    for(int t=0;t<20;++t) {
        auto s=t?randomStage(rng,t):sample();
        auto d=simpleDuals(s);for(auto& [id,value]:d.customers)value=15.+double(id%7);
        for(auto backend:backends)for(double fraction:{0.,.5,1.})for(std::size_t batch:{1u,16u,30u,1000u}) {
            DVRP_PricingController engine(s);PricingOptions o;
            o.backend=backend;o.direction=PricingDirection::Bidirectional;
            o.meetingFraction=fraction;o.balanceBidirectional=false;o.maxNegativeRoutesPerStart=batch;
            o.frontierJoins=true;o.routeoptSupply=true;o.bidirectionalBucketBounds=true;
            // The oracle enumerates independently; it does not consume frontier
            // records, candidate thresholds or production dominance.
            verify(engine.price(d,o),universe(s,{},nullptr),d);
        }
    }
}
void boundaries() {
    // Later unrestricted vertices can inherit a much earlier latest time from a
    // constrained suffix. Zero-resource edges must stay in that earlier SCC.
    auto s=sample();s.customers.clear();
    for(int i=0;i<4;++i)s.customers.push_back({31+7*i,{5,0},0,0,i?100.:25.,0});
    for(auto& k:s.externalStarts){k.startTime=10;k.remainingCapacity=0;}
    auto checkStage=[&](const StageProblem& stage) {
        auto data=std::make_shared<const StageData>(stage);DVRP_PricingController p(data,{});
        for(bool relaxed:{false,true}) {
            auto ng=relaxed?makeNgState(data,1):nullptr;p.bindNg(ng);
            auto d=simpleDuals(stage);d.ng=ng;d.stamp.ngRevision=ng?ng->revision:0;
            for(auto& [id,value]:d.customers)value=20;
            const auto all=universe(stage,{},ng);
            for(auto backend:backends)for(double fraction:{0.,.25,.5,1.}) {
                PricingOptions o;o.backend=backend;o.bucketCount=4;o.direction=PricingDirection::Bidirectional;
                o.balanceBidirectional=false;o.meetingFraction=fraction;
                const auto r=p.price(d,o);verify(r,all,d);
                check(r.starts.size()==stage.externalStarts.size()+1,"missing start result");
                check(r.statistics.peakRetainedLabels<=o.maxLabels,"combined quota accounting");
            }
        }
    };
    checkStage(s);
    // Source/vertex numeric identity does not mean they are the same object.
    s.customers.front().id=s.externalStarts.front().startKey;checkStage(s);
    // Exact and either side of service-window tolerance, with service time.
    s=sample();s.customers.resize(1);auto& c=s.customers.front();c.location={0,0};c.readyTime=0;c.dueDate=25;c.serviceTime=5;
    for(double offset:{0.,.25e-6,1.e-6,1.75e-6}) {
        for(auto& k:s.externalStarts){k.location={0,0};k.startTime=25+offset;}
        checkStage(s);
    }
    // Same stage id but different resources: no shared cache by numeric id.
    s.customers.front().dueDate=20;checkStage(s);
}
void sharing() {
    auto s=sample();DVRP_PricingController p(s);auto d=simpleDuals(s);PricingOptions o;
    o.direction=PricingDirection::Bidirectional;o.balanceBidirectional=false;
    const auto all=universe(s,{},nullptr);
    for(auto backend:backends){o.backend=backend;auto r=p.price(d,o);verify(r,all,d);
        check(r.statistics.backwardGroups==1&&r.statistics.backwardReuseStarts==s.externalStarts.size(),"compatible starts not shared");
        for(const auto& a:r.starts)if(a.minimumReducedCost)check(*a.minimumReducedCost>=0,"nonnegative-minimum fixture did not test nonnegative RC");
        o.shareBackwardLabels=false;r=p.price(d,o);verify(r,all,d);check(r.statistics.backwardGroups==s.externalStarts.size()+1,"forced separation ignored");o.shareBackwardLabels=true;
    }
    BranchContext ctx{0,BranchStrategy::StartDirectedArc,{ArcDecision{{s.externalStarts.front().startKey,C(3),C(5)},false}}};
    ctx=normalizeBranches(s,ctx);p.bindContext(ctx);d.context=ctx;auto r=p.price(d,o);verify(r,universe(s,ctx,nullptr),d);
    check(r.statistics.backwardGroups>1,"incompatible start restriction shared");
    p.bindContext({});d.context={};o.level=PricingLevel::Heavy;r=p.price(d,o);
    check(r.direction==PricingDirection::Forward && r.starts.empty() && !r.statistics.backwardGroups,"heuristic silently became bidirectional exact");
}
void limits() {
    auto s=sample();DVRP_PricingController p(s);auto d=simpleDuals(s);PricingOptions o;
    o.direction=PricingDirection::Bidirectional;o.backend=PricingBackend::BucketGraph;o.balanceBidirectional=false;
    auto good=p.price(d,o);check(good.status==PricingStatus::Complete,good.message);check(good.statistics.graphBuilds==2,"two directional graphs not built");
    auto hit=p.price(d,o);check(hit.statistics.graphBuilds==0&&hit.statistics.graphCacheHits==2,"directional topology cache miss");
    auto stopped=[&](PricingStatus status){const auto r=p.price(d,o);check(r.status==status,r.message);check(r.starts.empty()&&r.candidates.empty(),"partial evidence escaped");};
    o.maxLabels=1;stopped(PricingStatus::ResourceLimit);o.maxLabels=200000;
    o.maxGraphNodes=good.statistics.bucketNodes-1;stopped(PricingStatus::ResourceLimit);o.maxGraphNodes=100000;
    o.timeLimitSeconds=0;stopped(PricingStatus::TimeLimit);o.timeLimitSeconds=60;
    verify(p.price(d,o),universe(s,{},nullptr),d);
    o.bucketCount=3;good=p.price(d,o);check(good.status==PricingStatus::Complete&&good.statistics.graphBuilds==2,"bucket change not rebuilt");
    o.meetingFraction=-1;stopped(PricingStatus::Error);o.meetingFraction=.5;
    p.bindContext({0,BranchStrategy::RyanFoster,{}});d.context={0,BranchStrategy::RyanFoster,{}};stopped(PricingStatus::Error);
}
void exactBatchSizes() {
    // The cap changes the candidate batch, never the minimum certificate.
    // Reuse the same controller after phase/dual/cap changes to catch stale
    // join cutoffs. The independent universe does not use production labeling.
    const auto s=sample();auto data=std::make_shared<const StageData>(s);
    const auto elementary=enumerateStage(s);
    std::size_t comparisons=0;
    for(auto strategy:strategies)for(bool relaxed:{false,true})for(bool arcMemory:{false,true}) {
        BranchContext ctx{31,strategy,{}};const auto choices=candidates(elementary,strategy);
        if(!choices.empty()){auto decision=choices.front();decision.use=false;ctx.decisions.push_back(decision);}
        ctx=normalizeBranches(s,ctx);
        auto ng=relaxed?makeNgState(data,1):nullptr;
        RouteOpt::Cuts::LmSrcSpec lm{{3,5,8},{3,5,8}};
        if(arcMemory){lm.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;lm.memory.clear();lm.arcMemory={{3,5},{3,8},{5,8}};}
        RouteOpt::Cuts::CutId next=1;auto cuts=appendLmSrcCuts(data,{},std::vector<RouteOpt::Cuts::LmSrcSpec>{lm},next);
        DVRP_PricingController pricing(data,ctx);pricing.bindNg(ng);pricing.bindCuts(cuts);
        auto d=simpleDuals(s);d.context=ctx;d.ng=ng;d.cuts=cuts;d.stamp={31,ng?ng->revision:0,cuts->revision};
        d.cutDuals[cuts->definitions.front().id]=-3;
        if(ng)for(const auto& row:ngBranchRows(ctx))d.branches[row]=-2;
        const auto all=universe(s,ctx,ng);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(double customerDual:{0.,30.}) {
            d.phase=phase;for(auto& [id,value]:d.customers)value=customerDual;
            for(auto& [id,value]:d.externalStarts)value=customerDual==0.?-5.:7.;
            const Expected expected(all,d);
            for(auto backend:backends)for(auto axis:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
                PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
                o.balanceBidirectional=false;o.bidirectionalBucketBounds=true;o.bucketCount=4;o.splitResource=axis;
                for(std::size_t cap:{1u,16u,1000u}) {
                    o.maxNegativeRoutesPerStart=cap;const auto result=pricing.price(d,o);verify(result,expected);++comparisons;
                    std::map<int,std::size_t> counts;std::set<std::pair<int,std::vector<int>>> unique;
                    for(const auto& r:result.candidates){check(++counts[r.route.startKey]<=cap,"exact batch cap exceeded");
                        check(unique.emplace(r.route.startKey,r.route.customerSequence).second,"exact batch duplicate");
                        check(r.reducedCost<RouteOpt::RC_TOLERANCE,"exact batch contains nonnegative route");}
                    for(const auto& start:result.starts)if(start.minimumReducedCost&&*start.minimumReducedCost<RouteOpt::RC_TOLERANCE)
                        check(start.bestRoute&&unique.contains({start.startKey,start.bestRoute->route.customerSequence}),"exact batch lost minimum witness");
                }
                o.timeLimitSeconds=0;const auto interrupted=pricing.price(d,o);
                check(interrupted.status==PricingStatus::TimeLimit&&interrupted.starts.empty()&&interrupted.candidates.empty(),"large batch interrupted proof leak");
                o.timeLimitSeconds=60;verify(pricing.price(d,o),expected);++comparisons;
            }
        }
    }
    std::cout<<"exact_batch_comparisons="<<comparisons<<'\n';
}
void bucketBounds() {
    exactBatchSizes();
    // The expected universe and reduced costs are independently evaluated for
    // each fixed dual/context. Off/on calls use exactly the same input state.
    auto s=sample();auto data=std::make_shared<const StageData>(s);
    DVRP_PricingController p(data,{});auto d=simpleDuals(s);
    PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;
    o.balanceBidirectional=false;o.bucketCount=4;o.maxNegativeRoutesPerStart=16;
    auto paired=[&](const StageProblem& stage,const std::vector<EnumeratedRoute>& all,bool positive=false) {
        const Expected expected(all,d);
        for(bool bounds:{false,true}) {
            o.bidirectionalBucketBounds=bounds;const auto r=p.price(d,o);verify(r,expected);
            if(positive)for(const auto& start:r.starts)if(start.minimumReducedCost)
                check(*start.minimumReducedCost>0,"positive full-domain minimum fixture changed");
            if(bounds) {
                check(r.statistics.backwardIndexReuses==stage.externalStarts.size()+1,"completed backward index not reused by every start");
                bucketChecks+=r.statistics.joinBucketBoundChecks;bucketSkips+=r.statistics.joinBucketBoundSkips;
                suffixSkips+=r.statistics.joinSuffixBoundSkips;indexReuses+=r.statistics.backwardIndexReuses;
            } else check(!r.statistics.joinBucketBoundChecks&&!r.statistics.backwardIndexReuses,"off path used new bounds");
        }
    };
    // Positive minima must not be replaced by a zero- or negative-only cutoff.
    // sample includes different capacities, start times and a source/customer
    // numeric-ID collision. Shared and private backward groups agree.
    for(bool shared:{false,true})for(double split:{0.,.5,1.}) {
        o.shareBackwardLabels=shared;o.meetingFraction=split;
        paired(s,universe(s,{},nullptr),true);
    }
    // Strongly negative customers plus negative cut duals exercise nonnegative
    // join carries. Test node and arc memories against the segmented-floor oracle.
    for(bool arcMemory:{false,true})for(bool relaxed:{false,true}) {
        auto ng=relaxed?makeNgState(data,1):nullptr;
        RouteOpt::Cuts::LmSrcSpec lm{{3,5,8},{3,5,8}};
        if(arcMemory){lm.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;lm.memory.clear();lm.arcMemory={{3,5},{3,8},{5,8}};}
        RouteOpt::Cuts::CutId next=1;
        auto cuts=appendLmSrcCuts(data,{},std::vector<RouteOpt::Cuts::LmSrcSpec>{lm},next);
        // A forced directed arc makes suffix groups source-specific. In ng
        // pricing its branch-row dual is nonzero, so the suffix bounds must be
        // from the actual compatible group rather than a different source.
        BranchContext ctx{19,BranchStrategy::StartDirectedArc,{
            ArcDecision{{3,C(3),C(5)},true},ArcDecision{{42,C(8),C(3)},false}}};
        ctx=normalizeBranches(s,ctx);p.bindContext(ctx);p.bindNg(ng);p.bindCuts(cuts);
        d=simpleDuals(s);d.context=ctx;d.ng=ng;d.cuts=cuts;d.stamp={19,ng?ng->revision:0,cuts->revision};
        for(auto& [id,value]:d.customers)value=20;for(auto& [id,value]:d.externalStarts)value=7;
        d.cutDuals[cuts->definitions.front().id]=-3;
        if(ng)for(const auto& rule:ngBranchRows(ctx))d.branches[rule]=-2;
        const auto all=universe(s,ctx,ng);
        bool positiveCoefficient=false;
        for(const auto& r:all)positiveCoefficient|=oracleCut(r.route,*cuts,cuts->definitions.front())>0;
        check(positiveCoefficient,"cut fixture has no positive route coefficient");
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(bool shared:{false,true})for(double split:{0.,.5,1.}) {
            d.phase=phase;o.shareBackwardLabels=shared;o.meetingFraction=split;paired(s,all);
        }
    }
    // Make the optimal route straddle meeting=50: customer 3 can only be on
    // the forward side, customer 5 only on the backward side. Their residues
    // are both 1, so a zero-carry approximation would give the wrong minimum.
    for(bool arcMemory:{false,true}) {
        auto cross=s;cross.customers[0].dueDate=20;cross.customers[1].readyTime=60;
        cross.customers[2].dueDate=20;
        auto crossData=std::make_shared<const StageData>(cross);DVRP_PricingController crossPricing(crossData,{});
        RouteOpt::Cuts::LmSrcSpec lm{{3,5,8},{3,5,8}};
        if(arcMemory){lm.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;lm.memory.clear();lm.arcMemory={{3,5},{3,8},{5,8}};}
        RouteOpt::Cuts::CutId next=1;auto cuts=appendLmSrcCuts(crossData,{},std::vector<RouteOpt::Cuts::LmSrcSpec>{lm},next);
        crossPricing.bindCuts(cuts);auto dual=simpleDuals(cross);dual.cuts=cuts;dual.stamp.cutRevision=cuts->revision;
        dual.customers[3]=dual.customers[5]=20;dual.customers[8]=-50;dual.cutDuals[cuts->definitions.front().id]=-3;
        PricingOptions options=o;options.meetingFraction=.5;options.shareBackwardLabels=true;
        for(bool enabled:{false,true}) {
            options.bidirectionalBucketBounds=enabled;auto r=crossPricing.price(dual,options);
            verify(r,universe(cross,{},nullptr),dual);
            for(const auto& start:r.starts)check(start.bestRoute&&start.bestRoute->route.customerSequence==std::vector<int>{3,5},"forced carry minimum route changed");
            check(r.statistics.feasibleJoins>0,"forced carry was never joined");
        }
    }
    // Reuse the same controller after dual, context, phase and memory changes;
    // only graph topology may persist, never an old backward cost bound.
    p.bindContext({});p.bindNg({});p.bindCuts({});d=simpleDuals(s);o.shareBackwardLabels=true;
    o.meetingFraction=.5;o.bidirectionalBucketBounds=true;
    for(double seconds:{0.,1e-15}) {
        o.timeLimitSeconds=seconds;const auto r=p.price(d,o);
        check(r.status==PricingStatus::TimeLimit&&r.starts.empty()&&r.candidates.empty(),"interrupted bucket-bound call leaked proof");
    }
    o.timeLimitSeconds=60;o.maxLabels=1;auto stopped=p.price(d,o);
    check(stopped.status==PricingStatus::ResourceLimit&&stopped.starts.empty()&&stopped.candidates.empty(),"label-limited bucket-bound call leaked proof");
    o.maxLabels=200000;paired(s,universe(s,{},nullptr),true);
    // The option is inapplicable to plain, forward and heuristic pricing.
    for(auto backend:backends)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}) {
        o.backend=backend;o.direction=direction;
        if(backend==PricingBackend::BucketGraph&&direction==PricingDirection::Bidirectional)continue;
        const auto r=p.price(d,o);verify(r,universe(s,{},nullptr),d);
        check(!r.statistics.backwardIndexReuses&&!r.statistics.joinBucketBoundChecks,"inapplicable path used bucket bounds");
    }
    o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;o.level=PricingLevel::Heavy;
    const auto heuristic=p.price(d,o);
    check(heuristic.direction==PricingDirection::Forward&&heuristic.starts.empty()&&!heuristic.statistics.backwardIndexReuses,"heuristic used exact bucket bounds");
    // Four arc projections, ng/non-ng, all SRC multiplier patterns, phase I/II,
    // differing zero capacities and both backends; RNG is restored for on/off.
    std::mt19937 rng(20261202);
    for(int trial=0;trial<8;++trial) {
        auto stage=randomStage(rng,trial);if(stage.customers.empty())stage.customers=sample().customers;
        auto copy=rng;exercise(stage,trial,copy,false,true,false);exercise(stage,trial,rng,false,true,true);
    }
    check(bucketChecks>0&&suffixSkips>0&&indexReuses>0,"bucket completion bounds never actually triggered");
    std::cout<<"bucketChecks="<<bucketChecks<<" bucketSkips="<<bucketSkips<<" suffixSkips="<<suffixSkips<<" indexReuses="<<indexReuses<<'\n';
}
void capacitySplit() {
    auto s=sample();s.originStart.remainingCapacity=10;
    s.customers={{3,{1,0},6,0,90,0},{5,{2,0},4,0,90,0},{8,{0,0},0,0,90,0}};
    s.externalStarts[0].remainingCapacity=6;s.externalStarts[0].startTime=10;
    s.externalStarts[1].remainingCapacity=4;s.externalStarts[1].startTime=80;
    auto evaluate=[&](const StageProblem& stage,bool withCuts) {
        auto data=std::make_shared<const StageData>(stage);DVRP_PricingController p(data,{});
        for(bool arcMemory:{false,true})for(bool relaxed:{false,true}) {
            auto ng=relaxed?makeNgState(data,1):nullptr;p.bindNg(ng);
            RouteOpt::Cuts::CutId next=1;std::shared_ptr<const CutState> cuts;
            if(withCuts) {
                cuts=appendRccCuts(data,{},allSets(stage),next);
                auto specs=lmSpecs(stage);
                if(arcMemory)for(auto& spec:specs){spec.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;spec.memory.clear();spec.arcMemory={{3,5},{3,8},{5,8}};}
                cuts=appendLmSrcCuts(data,cuts,specs,next);
            }
            p.bindCuts(cuts);BranchContext ctx{23,BranchStrategy::StartDirectedArc,{}};
            if(withCuts)ctx.decisions={ArcDecision{{0,C(3),C(5)},true},ArcDecision{{42,C(8),C(3)},false}};
            ctx=normalizeBranches(stage,ctx);p.bindContext(ctx);
            auto d=simpleDuals(stage);d.context=ctx;d.ng=ng;d.cuts=cuts;d.stamp={23,ng?ng->revision:0,cuts?cuts->revision:0};
            for(auto& [id,value]:d.customers)value=20;
            if(cuts)for(const auto& cut:cuts->definitions)d.cutDuals[cut.id]=-3;
            if(ng)for(const auto& rule:ngBranchRows(ctx))d.branches[rule]=-2;
            for(auto phase:{RmpPhase::Cost,RmpPhase::Feasibility}) {
                d.phase=phase;const Expected expected(universe(stage,ctx,ng),d);
                for(auto backend:backends)for(bool share:{false,true})for(bool bounds:{false,true})for(double fraction:{0.,.5,1.}) {
                    PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
                    o.balanceBidirectional=false;o.bucketCount=4;o.meetingFraction=fraction;
                    o.shareBackwardLabels=share;o.bidirectionalBucketBounds=bounds;o.maxNegativeRoutesPerStart=16;
                    for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity,BidirectionalSplitResource::Time}) {
                        o.splitResource=split;o.frontierJoins=false;
                        const auto r=p.price(d,o);verify(r,expected);
                        if(split==BidirectionalSplitResource::Capacity) {
                            o.frontierJoins=true;
                            verify(p.price(d,o),expected);
                        }
                        if(split==BidirectionalSplitResource::Time)
                            check(!r.statistics.capacitySplitStarts&&!r.statistics.capacityFrontierStops,"Time path was changed");
                        else {check(r.statistics.capacitySplitStarts==stage.externalStarts.size()+1,"capacity starts missing");
                            capacityStarts+=r.statistics.capacitySplitStarts;capacityStops+=r.statistics.capacityFrontierStops;}
                    }
                }
            }
        }
    };
    auto single=s;single.customers.resize(1);evaluate(single,false); // Demand 6 > Q/2 must remain feasible.
    evaluate(s,false);evaluate(s,true);
    // Zero load does not cross rho=0; finite elementary/ng memory still permits
    // all valid zero-demand routes. External capacity 0 must not erase them.
    for(auto& c:s.customers){c.demand=0;c.location={0,0};c.serviceTime=0;}
    for(auto& k:s.externalStarts)k.remainingCapacity=0;
    evaluate(s,true);
    // Asymmetric time windows force the cut residue to cross the join boundary.
    s=sample();s.customers[0].dueDate=20;s.customers[1].readyTime=60;
    evaluate(s,true);
    // Switching axes must reset the cached adaptive split. The topology is
    // still time-based and may be reused; numeric state is recomputed each call.
    DVRP_PricingController p(s);auto d=simpleDuals(s);const auto all=universe(s,{},nullptr);
    PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;
    o.bidirectionalBucketBounds=true;o.meetingFraction=.5;
    for(auto split:{BidirectionalSplitResource::Capacity,BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
        o.splitResource=split;auto r=p.price(d,o);verify(r,all,d);
        close(r.statistics.meetingPoint,split==BidirectionalSplitResource::Time?50.:1.5,"adaptive split leaked across resource axis");
    }
    for(double seconds:{0.,1e-15}) {
        o.timeLimitSeconds=seconds;const auto r=p.price(d,o);
        check(r.status==PricingStatus::TimeLimit&&r.starts.empty()&&r.candidates.empty(),"capacity timeout leaked proof");
    }
    o.timeLimitSeconds=60;o.maxLabels=1;auto limited=p.price(d,o);
    check(limited.status==PricingStatus::ResourceLimit&&limited.starts.empty()&&limited.candidates.empty(),"capacity label limit leaked proof");
    o.maxLabels=200000;verify(p.price(d,o),all,d);
    // An improvement-domain filter with no origin route forces a full-graph
    // retry. Switching Time -> Capacity must restore the old AXIS together
    // with the old adaptive fraction before that recursive retry.
    auto fallbackStage=sample();fallbackStage.customers={{3,{50,0},1,0,1,0},{5,{50,0},1,0,1,0}};
    fallbackStage.externalStarts={{42,StartKind::External,99,{50,0},0,2}};
    DVRP_PricingController retryEngine(fallbackStage),control(fallbackStage);
    auto fallbackDual=simpleDuals(fallbackStage);
    for(auto& [id,value]:fallbackDual.customers)value=-3;fallbackDual.externalStarts[42]=-4;
    const Expected fallbackExpected(universe(fallbackStage,{},nullptr),fallbackDual);
    PricingOptions retryOptions;retryOptions.backend=PricingBackend::BucketGraph;retryOptions.bucketCount=4;
    retryOptions.direction=PricingDirection::Bidirectional;retryOptions.bidirectionalBucketBounds=true;
    for(int warm=0;warm<2;++warm){verify(retryEngine.price(fallbackDual,retryOptions),fallbackExpected);verify(control.price(fallbackDual,retryOptions),fallbackExpected);}
    retryOptions.splitResource=BidirectionalSplitResource::Capacity;
    verify(control.price(fallbackDual,retryOptions),fallbackExpected);
    retryOptions.safeArcs.enabled=true;retryOptions.incumbentRouteCost=1000;
    const auto retried=retryEngine.price(fallbackDual,retryOptions);verify(retried,fallbackExpected);
    check(retried.statistics.safeArcFallbacks>0,"capacity full-graph fallback fixture did not fall back");
    retryOptions.safeArcs.enabled=false;
    const auto afterRetry=retryEngine.price(fallbackDual,retryOptions),afterControl=control.price(fallbackDual,retryOptions);
    verify(afterRetry,fallbackExpected);verify(afterControl,fallbackExpected);
    close(afterRetry.statistics.meetingPoint,afterControl.statistics.meetingPoint,"fallback misidentified the cached split axis");
    o.splitResource=static_cast<BidirectionalSplitResource>(99);auto bad=p.price(d,o);
    check(bad.status==PricingStatus::Error&&bad.starts.empty()&&bad.candidates.empty(),"invalid split resource accepted");
    // No unrequested resource restriction on heuristics or single-direction exact.
    o.splitResource=BidirectionalSplitResource::Capacity;o.direction=PricingDirection::Forward;
    auto forward=p.price(d,o);verify(forward,all,d);check(!forward.statistics.capacitySplitStarts&&!forward.statistics.capacityFrontierStops,"forward used capacity frontier");
    o.direction=PricingDirection::Bidirectional;o.level=PricingLevel::Heavy;auto heuristic=p.price(d,o);
    check(heuristic.direction==PricingDirection::Forward&&heuristic.starts.empty()&&!heuristic.statistics.capacitySplitStarts,"heuristic used capacity frontier");
    std::mt19937 rng(20261203);
    for(int trial=0;trial<8;++trial) {
        auto stage=randomStage(rng,trial);auto copy=rng;
        exercise(stage,trial,copy,false,true,true,BidirectionalSplitResource::Time);
        exercise(stage,trial,rng,false,true,true,BidirectionalSplitResource::Capacity);
    }
    check(capacityStarts>0&&capacityStops>0,"capacity frontier was not actually exercised");
    std::cout<<"capacityStarts="<<capacityStarts<<" capacityStoppedExtensions="<<capacityStops<<'\n';
}
}
int main(int argc,char** argv){try{check(argc>=2,"case required");std::string mode=argv[1];if(mode=="random-range"){check(argc==4,"random-range first last");random(std::stoi(argv[2]),std::stoi(argv[3]));}else{check(argc==2,"case required");if(mode=="fixtures")fixtures();else if(mode=="random")random();else if(mode=="sharing")sharing();else if(mode=="limits")limits();else if(mode=="boundaries")boundaries();else if(mode=="bucket_bounds")bucketBounds();else if(mode=="capacity_split")capacitySplit();else if(mode=="routeopt")routeoptFrontier();else throw std::runtime_error("unknown case");}std::cout<<mode<<" passed calls="<<calls<<" witnesses="<<witnesses<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
