// Independent allowed-route enumeration and segmented-floor cut oracle.
// No production backward propagation, join, or dominance is used by the oracle.
#include "../cuts/cut_test_support.hpp"
#include <iostream>
using namespace CutTest;
namespace {
std::size_t calls{},witnesses{};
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
void exercise(const StageProblem& s,int trial,std::mt19937& rng,bool thorough,bool execute=true) {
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
}
int main(int argc,char** argv){try{check(argc>=2,"case required");std::string mode=argv[1];if(mode=="random-range"){check(argc==4,"random-range first last");random(std::stoi(argv[2]),std::stoi(argv[3]));}else{check(argc==2,"case required");if(mode=="fixtures")fixtures();else if(mode=="random")random();else if(mode=="sharing")sharing();else if(mode=="limits")limits();else if(mode=="boundaries")boundaries();else throw std::runtime_error("unknown case");}std::cout<<mode<<" passed calls="<<calls<<" witnesses="<<witnesses<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
