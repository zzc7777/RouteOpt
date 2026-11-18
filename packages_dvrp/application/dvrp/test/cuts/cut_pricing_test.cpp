#include "cut_test_support.hpp"
#include "pricing_controller.hpp"
#include <iostream>
using namespace CutTest;
namespace {
std::size_t calls=0,witnesses=0;
void compare(const StageProblem& s,int trial,std::mt19937& rng) {
    auto data=std::make_shared<const StageData>(s);auto sets=allSets(s);
    RouteOpt::Cuts::CutId id=1;auto cuts=appendRccCuts(data,{},sets,id);
    const auto all=enumerateStage(s);
    for(auto strategy:strategies) {
        BranchContext ctx{7,strategy,{}};const auto choices=candidates(all,strategy);
        for(int j=0;j<trial%4 && !choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;ctx.decisions.push_back(a);}
        ctx=normalizeBranches(s,ctx);
        for(bool relaxed:{false,true}) {
            auto ng=relaxed?makeNgState(data,1+trial%2):nullptr;
            const auto routes=universe(s,ctx,ng);
            DVRP_PricingController engine(data,ctx);engine.bindNg(ng);engine.bindCuts(cuts);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
                RmpDuals d;d.stageId=s.stageId;d.modelRevision=trial;d.context=ctx;d.phase=phase;d.ng=ng;d.cuts=cuts;
                d.stamp={9,ng?ng->revision:0,cuts?cuts->revision:0};
                for(const auto& c:s.customers)d.customers[c.id]=double(int(rng()%121)-20)/3;
                for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(int(rng()%31)-10);
                if(ng)for(const auto& a:ngBranchRows(ctx))d.branches[a]=double(int(rng()%31)-15);
                if(cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=(rng()%3==0?-1e-10:-double(rng()%17));
                for(auto backend:backends) {
                    PricingOptions o;o.backend=backend;o.maxNegativeRoutesPerStart=16;
                    const auto r=engine.price(d,o);++calls;check(r.status==PricingStatus::Complete,r.message);
                    check(r.cuts==cuts && r.stamp==d.stamp,"pricing cut evidence identity");
                    for(const auto& k:r.starts) {
                        std::optional<double> best;
                        for(const auto& route:routes)if(route.route.startKey==k.startKey){const double value=costRc(route,d,sets);if(!best||value<*best)best=value;}
                        check(best.has_value()==k.hasFeasibleRoute,"feasibility mismatch");if(best)close(*best,*k.minimumReducedCost,"cut minimum reduced cost mismatch");
                    }
                    for(const auto& c:r.candidates) {
                        auto it=std::find_if(routes.begin(),routes.end(),[&](const auto& x){return x.route.startKey==c.route.startKey&&x.route.customerSequence==c.route.customerSequence;});
                        check(it!=routes.end(),"candidate outside independent route domain");close(it->cost,c.cost);close(costRc(*it,d,sets),c.reducedCost);++witnesses;
                    }
                    // Heuristic levels may miss columns, but cannot return a wrong RC or a proof.
                    if(trial<10)for(auto level:{PricingLevel::Light,PricingLevel::Heavy}) {
                        o.level=level;auto h=engine.price(d,o);check(h.starts.empty(),"heuristic cut proof");
                        check(h.status==PricingStatus::HeuristicFinished||h.status==PricingStatus::HeuristicLimit,h.message);
                        for(const auto& c:h.candidates) {
                            auto it=std::find_if(routes.begin(),routes.end(),[&](const auto& x){return x.route.startKey==c.route.startKey&&x.route.customerSequence==c.route.customerSequence;});
                            check(it!=routes.end(),"heuristic candidate outside universe");close(costRc(*it,d,sets),c.reducedCost);
                        }
                    }
                }
            }
        }
    }
}
void random() {std::mt19937 rng(20261118);for(int t=0;t<100;++t){auto s=randomStage(rng,t);try{compare(s,t,rng);}catch(const std::exception& e){save(s,t,e.what());throw;}}}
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
int main(int argc,char** argv){try{const std::string c=argc>1?argv[1]:"";if(c=="random")random();else if(c=="fixtures")fixtures();else if(c=="isolation")isolation();else throw std::runtime_error("unknown case");std::cout<<"PASS "<<c<<" exact_calls="<<calls<<" candidates="<<witnesses<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
