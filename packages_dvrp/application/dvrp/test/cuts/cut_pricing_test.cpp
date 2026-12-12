#include "cut_test_support.hpp"
#include "pricing_controller.hpp"
#include "pricing_internal.hpp"
#include <iostream>
using namespace CutTest;
namespace {
std::size_t calls=0,witnesses=0;
void compare(const StageProblem& s,int trial,std::mt19937& rng,int lm=0) {
    auto data=std::make_shared<const StageData>(s);auto sets=allSets(s);
    RouteOpt::Cuts::CutId id=1;auto cuts=appendRccCuts(data,{},sets,id);
    if(lm)cuts=appendLmSrcCuts(data,cuts,lm==2?rank1Specs(s,trial):lmSpecs(s,trial),id);
    const auto all=enumerateStage(s);
    for(auto strategy:strategies) {
        BranchContext ctx{7,strategy,{}};const auto choices=candidates(all,strategy);
        for(int j=0;j<trial%4 && !choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;ctx.decisions.push_back(a);}
        ctx=normalizeBranches(s,ctx);
        for(bool relaxed:{false,true}) {
            auto ng=relaxed?makeNgState(data,1+trial%2):nullptr;
            const auto routes=universe(s,ctx,ng);
            // The independent route domain and cut definitions are immutable for
            // these two phases/backends. Evaluate the independent segmented-floor
            // oracle once per route/cut, not four times with identical arguments.
            // This cache is test-local; it calls no production coefficient helper.
            std::vector<std::vector<int>> coefficients(routes.size());
            if(cuts)for(std::size_t j=0;j<routes.size();++j)for(const auto& c:cuts->definitions)
                coefficients[j].push_back(oracleCut(routes[j].route,*cuts,c));
            DVRP_PricingController engine(data,ctx);engine.bindNg(ng);engine.bindCuts(cuts);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
                RmpDuals d;d.stageId=s.stageId;d.modelRevision=trial;d.context=ctx;d.phase=phase;d.ng=ng;d.cuts=cuts;
                d.stamp={9,ng?ng->revision:0,cuts?cuts->revision:0};
                for(const auto& c:s.customers)d.customers[c.id]=double(int(rng()%121)-20)/3;
                for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(int(rng()%31)-10);
                if(ng)for(const auto& a:ngBranchRows(ctx))d.branches[a]=double(int(rng()%31)-15);
                if(cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=(rng()%3==0?-1e-10:-double(rng()%17));
                std::vector<double> expectedRc;std::map<int,double> bestByStart;
                for(std::size_t j=0;j<routes.size();++j){double value=NgOracle::rc(routes[j],d);
                    if(cuts)for(std::size_t i=0;i<cuts->definitions.size();++i)value-=coefficients[j][i]*d.cutDuals.at(cuts->definitions[i].id);
                    expectedRc.push_back(value);auto [it,inserted]=bestByStart.emplace(routes[j].route.startKey,value);
                    if(!inserted)it->second=std::min(it->second,value);
                    if(j<3)close(value,mixedRc(routes[j],d),"test oracle cache changed RC");}
                for(auto backend:backends) {
                    PricingOptions o;o.backend=backend;o.maxNegativeRoutesPerStart=16;
                    const auto r=engine.price(d,o);++calls;check(r.status==PricingStatus::Complete,r.message);
                    check(r.cuts==cuts && r.stamp==d.stamp,"pricing cut evidence identity");
                    for(const auto& k:r.starts) {
                        const auto best=bestByStart.find(k.startKey);
                        check((best!=bestByStart.end())==k.hasFeasibleRoute,"feasibility mismatch");if(best!=bestByStart.end())close(best->second,*k.minimumReducedCost,"cut minimum reduced cost mismatch");
                    }
                    for(const auto& c:r.candidates) {
                        auto it=std::find_if(routes.begin(),routes.end(),[&](const auto& x){return x.route.startKey==c.route.startKey&&x.route.customerSequence==c.route.customerSequence;});
                        check(it!=routes.end(),"candidate outside independent route domain");close(it->cost,c.cost);close(expectedRc.at(it-routes.begin()),c.reducedCost);++witnesses;
                    }
                    // Heuristic levels may miss columns, but cannot return a wrong RC or a proof.
                    if(trial<10)for(auto level:{PricingLevel::Light,PricingLevel::Heavy}) {
                        o.level=level;auto h=engine.price(d,o);check(h.starts.empty(),"heuristic cut proof");
                        check(h.status==PricingStatus::HeuristicFinished||h.status==PricingStatus::HeuristicLimit,h.message);
                        for(const auto& c:h.candidates) {
                            auto it=std::find_if(routes.begin(),routes.end(),[&](const auto& x){return x.route.startKey==c.route.startKey&&x.route.customerSequence==c.route.customerSequence;});
                            check(it!=routes.end(),"heuristic candidate outside universe");close(mixedRc(*it,d),c.reducedCost);
                        }
                    }
                }
            }
        }
    }
}
void random() {std::mt19937 rng(20261118);for(int t=0;t<100;++t){auto s=randomStage(rng,t);try{compare(s,t,rng);}catch(const std::exception& e){save(s,t,e.what());throw;}}}
void lmRandom() {std::mt19937 rng(20261120);for(int t=0;t<100;++t){auto s=randomStage(rng,t);try{compare(s,t,rng,true);}catch(const std::exception& e){save(s,t,e.what(),20261120);throw;}}}
void rank1Random() {std::mt19937 rng(20261126);for(int t=0;t<100;++t){auto s=randomStage(rng,t);
    while(s.customers.size()<5){int j=int(s.customers.size());s.customers.push_back({100+j*7,{double(j+1),double(j%3)},1,0,50,0});}
    try{compare(s,t,rng,2);}catch(const std::exception& e){save(s,t,e.what(),20261126);throw;}}
}
void lmFixtures() {
    std::mt19937 rng(20261120);auto s=sample();compare(s,0,rng,true);compare(fractional(),1,rng,true);
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;}compare(s,2,rng,true);
    s.customers.clear();compare(s,3,rng,true);s.externalStarts.clear();compare(s,4,rng,true);
}
void lmIsolation() {
    auto s=sample();auto data=std::make_shared<const StageData>(s);RouteOpt::Cuts::CutId next=1;
    auto first=appendLmSrcCuts(data,{},{{{3},{3}}},next);
    auto second=appendLmSrcCuts(data,first,{{{3},{3,5,8}}},next);
    check(first->definitions[0].id==second->definitions[0].id && first->definitions[0].memory.size()==1,"memory update changed identity/parent");
    auto ng=makeNgState(data,1);DVRP_PricingController p(data);p.bindNg(ng);
    RmpDuals d;d.stageId=s.stageId;d.phase=RmpPhase::Cost;d.ng=ng;
    for(const auto& c:s.customers)d.customers[c.id]=30;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=10;
    PricingOptions o;o.backend=PricingBackend::BucketGraph;
    for(auto cuts:{first,second,first,second}) {
        p.bindCuts(cuts);d.cuts=cuts;d.stamp={1,ng->revision,cuts->revision};
        for(double penalty:{0.,-1e-10,-100.})for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
            d.phase=phase;d.cutDuals={{cuts->definitions[0].id,penalty}};
            auto r=p.price(d,o);check(r.status==PricingStatus::Complete,r.message);
            for(const auto& k:r.starts){double best=1e100;for(const auto& route:universe(s,{},ng))if(route.route.startKey==k.startKey)best=std::min(best,mixedRc(route,d));close(*k.minimumReducedCost,best);}
            if(penalty==-100.)check(r.statistics.graphCacheHits>0,"cut update rebuilt base topology");
        }
    }
    p.bindCuts(first);check(p.price(d,o).status==PricingStatus::Error,"stale memory dual accepted");p.bindCuts(second);
    o.maxLabels=1;auto stop=p.price(d,o);check(stop.status==PricingStatus::ResourceLimit && stop.starts.empty() && stop.candidates.empty(),"lm limit proof leak");
    o.maxLabels=200000;check(p.price(d,o).status==PricingStatus::Complete,"lm reuse after failure");
    o.timeLimitSeconds=0;stop=p.price(d,o);check(stop.status==PricingStatus::TimeLimit && stop.starts.empty() && stop.candidates.empty(),"lm time proof leak");
    o.timeLimitSeconds=60;auto foreign=std::make_shared<const StageData>(s);bool rejected=false;
    try{DVRP_PricingController other(foreign);other.bindCuts(first);}catch(...){rejected=true;}check(rejected,"foreign lm state");
    p.bindCuts({});d.cuts.reset();d.cutDuals.clear();d.stamp.cutRevision=0;
    check(p.price(d,o).status==PricingStatus::Complete,"lm state survives unbind");
}
void preparedContributions() {
    using namespace PricingDetail;
    auto s=sample();auto data=std::make_shared<const StageData>(s);RouteOpt::Cuts::CutId id=1;
    auto cuts=appendRccCuts(data,{},allSets(s),id);
    auto starts=s.externalStarts;starts.push_back(s.originStart);
    for(auto strategy:strategies)for(int round=0;round<3;++round) {
        BranchContext ctx{17,strategy,{}};
        ctx.decisions.push_back(ArcDecision{projectArc(0,C(3),C(5),strategy),true});
        ctx=normalizeBranches(s,ctx);PreparedStage prepared(data,ctx);
        prepared.ng=makeNgState(data,1+round);prepared.cuts=round==1?nullptr:cuts;
        RmpDuals d;d.phase=round%2?RmpPhase::Cost:RmpPhase::Feasibility;d.context=ctx;
        for(const auto& c:s.customers)d.customers[c.id]=c.id+round*.125;
        for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=k.startKey-round;
        for(const auto& a:ngBranchRows(ctx))d.branches[a]=round?17.25:-2.5;
        if(prepared.cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=-double(c.id+round)/7;
        PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;
        RoundCosts costs(prepared,d,budget);
        for(const auto& start:starts) {
            Work w(prepared,start,d,budget,stats,nullptr,&costs);
            auto endpoint=[&](int i){return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
                i==data->n()+1?ArcEndpoint{ArcEndpointKind::Return,0}:C(s.customers[i-1].id);};
            for(int i=0;i<=data->n();++i)for(int j=1;j<=data->n()+1;++j) {
                double expectedBranch=0,expectedRcc=0;const auto from=endpoint(i),to=endpoint(j);
                // Explicit endpoint equality, not production projectArc/connection helpers.
                for(const auto& [a,value]:d.branches)if((a.startKey==-1||a.startKey==start.startKey) &&
                    ((a.from==from&&a.to==to)||(isUndirectedStrategy(strategy)&&a.from==to&&a.to==from)))expectedBranch+=value;
                if(prepared.cuts)for(const auto& c:cuts->definitions)if(
                    std::find(c.customers.begin(),c.customers.end(),i)!=c.customers.end() &&
                    std::find(c.customers.begin(),c.customers.end(),j)!=c.customers.end())expectedRcc+=d.cutDuals.at(c.id);
                check(w.branchDual(i,j)==expectedBranch,"prepared branch contribution/order");
                check(w.cutDual(i,j)==expectedRcc,"prepared RCC contribution/order");
            }
            for(int j=1;j<=data->n();++j)check(w.costs.customers[j]==d.customers.at(s.customers[j-1].id),"dense customer ID mapping");
        }
    }
}
void lmDominance() {
    using namespace PricingDetail;
    auto s=sample();auto data=std::make_shared<const StageData>(s);PreparedStage prepared(data,{});
    RouteOpt::Cuts::CutId next=1;prepared.cuts=appendLmSrcCuts(data,{},{{{3},{3,5}},{{5},{3,5,8}}},next);
    RmpDuals d;d.phase=RmpPhase::Cost;d.cutDuals={{1,-7},{2,-3}};
    for(const auto& c:s.customers)d.customers[c.id]=0;
    PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics st;Work w(prepared,s.originStart,d,budget,st);
    // Synthetic equal-resource labels: the old dominance would incorrectly discard b.
    w.workspace.lmStates={1,0,0,1};w.workspace.lmActive={0,1};
    Label a,b;a.vertex=b.vertex=1;b.lmState=2;b.lmBegin=1;a.lmCount=b.lmCount=1;a.rc=0;b.rc=6;
    check(!w.dominates(a,b),"missing lm compensation permits unsafe dominance");
    b.rc=7;check(w.dominates(a,b),"compensated exact dominance too strong");
    b.rc=-3;check(w.dominates(b,a),"sum compensation reverse");
    o.level=PricingLevel::Light;b.rc=6;check(w.dominates(a,b),"heuristic behavior unexpectedly exact");
}
void lmSuffixes() {
    using namespace PricingDetail;
    auto s=sample();s.customers.push_back({17,{0,0},0,0,90,0});
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;}
    auto data=std::make_shared<const StageData>(s);RouteOpt::Cuts::CutId id=1;
    auto cuts=appendLmSrcCuts(data,{},{{{3},{3,5}},{{3,8,17},{3,8,17}}},id);
    std::size_t compared=0,discarded=0;
    for(auto strategy:strategies)for(bool relaxed:{false,true})for(bool use:{false,true}) {
        BranchContext ctx=normalizeBranches(s,{1,strategy,{ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},use}}});
        PreparedStage prepared(data,ctx);prepared.cuts=cuts;prepared.ng=relaxed?makeNgState(data,1):nullptr;
        RmpDuals d;d.phase=RmpPhase::Cost;d.context=ctx;d.cuts=cuts;d.ng=prepared.ng;
        for(const auto& c:s.customers)d.customers[c.id]=c.id%7+1;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=5;
        d.cutDuals={{1,-7},{2,-3}};if(relaxed)for(const auto& a:ngBranchRows(ctx))d.branches[a]=11;
        const auto all=universe(s,ctx,prepared.ng);auto starts=s.externalStarts;starts.push_back(s.originStart);
        PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;
        for(const auto& start:starts) {
            Work work(prepared,start,d,budget,stats);
            for(std::size_t p=0;p<work.labels.size();++p)for(int j=1;j<=data->n();++j)
                if(auto child=work.extend(p,j))work.retain(*child);
            std::vector<std::vector<int>> prefix(work.labels.size());
            for(std::size_t p=1;p<work.labels.size();++p){prefix[p]=prefix[work.labels[p].predecessor];prefix[p].push_back(s.customers[work.labels[p].vertex-1].id);}
            std::map<std::vector<int>,double> costs;
            for(const auto& r:all)if(r.route.startKey==start.startKey)costs[r.route.customerSequence]=mixedRc(r,d);
            for(std::size_t a=0;a<work.labels.size();++a)for(std::size_t b=0;b<work.labels.size();++b) {
                if(a==b || !work.dominates(work.labels[a],work.labels[b]))continue;++discarded;
                for(const auto& [seq,rcB]:costs)if(seq.size()>=prefix[b].size() && std::equal(prefix[b].begin(),prefix[b].end(),seq.begin())) {
                    auto completed=prefix[a];completed.insert(completed.end(),seq.begin()+prefix[b].size(),seq.end());
                    const auto it=costs.find(completed);check(it!=costs.end(),"lm dominance lost independent feasible suffix");
                    check(it->second<=rcB+1e-8,"lm dominance lost cheaper completion");++compared;
                }
            }
        }
    }
    check(compared>1000 && discarded>1000,"lm suffix test did not exercise dominance");
    std::cout<<"dominated_pairs="<<discarded<<" independent_completions="<<compared<<'\n';
}
void fixtures() {
    std::mt19937 rng(20261118);auto s=sample();compare(s,0,rng);compare(fractional(),1,rng);
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;}compare(s,2,rng);
    s.customers.clear();compare(s,3,rng);s.externalStarts.clear();compare(s,4,rng);
}
void isolation() {
    auto s=sample();auto data=std::make_shared<const StageData>(s);RouteOpt::Cuts::CutId next=1;
    auto first=appendRccCuts(data,{},{{3,5}},next),second=appendRccCuts(data,first,{{3,5,8}},next);
    DVRP_PricingController p(data);p.bindCuts(first);
    RmpDuals d;d.stageId=s.stageId;d.phase=RmpPhase::Cost;d.cuts=first;d.stamp={10,0,first->revision};
    for(const auto& c:s.customers)d.customers[c.id]=20;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=3;
    d.cutDuals[first->definitions[0].id]=-5;
    PricingOptions o;o.backend=PricingBackend::BucketGraph;
    auto good=p.price(d,o);check(good.status==PricingStatus::Complete,good.message);
    p.bindCuts(second);check(p.price(d,o).status==PricingStatus::Error,"stale cut dual accepted");
    p.bindCuts(first);auto again=p.price(d,o);check(again.status==PricingStatus::Complete&&again.statistics.graphCacheHits>0,"graph not reusable across cut versions");
    for(std::size_t j=0;j<good.starts.size();++j)close(*good.starts[j].minimumReducedCost,*again.starts[j].minimumReducedCost);
    auto bad=d;bad.cutDuals.begin()->second=1e-15;check(p.price(bad,o).status==PricingStatus::Error,"tiny positive cut dual accepted");
    bad=d;bad.cutDuals.clear();check(p.price(bad,o).status==PricingStatus::Error,"missing cut dual accepted");
    o.timeLimitSeconds=0;auto stop=p.price(d,o);check(stop.status==PricingStatus::TimeLimit&&stop.starts.empty()&&stop.candidates.empty(),"time interruption proof leak");
    o.timeLimitSeconds=60;o.maxLabels=0;stop=p.price(d,o);check(stop.status==PricingStatus::ResourceLimit&&stop.starts.empty()&&stop.candidates.empty(),"label interruption proof leak");
    o.maxLabels=200000;o.maxGraphNodes=0;stop=p.price(d,o);check(stop.status==PricingStatus::ResourceLimit&&stop.starts.empty(),"cached graph budget not checked");
    o.maxGraphNodes=100000;check(p.price(d,o).status==PricingStatus::Complete,"failure poisoned reusable workspace");
    p.bindContext({1,BranchStrategy::RyanFoster,{}});bad=d;bad.context={1,BranchStrategy::RyanFoster,{}};check(p.price(bad,o).status==PricingStatus::Error,"RF cuts silently enabled");
    auto foreign=std::make_shared<const StageData>(s);DVRP_PricingController other(foreign);bool rejected=false;try{other.bindCuts(first);}catch(...){rejected=true;}check(rejected,"same numeric stage accepted foreign cuts");
    // Back to the baseline domain: no cut penalties or stale bucket cost bounds may remain.
    p.bindContext({});p.bindCuts({});d.cuts.reset();d.cutDuals.clear();d.stamp={};
    auto off=p.price(d,o);check(off.status==PricingStatus::Complete,off.message);const auto all=enumerateStage(s);
    for(const auto& k:off.starts){double best=1e100;for(const auto& r:all.routes())if(r.route.startKey==k.startKey)best=std::min(best,NgOracle::rc(r,d));close(*k.minimumReducedCost,best);}
}
}
int main(int argc,char** argv){try{const std::string c=argc>1?argv[1]:"";if(c=="prepared")preparedContributions();else if(c=="rank1_random")rank1Random();else if(c=="random")random();else if(c=="fixtures")fixtures();else if(c=="isolation")isolation();else if(c=="lm_random")lmRandom();else if(c=="lm_fixtures")lmFixtures();else if(c=="lm_isolation")lmIsolation();else if(c=="lm_dominance")lmDominance();else if(c=="lm_suffixes")lmSuffixes();else throw std::runtime_error("unknown case");std::cout<<"PASS "<<c<<" exact_calls="<<calls<<" candidates="<<witnesses<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
