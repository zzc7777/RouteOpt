// Resource-certified visit dominance: the answer comes from the existing
// independent bounded-walk/branch/segmented-cut oracle, never the certificate.
#include "../cuts/cut_test_support.hpp"
#include "pricing_internal.hpp"
#include <iostream>

using namespace CutTest;
namespace {
std::size_t calls{}, witnesses{}, forwardReverse{}, backwardReverse{};
struct Expected {
    std::map<int,double> minima;
    std::map<std::pair<int,std::vector<int>>,std::pair<double,double>> routes;
    Expected(const StageProblem& s,const BranchContext& context,
             const std::shared_ptr<const NgState>& ng,const RmpDuals& dual) {
        minima[0]=std::numeric_limits<double>::infinity();
        for(const auto& k:s.externalStarts)minima[k.startKey]=std::numeric_limits<double>::infinity();
        for(const auto& route:universe(s,context,ng)) {
            const auto rc=mixedRc(route,dual);
            minima.at(route.route.startKey)=std::min(minima.at(route.route.startKey),rc);
            check(routes.emplace(std::make_pair(route.route.startKey,route.route.customerSequence),
                                 std::make_pair(route.cost,rc)).second,"duplicate independent route");
        }
    }
};
void verify(const PricingResult& r,const Expected& e) {
    check(r.status==PricingStatus::Complete,r.message);++calls;
    check(r.starts.size()==e.minima.size(),"missing start result");std::set<int> seen;
    auto audit=[&](const PricedRoute& route) {
        const auto it=e.routes.find({route.route.startKey,route.route.customerSequence});
        check(it!=e.routes.end(),"candidate outside independent bounded universe");
        close(route.cost,it->second.first,"candidate physical cost");
        close(route.reducedCost,it->second.second,"candidate reduced cost");++witnesses;
    };
    for(const auto& k:r.starts) {
        check(seen.insert(k.startKey).second,"duplicate start result");
        const double expected=e.minima.at(k.startKey);
        check(k.hasFeasibleRoute==std::isfinite(expected),"feasible start differs");
        if(k.hasFeasibleRoute) {
            check(k.minimumReducedCost && k.bestRoute,"missing exact witness");
            close(*k.minimumReducedCost,expected,"minimum reduced cost differs");audit(*k.bestRoute);
        } else check(!k.minimumReducedCost&&!k.bestRoute,"infeasible start has evidence");
    }
    for(const auto& route:r.candidates)audit(route);
    forwardReverse+=r.statistics.forwardReverseVisitDominations;
    backwardReverse+=r.statistics.backwardReverseVisitDominations;
}
void inactive(const PricingResult& r) {
    check(!r.statistics.certifiedVisitStarts&&!r.statistics.certifiedVisitBackwardGroups&&
          !r.statistics.visitComparisonsSkipped&&!r.statistics.forwardReverseVisitDominations&&
          !r.statistics.backwardReverseVisitDominations,"disabled/non-ng/non-exact path used visit certificate");
}
RmpDuals duals(const StageProblem& s,const BranchContext& ctx={},
              const std::shared_ptr<const NgState>& ng={},const std::shared_ptr<const CutState>& cuts={}) {
    RmpDuals d;d.stageId=s.stageId;d.context=ctx;d.phase=RmpPhase::Cost;d.ng=ng;d.cuts=cuts;
    d.stamp={41,ng?ng->revision:0,cuts?cuts->revision:0};
    for(const auto& c:s.customers)d.customers[c.id]=1;
    for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=2;
    if(ng)for(const auto& arc:ngBranchRows(ctx))d.branches[arc]=-1.25;
    if(cuts)for(const auto& cut:cuts->definitions)d.cutDuals[cut.id]=-1.75;
    return d;
}
StageProblem resourceStage(bool timeOnly=false) {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=timeOnly?100:4;
    s.returnDepot.deadline=timeOnly?4:100;
    s.customers={{3,{0,0},timeOnly?0.:1.,0,s.returnDepot.deadline,timeOnly?1.:0.},
                 {5,{0,0},timeOnly?0.:1.,0,s.returnDepot.deadline,timeOnly?1.:0.},
                 {8,{timeOnly?1.:0.,0},timeOnly?0.:3.,0,s.returnDepot.deadline,timeOnly?1.:0.},
                 {13,{0,0},timeOnly?0.:1.,0,s.returnDepot.deadline,timeOnly?1.:0.}};
    return s;
}
PricingResult paired(DVRP_PricingController& p,const RmpDuals& d,PricingOptions o,const Expected& e) {
    o.resourceCertifiedVisitDominance=false;const auto off=p.price(d,o);verify(off,e);inactive(off);
    o.resourceCertifiedVisitDominance=true;const auto on=p.price(d,o);verify(on,e);
    if(!d.ng)inactive(on);
    if(o.backend==PricingBackend::PlainLabeling)
        check(!on.statistics.graphBuilds&&!on.statistics.graphCacheHits,"plain pricing built a graph");
    return on;
}
void activation() {
    for(bool timeOnly:{false,true}) {
        const auto s=resourceStage(timeOnly);auto data=std::make_shared<const StageData>(s);
        auto ng=makeNgState(data,1);DVRP_PricingController p(data);p.bindNg(ng);auto d=duals(s,{},ng);
        // Keep B=[8,13] better than every one/two-small-customer prefix,
        // but worse than A=[3,5,13]; otherwise B could vanish before A exists.
        d.customers[8]=timeOnly?3.5:1.5;
        const Expected e(s,{},ng,d);std::size_t f=0,b=0;
        for(auto backend:backends) {
            PricingOptions o;o.backend=backend;o.bucketCount=4;o.maxNegativeRoutesPerStart=16;o.balanceBidirectional=false;
            auto r=paired(p,d,o,e);check(r.statistics.certifiedVisitStarts==1,"positive origin not certified");
            check(!r.statistics.certifiedVisitBackwardGroups,"forward certified a backward group");f+=r.statistics.forwardReverseVisitDominations;
            o.direction=PricingDirection::Bidirectional;o.bidirectionalBucketBounds=true;
            for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity})for(double fraction:{0.,.5,1.}) {
                o.splitResource=split;o.meetingFraction=fraction;r=paired(p,d,o,e);
                check(r.statistics.certifiedVisitBackwardGroups==1,"positive backward group not certified");
                f+=r.statistics.forwardReverseVisitDominations;b+=r.statistics.backwardReverseVisitDominations;
            }
        }
        check(f>0&&b>0,"certificate did not produce actual reverse-visit dominance in both directions");
        std::cout<<(timeOnly?"time":"capacity")<<" reverse-forward="<<f<<" reverse-backward="<<b<<'\n';
    }
}
void numeric() {
    auto base=resourceStage();base.customers.resize(3);base.originStart.remainingCapacity=100;
    for(auto& c:base.customers){c.demand=0;c.serviceTime=0;c.location={0,0};}
    auto checkStage=[&](StageProblem s,bool expectedCertificate) {
        auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);
        DVRP_PricingController p(data);p.bindNg(ng);const auto d=duals(s,{},ng);const Expected e(s,{},ng,d);
        for(auto backend:backends)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}) {
            PricingOptions o;o.backend=backend;o.direction=direction;o.balanceBidirectional=false;o.bucketCount=4;
            const auto r=paired(p,d,o,e);
            check(r.statistics.certifiedVisitStarts==std::size_t(expectedCertificate),"numeric origin certificate");
            if(direction==PricingDirection::Bidirectional)
                check(r.statistics.certifiedVisitBackwardGroups==std::size_t(expectedCertificate),"numeric group certificate");
        }
    };
    // With free resource cycles [3,5,3] cannot replace [3] for every bounded suffix.
    checkStage(base,false);
    auto s=base;for(auto& c:s.customers)c.demand=1;
    s.originStart.remainingCapacity=4;checkStage(s,false); // Four visits really fit.
    s.originStart.remainingCapacity=3;checkStage(s,true);
    s=base;for(auto& c:s.customers)c.serviceTime=1;
    for(double h:{4.-1e-6,std::nextafter(4.-1e-6,std::numeric_limits<double>::infinity())}) {
        s.returnDepot.deadline=h;checkStage(s,false); // Equality is allowed by original tolerance.
    }
    s.returnDepot.deadline=3.99;checkStage(s,true);
    // Exact arithmetic would bound the count, but double additions swallow .25.
    s=base;s.currentTime=std::ldexp(1.,53);s.originStart.startTime=s.currentTime;s.returnDepot.deadline=s.currentTime;
    for(auto& c:s.customers){c.readyTime=s.currentTime;c.dueDate=s.currentTime;c.serviceTime=.25;}
    check(s.currentTime+.25==s.currentTime,"large-time fixture is not rounded as intended");checkStage(s,false);
    // The forward n+1 interval separates, but the reverse endpoint interval
    // touches: require the extra (prefix=0,suffix=n+1) check, not reassociation.
    s=base;s.customers.resize(1);s.currentTime=.0009765625;s.originStart.startTime=s.currentTime;
    s.returnDepot.deadline=.0035146249999999982;s.customers[0].serviceTime=.00126953125;
    checkStage(s,false);
    // The same numeric stage ID may refer to a different actual stage next time.
    checkStage(base,false);s=base;for(auto& c:s.customers)c.demand=1;s.originStart.remainingCapacity=3;checkStage(s,true);
    s=base;s.customers.clear();checkStage(s,false);
    // Certificate overflow is a conservative rejection, not permission to omit visits.
    // This targets the certificate only; independent route expectations above never use it.
    s=base;s.returnDepot.deadline=std::numeric_limits<double>::max();
    for(auto& c:s.customers){c.dueDate=s.returnDepot.deadline;c.serviceTime=s.returnDepot.deadline;}
    PricingDetail::PreparedStage prepared(s);prepared.ng=makeNgState(prepared.shared,1);
    PricingOptions o;o.resourceCertifiedVisitDominance=true;
    PricingDetail::Budget budget{PricingDetail::Clock::now(),o};
    check(!PricingDetail::resourceCertifiesVisitLimit(prepared,100,0,budget),"nonfinite certificate intermediates accepted");
}
void sharing() {
    auto s=resourceStage(true);s.originStart.remainingCapacity=20;s.returnDepot.deadline=104;
    for(auto& c:s.customers){c.location={0,0};c.demand=1;c.dueDate=104;}
    s.externalStarts={{3,StartKind::External,99,{0,0},100,4},{42,StartKind::External,98,{0,0},0,20}};
    // Isolate origin: otherwise origin always comes first and can mask a bug
    // that uses the representative rather than whole external-group resources.
    BranchContext ctx{1,BranchStrategy::StartDirectedArc,{ArcDecision{{0,S,C(3)},false}}};
    for(bool reversed:{false,true}) {
        if(reversed)std::reverse(s.externalStarts.begin(),s.externalStarts.end());
        auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);
        const auto context=normalizeBranches(s,ctx);DVRP_PricingController p(data,context);p.bindNg(ng);
        auto d=duals(s,context,ng);const Expected e(s,context,ng,d);
        for(auto backend:backends)for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
            PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;o.balanceBidirectional=false;
            o.meetingFraction=.5;o.splitResource=split;o.bucketCount=5;
            o.shareBackwardLabels=true;auto r=paired(p,d,o,e);
            check(r.statistics.backwardGroups==2,"origin/external compatibility groups not isolated");
            check(r.statistics.certifiedVisitStarts==1,"late/small origin-specific certificate missing");
            check(!r.statistics.certifiedVisitBackwardGroups,"shared group used representative resources");
            o.shareBackwardLabels=false;r=paired(p,d,o,e);
            check(r.statistics.backwardGroups==3&&r.statistics.certifiedVisitBackwardGroups==1,"private group certificate differs");
        }
    }
}
void contexts() {
    auto s=resourceStage();s.externalStarts={{3,StartKind::External,99,{0,0},1,3},{42,StartKind::External,98,{0,0},2,2}};
    auto data=std::make_shared<const StageData>(s);
    for(auto strategy:strategies)for(bool relaxed:{false,true})for(bool arcMemory:{false,true}) {
        const int key=aggregate(strategy)?-1:3,other=aggregate(strategy)?-1:42;
        BranchContext ctx{4,strategy,{ArcDecision{{key,C(3),C(5)},true},ArcDecision{{other,C(5),C(8)},false}}};
        ctx=normalizeBranches(s,ctx);auto ng=relaxed?makeNgState(data,1):nullptr;
        RouteOpt::Cuts::CutId next=1;auto cuts=appendRccCuts(data,{},{{3,5,13}},next);
        RouteOpt::Cuts::LmSrcSpec spec{{3,5,13},{3,5,8,13}};
        if(arcMemory){spec.memoryMode=RouteOpt::Cuts::LmMemoryMode::Arc;spec.memory.clear();spec.arcMemory={{3,5},{3,13},{5,13}};}
        cuts=appendLmSrcCuts(data,cuts,{spec},next);
        DVRP_PricingController p(data,ctx);p.bindNg(ng);p.bindCuts(cuts);auto d=duals(s,ctx,ng,cuts);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
            d.phase=phase;const Expected e(s,ctx,ng,d);
            for(auto backend:backends)for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})
                for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
                    PricingOptions o;o.backend=backend;o.direction=direction;o.splitResource=split;o.balanceBidirectional=false;
                    o.bucketCount=4;o.maxNegativeRoutesPerStart=16;o.bidirectionalBucketBounds=true;paired(p,d,o,e);
                }
        }
    }
    // No negative route is not the same as no feasible route: preserve positive minima.
    auto ng=makeNgState(data,1);DVRP_PricingController p(data);p.bindNg(ng);auto d=duals(s,{},ng);
    for(auto& [id,value]:d.customers)value=-2;for(auto& [key,value]:d.externalStarts)value=-3;
    const Expected e(s,{},ng,d);for(const auto& [key,value]:e.minima)check(value>0,"positive minimum fixture");
    for(auto backend:backends){PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
        o.balanceBidirectional=false;paired(p,d,o,e);}
}
void randomCases() {
    std::mt19937 rng(20261204);
    for(int trial=0;trial<20;++trial) {
        auto s=randomStage(rng,trial);
        if(trial%2==0){s.originStart.remainingCapacity=std::max(1.,double(s.customers.size()));
            for(auto& c:s.customers)c.demand=1;
            for(auto& k:s.externalStarts)k.remainingCapacity=std::min(k.remainingCapacity,s.originStart.remainingCapacity);}
        auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);
        BranchContext ctx{std::size_t(trial),strategies[trial%4],{}};
        const auto choices=candidates(enumerateStage(s),ctx.strategy);
        if(!choices.empty()){auto decision=choices[rng()%choices.size()];decision.use=trial%3==0;ctx.decisions.push_back(decision);}
        ctx=normalizeBranches(s,ctx);DVRP_PricingController p(data,ctx);p.bindNg(ng);auto d=duals(s,ctx,ng);
        for(auto& [id,value]:d.customers)value=double(int(rng()%41)-10)/3;
        d.phase=trial%2?RmpPhase::Cost:RmpPhase::Feasibility;const Expected e(s,ctx,ng,d);
        try{for(auto backend:backends)for(bool share:{false,true})for(auto split:{BidirectionalSplitResource::Time,BidirectionalSplitResource::Capacity}) {
            PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;o.shareBackwardLabels=share;
            o.splitResource=split;o.balanceBidirectional=false;o.meetingFraction=double(trial%5)/4;
            o.bucketCount=1+trial%5;o.bidirectionalBucketBounds=trial%2;paired(p,d,o,e);
        }}catch(const std::exception& error){save(s,trial,error.what(),20261204);throw;}
    }
}
void limits() {
    const auto s=resourceStage();auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);
    DVRP_PricingController p(data);p.bindNg(ng);auto d=duals(s,{},ng);const Expected e(s,{},ng,d);
    PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;
    o.resourceCertifiedVisitDominance=true;o.balanceBidirectional=false;
    verify(p.price(d,o),e);
    auto stopped=[&](PricingStatus status){const auto r=p.price(d,o);check(r.status==status,r.message);
        check(r.starts.empty()&&r.candidates.empty(),"interrupted certificate leaked proof/candidates");};
    o.timeLimitSeconds=0;stopped(PricingStatus::TimeLimit);o.timeLimitSeconds=60;verify(p.price(d,o),e);
    o.maxLabels=1;stopped(PricingStatus::ResourceLimit);o.maxLabels=200000;verify(p.price(d,o),e);
    o.maxGraphNodes=1;stopped(PricingStatus::ResourceLimit);o.maxGraphNodes=100000;verify(p.price(d,o),e);
    for(bool enabled:{false,true,false,true}){o.resourceCertifiedVisitDominance=enabled;auto r=p.price(d,o);verify(r,e);if(!enabled)inactive(r);}
    for(auto level:{PricingLevel::Light,PricingLevel::Heavy}) {
        o.level=level;const auto r=p.price(d,o);inactive(r);
        check(r.direction==PricingDirection::Forward&&r.starts.empty(),"heuristic published exact certificate");
    }
    o.level=PricingLevel::Exact;p.bindNg(nullptr);d=duals(s);const Expected elementary(s,{},nullptr,d);
    const auto noNg=p.price(d,o);verify(noNg,elementary);inactive(noNg);
    p.bindNg(ng);d=duals(s,{},ng);verify(p.price(d,o),e);
}
}
int main(int argc,char** argv) {
    try {check(argc==2,"case required");const std::string mode=argv[1];
        if(mode=="activation")activation();else if(mode=="numeric")numeric();else if(mode=="sharing")sharing();
        else if(mode=="contexts")contexts();else if(mode=="random")randomCases();else if(mode=="limits")limits();
        else throw std::runtime_error("unknown case");
        std::cout<<mode<<" passed calls="<<calls<<" witnesses="<<witnesses
                 <<" reverse-forward="<<forwardReverse<<" reverse-backward="<<backwardReverse<<'\n';return 0;
    } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
