// A04 independent tests: enumeration/segmented-floor oracles do not call the
// production feasibility, branch compilation, dominance, or rescore helpers.
#include "../cuts/cut_test_support.hpp"
#include "node_cg_internal.hpp"
#include "simulation_controller.hpp"
#include <iostream>
#include <limits>
#include <sstream>

using namespace CutTest;
namespace CG=RouteOpt::Application::DVRP::NodeCgDetail;
namespace RouteOpt::Application::DVRP::RootCgDetail {
RootCgBound computeBound(const StageProblem&,const RmpLpResult&,const PricingResult&);
}
namespace {
template<class F> void rejects(F&& f,const char* why){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,why);}
bool sameRoute(const StageRoute& a,const StageRoute& b){return a.startKey==b.startKey && a.customerSequence==b.customerSequence;}
void sameValues(const RmpDuals& a,const RmpDuals& b){
    check(a.customers==b.customers && a.externalStarts==b.externalStarts && a.branches==b.branches && a.cutDuals==b.cutDuals,"dual maps changed");
}
void sameIdentity(const RmpDuals& a,const RmpDuals& b){
    check(a.stageId==b.stageId && a.modelRevision==b.modelRevision && a.phase==b.phase && a.context==b.context && a.stamp==b.stamp && a.ng==b.ng && a.cuts==b.cuts,"search dual did not retain current identity");
}
template<class Map> void checkBlend(const Map& actual,const Map& old,const Map& raw,double weight){
    check(actual.size()==raw.size(),"blended map shape");
    for(const auto& [key,value]:raw)close(actual.at(key),weight*old.at(key)+(1-weight)*value,"dual blend/key mismatch");
}
void blended(const RmpDuals& actual,const RmpDuals& center,const RmpDuals& raw,double weight){
    check(actual.heuristicOnly,"smoothed dual lacks heuristic-only marker");sameIdentity(actual,raw);
    checkBlend(actual.customers,center.customers,raw.customers,weight);checkBlend(actual.externalStarts,center.externalStarts,raw.externalStarts,weight);
    checkBlend(actual.branches,center.branches,raw.branches,weight);checkBlend(actual.cutDuals,center.cutDuals,raw.cutDuals,weight);
    for(const auto& [id,value]:actual.cutDuals)check(value<=0,"convex blend broke cut dual sign");
}
RmpDuals synthetic(const StageProblem& s){
    RmpDuals d;d.stageId=s.stageId;d.modelRevision=1;d.phase=RmpPhase::Cost;d.stamp.modelGeneration=7;
    for(const auto& c:s.customers)d.customers[c.id]=2+c.id;
    for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(k.startKey)-5;
    return d;
}
RmpDuals shifted(RmpDuals d){
    ++d.modelRevision;for(auto& [id,value]:d.customers)value+=10;for(auto& [id,value]:d.externalStarts)value-=4;
    for(auto& [key,value]:d.branches)value+=6;for(auto& [id,value]:d.cutDuals)value-=10;return d;
}
void state(){
    auto s=sample();auto data=std::make_shared<const StageData>(s);auto d=synthetic(s);
    d.context=normalizeBranches(s,{3,BranchStrategy::StartDirectedArc,{ArcDecision{{3,C(3),C(5)},true}}});
    d.ng=makeNgState(data,1);RouteOpt::Cuts::CutId next=1;d.cuts=appendRccCuts(data,{},{{3,5,8}},next);
    d.cuts=appendLmSrcCuts(data,d.cuts,{{{3,5,8},{3,5,8}}},next);d.stamp={7,d.ng->revision,d.cuts->revision};
    for(const auto& arc:ngBranchRows(d.context))d.branches[arc]=2;
    for(const auto& c:d.cuts->definitions)d.cutDuals[c.id]=-double(c.id);
    DualStabilizationOptions o;o.enabled=true;CG::DualStabilizer manager;
    auto first=manager.prepare(d,PricingLevel::Light,o);check(!first.heuristicOnly,"first call should seed center and use raw dual");sameValues(first,d);
    auto raw=shifted(d);auto search=manager.prepare(raw,PricingLevel::Light,o);blended(search,d,raw,o.centerWeight);
    check(!manager.observe(raw,search,2),"productive smoothing requested a raw retry");
    auto later=shifted(raw);auto nextSearch=manager.prepare(later,PricingLevel::Heavy,o);blended(nextSearch,search,later,o.centerWeight);
    check(manager.observe(later,nextSearch,0),"failed smoothed attempt did not request raw retry");
    auto retry=manager.prepare(later,PricingLevel::Heavy,o);check(!retry.heuristicOnly,"retry still smoothed");sameValues(retry,later);
    check(!manager.observe(later,retry,0),"raw zero progress loops forever");
    auto refreshed=manager.prepare(shifted(later),PricingLevel::Heavy,o);blended(refreshed,later,shifted(later),o.centerWeight);
    manager.reset();sameValues(manager.prepare(d,PricingLevel::Light,o),d);
    for(int i=0;i<8;++i){auto r=shifted(d);r.modelRevision=10+i;auto p=manager.prepare(r,PricingLevel::Light,o);check(p.heuristicOnly,"periodic raw refresh happened too early");manager.observe(r,p,1);}
    auto periodic=manager.prepare(raw,PricingLevel::Light,o);check(!periodic.heuristicOnly,"eight smoothed rounds not followed by raw refresh");sameValues(periodic,raw);
    // New domain objects with identical numeric IDs must not carry a center.
    for(int change=0;change<8;++change){
        CG::DualStabilizer isolated;isolated.prepare(d,PricingLevel::Light,o);auto r=raw;auto options=o;auto level=PricingLevel::Light;
        if(change==0)++r.context.nodeId;
        if(change==1)++r.stamp.modelGeneration;
        if(change==2){r.ng=makeNgState(data,2);r.stamp.ngRevision=r.ng->revision;}
        if(change==3){r.cuts=std::make_shared<const CutState>(*d.cuts);r.stamp.cutRevision=r.cuts->revision;}
        if(change==4)r.phase=RmpPhase::Feasibility;
        if(change==5)level=PricingLevel::Exact;
        if(change==6)options.enabled=false;
        if(change==7)++r.stageId;
        auto answer=isolated.prepare(r,level,options);check(!answer.heuristicOnly,"domain/Phase/Exact/disabled state reused center");sameValues(answer,r);
        // Returning to the original domain after a reset must also start raw.
        auto back=isolated.prepare(d,PricingLevel::Light,o);check(!back.heuristicOnly,"reset revived stale original center");
    }
    for(double weight:{-0.1,1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
        auto invalid=o;invalid.centerWeight=weight;rejects([&]{CG::DualStabilizer x;x.prepare(d,PricingLevel::Light,invalid);},"invalid smoothing weight accepted");
    }
    auto invalid=o;invalid.maxConsecutiveRounds=0;rejects([&]{CG::DualStabilizer x;x.prepare(d,PricingLevel::Light,invalid);},"zero refresh period accepted");
    auto zero=o;zero.centerWeight=0;CG::DualStabilizer z;z.prepare(d,PricingLevel::Light,zero);sameValues(z.prepare(raw,PricingLevel::Light,zero),raw);
    std::cout<<"state maps=4 refresh=8 domain/reset cases=8\n";
}
struct Fixture {
    StageProblem s;std::unique_ptr<DVRP_RmpController> rmp;RmpLpResult lp;
    explicit Fixture(double capacity){s=fractional();s.originStart.remainingCapacity=capacity;
        rmp=std::make_unique<DVRP_RmpController>(s);rmp->addInitialRoutes();lp=rmp->solveLp();
        check(lp.phase==RmpPhase::Feasibility && lp.artificialSum && *lp.artificialSum==0,"fixture startup");
        rmp->enterCostPhase();lp=rmp->solveLp();check(lp.status==RmpLpStatus::OptimalRmp && lp.duals,"fixture LP");}
};
void fullRowRescoring(PricingBackend backend){
    const auto s=sample();StageSolveSession session(s);
    const auto context=normalizeBranches(s,{31,BranchStrategy::StartDirectedArc,{ArcDecision{{3,C(3),C(5)},true}}});
    auto ng=makeNgState(session.data(),1);auto cuts=session.withRccCuts({{3,5,8}});
    cuts=session.withLmSrcCuts({{{3,5,8},{3,5,8}}},cuts);
    RmpOptions ro;ro.ng=ng;ro.cuts=cuts;auto model=session.makeRmp(context,ro);
    // This is a real, independently enumerated ng-route LP with customer,
    // external, positive-arc and RCC/lm rows, not a hand-fabricated LP result.
    const auto all=universe(s,context,ng);std::vector<StageRoute> routes;
    for(const auto& r:all)routes.push_back(r.route);model->addRoutes(routes);
    auto lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp && lp.artificialSum && *lp.artificialSum<1e-8,"four-row actual LP infeasible");
    model->enterCostPhase();lp=model->solveLp();check(lp.status==RmpLpStatus::OptimalRmp && lp.duals,"four-row actual cost LP failed");
    const auto raw=*lp.duals;auto center=raw;
    for(auto& [key,y]:center.customers)y+=2000;
    for(auto& [key,y]:center.externalStarts)y+=642;
    for(auto& [key,y]:center.branches)y+=246;
    for(auto& [key,y]:center.cutDuals)y-=14;
    CG::DualStabilizer manager;DualStabilizationOptions o;o.enabled=true;manager.prepare(center,PricingLevel::Heavy,o);
    const auto search=manager.prepare(raw,PricingLevel::Heavy,o);
    DVRP_PricingController engine(session.data(),context);engine.bindNg(ng);engine.bindCuts(cuts);
    PricingOptions p;p.backend=backend;p.level=PricingLevel::Heavy;p.maxNegativeRoutesPerStart=16;p.heuristicTimeLimitSeconds=30;
    const auto proposal=engine.price(search,p);check(proposal.status==PricingStatus::HeuristicFinished && !proposal.candidates.empty(),proposal.message);
    const auto accepted=CG::validatedSearchCandidates(s,lp,search,proposal,backend);
    bool externalContribution=false,branchContribution=false,rccContribution=false,lmContribution=false;
    std::size_t independentlyAccepted=0;
    for(const auto& c:proposal.candidates){
        auto found=std::find_if(all.begin(),all.end(),[&](const auto& r){return sameRoute(r.route,c.route);});check(found!=all.end(),"four-row proposal outside independent ng universe");
        close(c.reducedCost,mixedRc(*found,search),"search rc omits/repeats an actual row contribution");
        const double expected=mixedRc(*found,raw);const bool keep=expected<-1e-5;
        auto kept=std::find_if(accepted.begin(),accepted.end(),[&](const auto& r){return sameRoute(r.route,c.route);});
        check((kept!=accepted.end())==keep,"raw rc independent filter mismatch in four-row model");
        if(keep){++independentlyAccepted;close(kept->reducedCost,expected,"raw rc independent value mismatch");}
        if(c.route.startKey)externalContribution|=std::abs(search.externalStarts.at(c.route.startKey))>1e-8;
        for(const auto& [arc,y]:search.branches)branchContribution|=coefficient(c.route,{arc,true},context.strategy)!=0 && std::abs(y)>1e-8;
        for(const auto& cut:cuts->definitions)if(oracleCut(c.route,*cuts,cut)!=0 && std::abs(search.cutDuals.at(cut.id))>1e-8){
            if(cut.family==RouteOpt::Cuts::CutFamily::Rcc)rccContribution=true;else lmContribution=true;}
    }
    check(independentlyAccepted==accepted.size(),"accepted unknown route");
    check(externalContribution && branchContribution && rccContribution && lmContribution,"four-row test had a vacuous dual contribution");
    std::cout<<"four-row independent rc backend="<<int(backend)<<" checked="<<proposal.candidates.size()<<" raw accepted="<<accepted.size()<<'\n';
}
void rescoring(){
    std::size_t filtered=0;
    for(auto backend:backends){
        Fixture f(1);const auto raw=*f.lp.duals;auto center=raw;for(auto& [id,y]:center.customers)y+=20;
        DualStabilizationOptions options;options.enabled=true;CG::DualStabilizer manager;manager.prepare(center,PricingLevel::Light,options);
        const auto search=manager.prepare(raw,PricingLevel::Light,options);DVRP_PricingController pricing(f.s);
        PricingOptions p;p.backend=backend;p.level=PricingLevel::Heavy;p.maxNegativeRoutesPerStart=16;p.heuristicTimeLimitSeconds=30;
        const auto proposal=pricing.price(search,p);check(proposal.heuristicOnly && !proposal.candidates.empty(),"false-positive fixture failed to supply search-negative routes");
        const auto accepted=CG::validatedSearchCandidates(f.s,f.lp,search,proposal,backend);
        check(accepted.empty(),"search-negative/raw-nonnegative routes were added");filtered+=proposal.candidates.size();
        check(manager.observe(raw,search,accepted.size()),"all-filtered batch should retry raw dual");
        const auto routes=enumerateStage(f.s);for(const auto& c:proposal.candidates){auto it=std::find_if(routes.routes().begin(),routes.routes().end(),[&](const auto& x){return sameRoute(x.route,c.route);});
            check(it!=routes.routes().end(),"proposal outside independent universe");close(mixedRc(*it,raw),0);check(mixedRc(*it,search)<-1e-5,"proposal not search-negative");}
        auto bad=proposal;bad.heuristicOnly=false;rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,search,bad,backend);},"unmarked smoothed pricing result accepted");
        auto badSearch=search;badSearch.heuristicOnly=false;rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,badSearch,proposal,backend);},"search/result flag mismatch accepted");
        bad=proposal;bad.heuristicOnly=false;
        rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,badSearch,bad,backend);},"changed dual disguised as raw by two false flags");
        bad.candidates.clear();
        rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,badSearch,bad,backend);},"empty batch bypassed changed-dual false-flag check");
        bad=proposal;bad.status=PricingStatus::Complete;rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,search,bad,backend);},"smoothed pricing claims exact completion");
        bad=proposal;bad.candidates.push_back(bad.candidates.front());rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,search,bad,backend);},"duplicate search candidates accepted");
        bad=proposal;bad.candidates[0].reducedCost-=1;rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,search,bad,backend);},"incorrect search rc accepted");
        bad=proposal;bad.candidates[0].cost+=1;rejects([&]{CG::validatedSearchCandidates(f.s,f.lp,search,bad,backend);},"incorrect real cost accepted");
        auto badLp=f.lp;badLp.duals->heuristicOnly=true;rejects([&]{CG::validatedSearchCandidates(f.s,badLp,search,proposal,backend);},"smoothed dual accepted as original LP dual");
        badLp=f.lp;++badLp.modelRevision;rejects([&]{CG::validatedSearchCandidates(f.s,badLp,search,proposal,backend);},"stale original LP accepted");
        p.level=PricingLevel::Exact;auto forbidden=pricing.price(search,p);check(forbidden.status==PricingStatus::Error && forbidden.starts.empty() && forbidden.candidates.empty(),"EXACT consumed heuristic-only dual");
        bad=proposal;bad.status=PricingStatus::Complete;bad.level=PricingLevel::Exact;
        rejects([&]{RootCgDetail::computeBound(f.s,f.lp,bad);},"smoothed dual supplied a lower-bound certificate");
        // Raw pricing has negative pair columns, whereas the deliberately low
        // center suppresses all negatives. No-negative under smoothing is no proof.
        Fixture g(2);auto low=*g.lp.duals;for(auto& [id,y]:low.customers)y=0;
        options.centerWeight=.75;CG::DualStabilizer missed;missed.prepare(low,PricingLevel::Heavy,options);
        const auto hidden=missed.prepare(*g.lp.duals,PricingLevel::Heavy,options);DVRP_PricingController engine(g.s);
        p.level=PricingLevel::Heavy;auto none=engine.price(hidden,p);check(none.candidates.empty(),"false-negative fixture unexpectedly found a route");
        check(CG::validatedSearchCandidates(g.s,g.lp,hidden,none,backend).empty(),"empty smoothed batch changed");
        check(missed.observe(*g.lp.duals,hidden,0),"false negative did not require raw retry");
        const auto restored=missed.prepare(*g.lp.duals,PricingLevel::Heavy,options);check(!restored.heuristicOnly,"retry not raw");
        auto actual=engine.price(restored,p);const auto trueNegative=CG::validatedSearchCandidates(g.s,g.lp,restored,actual,backend);
        check(!trueNegative.empty(),"raw retry did not recover true negative columns");
        const auto pairUniverse=enumerateStage(g.s);
        for(const auto& c:trueNegative){check(c.reducedCost<-1e-5,"retry candidate is not actually negative");
            auto found=std::find_if(pairUniverse.routes().begin(),pairUniverse.routes().end(),[&](const auto& r){return sameRoute(r.route,c.route);});
            check(found!=pairUniverse.routes().end(),"raw retry route outside independent universe");close(c.reducedCost,mixedRc(*found,*g.lp.duals));}
        fullRowRescoring(backend);
    }
    check(filtered>0,"raw filtering never exercised");std::cout<<"false positive/negative cases=4 filtered="<<filtered<<'\n';
}
void auditWitness(const EnumeratedStage& all,const IntegerWitness& witness){
    std::map<int,int> cover,starts;double cost=0;for(const auto& c:all.problem().customers)cover[c.id]=0;for(const auto& k:all.problem().externalStarts)starts[k.startKey]=0;
    for(const auto& r:witness.routes){auto found=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& c){return sameRoute(c.route,r);});
        check(found!=all.routes().end(),"integer route outside independent universe");cost+=found->cost;
        for(int id:r.customerSequence)++cover.at(id);if(r.startKey)++starts.at(r.startKey);}
    for(auto [id,count]:cover)check(count==1,"integer customer coverage");for(auto [id,count]:starts)check(count==1,"integer external choice");close(cost,witness.routeCost);
}
struct TraceCounts {std::size_t calls{},retries{},rejected{},added{},completedRetries{},refreshWindows{};};
TraceCounts auditIterations(const std::vector<RootCgIteration>& iterations,std::size_t maximum=8){
    TraceCounts counts;const RootCgIteration* pendingRetry=nullptr;std::size_t consecutive=0;
    for(const auto& it:iterations){
        if(it.stabilizedPricing){check(it.phase==RmpPhase::Cost && it.pricingLevel!=PricingLevel::Exact,"smoothing outside heuristic Cost phase");check(!it.bound && it.minimumReducedCosts.empty(),"smoothed iteration published bound");}
        // A prepare can be interrupted before price is actually called. Count
        // completed/aborted price calls from pricingStatus, not from prepare flags.
        if(it.pricingStatus){
            if(pendingRetry){check(!it.stabilizedPricing && it.pricingLevel==pendingRetry->pricingLevel && it.phase==pendingRetry->phase && it.modelRevision==pendingRetry->modelRevision,"failed smoothed batch did not retry raw at same level/LP");
                ++counts.completedRetries;
                if((it.pricingStatus==PricingStatus::HeuristicFinished || it.pricingStatus==PricingStatus::HeuristicLimit) && !it.addedColumns)
                    check(it.heuristicEscalationReason=="no-new-columns","raw retry failure did not resume A03 escalation");
                pendingRetry=nullptr;}
            if(it.stabilizedPricing){++consecutive;check(consecutive<=maximum,"periodic raw refresh omitted in real CG");++counts.calls;counts.added+=it.addedColumns;}
            else {if(consecutive==maximum)++counts.refreshWindows;consecutive=0;}
        }
        if(it.stabilizationRawRetry){check(it.stabilizedPricing && it.addedColumns==0 && it.pricingStatus,"raw retry not tied to failed smoothed supply");pendingRetry=&it;++counts.retries;}
        counts.rejected+=it.stabilizationRejectedCandidates;
    }
    return counts; // An interrupted final call need not have a next retry.
}
void auditTrace(const RootCgResult& r){
    auditIterations(r.iterations);
    if(r.snapshot && r.snapshot->lp.duals)check(!r.snapshot->lp.duals->heuristicOnly,"snapshot stores search instead of raw dual");
}
void auditBp(const StageProblem& s,const EnumeratedStage& all,const MipReferenceResult& mip,const BpResult& r,bool enabled,std::size_t maximum=8){
    if(mip.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(r.status==BpStatus::Optimal && r.incumbent && r.upperBound && r.lowerBound,r.message);close(*r.upperBound,*mip.routeCost);
    check(*r.lowerBound<=*mip.routeCost+1e-6,"stabilized BP invalid lower bound");auditWitness(all,*r.incumbent);
    std::size_t calls=0,retries=0,rejected=0,added=0;for(const auto& node:r.nodes){const auto trace=auditIterations(node.iterations,maximum);
        calls+=trace.calls;retries+=trace.retries;rejected+=trace.rejected;added+=trace.added;}
    check(r.stabilizedPricingCalls==calls && r.stabilizedColumns==added && r.stabilizationRawRetries==retries && r.stabilizationRejectedCandidates==rejected,"BP stabilization accounting");
    if(!enabled)check(calls+retries+rejected==0,"disabled stabilization used");
    (void)s;
}
void matrix(){
    const auto s=sample();const auto all=enumerateStage(s);const auto mip=solveFullMip(all);std::size_t count=0,smoothed=0;
    for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge})
    for(auto backend:backends)for(bool enabled:{false,true})for(bool relaxed:{false,true})for(bool cutsOn:{false,true})for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional}){
        if(strategy==BranchStrategy::RyanFoster && (relaxed||cutsOn||direction==PricingDirection::Bidirectional))continue;
        BpOptions o(strategy,backend);o.nodeCg.stabilization.enabled=enabled;o.nodeCg.pricing.direction=direction;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
        o.nodeCg.ng.enabled=relaxed;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=cutsOn?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;
        auto result=DVRP_BpController{}.solve(s,o);auditBp(s,all,mip,result,enabled);++count;smoothed+=result.stabilizedPricingCalls;
    }
    check(count==132 && smoothed>0,"legal configuration matrix missed actual stabilization");
    std::cout<<"matrix BP/full MIP="<<count<<" smoothed calls="<<smoothed<<'\n';
}
void random(){
    std::mt19937 rng(20261130);std::size_t count=0,smoothed=0,retried=0,refreshWindows=0;
    for(int t=0;t<32;++t){const auto s=randomStage(rng,t);const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        try{for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge})
            for(auto backend:backends)for(bool enabled:{false,true}){
                BpOptions o(strategy,backend);o.nodeCg.stabilization.enabled=enabled;o.nodeCg.stabilization.centerWeight=t%2?.5:.8;o.nodeCg.stabilization.maxConsecutiveRounds=t%3?8:1;
                o.nodeCg.pricing.maxNegativeRoutesPerStart=t%2?1:16;o.nodeCg.earlySupply.stopAfterBatch=t%2;
                if(strategy!=BranchStrategy::RyanFoster){o.nodeCg.ng.enabled=t%2;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=t%3?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;
                    o.nodeCg.pricing.direction=t%2?PricingDirection::Bidirectional:PricingDirection::Forward;}
                auto r=DVRP_BpController{}.solve(s,o);auditBp(s,all,mip,r,enabled,o.nodeCg.stabilization.maxConsecutiveRounds);smoothed+=r.stabilizedPricingCalls;++count;
                for(const auto& node:r.nodes){auto trace=auditIterations(node.iterations,o.nodeCg.stabilization.maxConsecutiveRounds);retried+=trace.completedRetries;refreshWindows+=trace.refreshWindows;}
            }}catch(const std::exception& e){save(s,t,e.what(),20261130);throw;}
    }
    check(count==640 && smoothed>0 && retried>0 && refreshWindows>0,"random stabilization/retry/refresh coverage");
    std::cout<<"random seed=20261130 BP/full MIP="<<count<<" smoothed="<<smoothed<<" real completed raw retries="<<retried<<" real refresh windows="<<refreshWindows<<'\n';
}
void isolation(){
    auto s=fractional();const auto all=enumerateStage(s);const auto mip=solveFullMip(all);std::size_t retained=0,rebuilds=0,ngRebuilds=0;
    for(auto backend:backends){
        RootCgOptions o(backend);o.useHeuristicPricing=true;o.stabilization.enabled=true;o.pricing.maxNegativeRoutesPerStart=1;
        o.cuts.mode=CutMode::LmSrc;o.cuts.scope=CutScope::EveryNode;StageSolveSession session(s);NodeState root{{0,BranchStrategy::StartDirectedArc,{}}};
        auto complete=DVRP_NodeSolver{}.solve(session,root,o);check(complete.status==RootCgStatus::LpConverged,complete.message);auditTrace(complete);close(*complete.snapshot->lp.routeCost,40);
        bool afterReset=true;for(const auto& it:complete.iterations){if(it.pricingStatus && afterReset){check(!it.stabilizedPricing,"new Phase/cut domain began smoothed");afterReset=false;}
            if(it.action=="enter cost phase" || it.action.find("rebuild")!=std::string::npos){afterReset=true;if(it.action.find("rebuild")!=std::string::npos)++rebuilds;}}
        for(std::size_t limit=1;limit<complete.iterations.size();++limit){auto truncated=o;truncated.maxIterations=limit;auto r=DVRP_NodeSolver{}.solve(session,root,truncated);
            check(r.status==RootCgStatus::IterationLimit,"iteration interruption claimed completion");auditTrace(r);
            if(r.incumbent){++retained;auditWitness(all,*r.incumbent);}if(r.retainedLowerBound)check(*r.retainedLowerBound<=*mip.routeCost+1e-6,"interrupted smoothing invalidated scalar bound");}
        for(bool side:{false,true,false}){
            NodeState child{{7,BranchStrategy::StartDirectedArc,{ArcDecision{{0,C(3),C(5)},side}}},complete.inheritableRoutes,complete.ng,complete.cuts};
            auto warm=DVRP_NodeSolver{}.solve(session,child,o);auto noHistory=child;noHistory.seedRoutes.clear();auto cold=DVRP_NodeSolver{}.solve(session,noHistory,o);
            check(warm.status==cold.status,"inherited node stability/feasibility changed");auditTrace(warm);auditTrace(cold);
            if(warm.status==RootCgStatus::LpConverged)close(*warm.snapshot->lp.routeCost,*cold.snapshot->lp.routeCost);
            auto first=std::find_if(warm.iterations.begin(),warm.iterations.end(),[](const auto& it){return it.pricingStatus.has_value();});
            if(first!=warm.iterations.end())check(!first->stabilizedPricing,"child inherited parent/sibling dual center");
        }
        for(int mode=0;mode<5;++mode){BpOptions b(BranchStrategy::StartDirectedArc,backend);b.nodeCg.stabilization.enabled=true;
            if(mode==0)b.timeLimitSeconds=0;if(mode==1)b.maxNodes=0;if(mode==2)b.nodeCg.maxIterations=1;if(mode==3)b.nodeCg.pricing.maxLabels=0;if(mode==4)b.maxCatalogRoutes=0;
            auto r=DVRP_BpController{}.solve(s,b);check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"hard/controlled stop produced proof");
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"stabilized interruption leaked model");if(r.incumbent)auditWitness(all,*r.incumbent);
        }
        auto again=DVRP_NodeSolver{}.solve(session,root,o);check(again.status==RootCgStatus::LpConverged,"interruption poisoned reused stage session");close(*again.snapshot->lp.routeCost,40);
        auto ns=sample();ns.externalStarts.clear();ns.customers.push_back({17,{10,0},1,0,90,0});
        // Two separated pairs make the trigger independent of LP tie-breaking.
        // ng routes ABAB/CDCD have cost 20 each and lambda=1/2 each: LP=20.
        // Every route costs >=20 and has <=4 visits, so 20 is also a lower
        // bound. At equality every route has four visits inside ONE pair;
        // its three pair edges give aggregate flow 3*(1/2)=1.5 > 1.
        // Thus mandatory full-ng is unavoidable. An elementary cover must
        // reach both +10 and -10, in one or two routes, and costs >=40.
        // Putting all four at +10 instead admitted cost-20 elementary covers
        // and other optimal fractional supports: reset was solver-dependent.
        ns.originStart.remainingCapacity=4;
        for(auto& c:ns.customers)c.location={(c.id==3 || c.id==5)?10.:-10.,0};
        StageSolveSession ngSession(ns);auto ng=makeNgState(ngSession.data(),1);
        NodeState ngNode{{0,BranchStrategy::StartUndirectedEdge,{}},ngSession.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng};
        auto no=o;no.cuts.mode=CutMode::Off;no.ng.enabled=true;no.ng.initialSize=1;no.ng.maxAugmentationRounds=0;no.ng.mandatoryRoundsBeforeFull=0;
        const auto refined=DVRP_NodeSolver{}.solve(ngSession,ngNode,no);check(refined.status==RootCgStatus::LpConverged,refined.message);auditTrace(refined);
        std::size_t positiveRepeated=0;bool sawRelaxedTwenty=false;
        for(const auto& it:refined.iterations){positiveRepeated=std::max(positiveRepeated,it.ngPositiveRepeatedColumns);
            if(it.action=="mandatory ng refinement"){
                check(it.phase==RmpPhase::Cost && it.objective && it.ngPositiveRepeatedColumns,"mandatory reset has no real repeated LP support");
                close(*it.objective,20,"independent analytical ng LP lower bound mismatch");sawRelaxedTwenty=true;
            }}
        std::cout<<"ng reset backend="<<int(backend)<<" fallbacks="<<refined.ngFullFallbacks
                 <<" filtered="<<refined.ngFilteredColumns<<" positive_repeated="<<positiveRepeated
                 <<" lp="<<(refined.snapshot && refined.snapshot->lp.routeCost?*refined.snapshot->lp.routeCost:-1)
                 <<" relaxed_twenty="<<sawRelaxedTwenty<<'\n';
        check(refined.ngFullFallbacks && refined.ngFilteredColumns,"real ng-domain reset was not exercised");
        check(sawRelaxedTwenty,"strict ng gap did not reach a real reset");
        const auto full=solveFullLp(enumerateStage(ns));check(full.routeCost.has_value(),"independent elementary LP incomplete");
        close(*full.routeCost,40,"independent elementary LP differs from analytical bound");
        close(*refined.snapshot->lp.routeCost,*full.routeCost);
        bool pendingReset=false;for(const auto& it:refined.iterations){
            if(it.pricingStatus && pendingReset){check(!it.stabilizedPricing,"ng rebuild retained smoothing center");pendingReset=false;}
            if(it.action.find("ng refinement")!=std::string::npos){pendingReset=true;++ngRebuilds;}}
    }
    check(retained>0 && rebuilds>0 && ngRebuilds>0,"incumbent/cut/ng rebuild coverage missing");std::cout<<"interrupted retained incumbents="<<retained<<" cut rebuilds="<<rebuilds<<" ng rebuilds="<<ngRebuilds<<'\n';
}
void dynamic(){
    const std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    std::size_t count=0;
    for(auto backend:backends)for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge})for(bool enabled:{false,true}){
        BpOptions o(strategy,backend);o.nodeCg.stabilization.enabled=enabled;o.nodeCg.pricing.maxNegativeRoutesPerStart=1;
        if(strategy!=BranchStrategy::RyanFoster){o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;o.nodeCg.pricing.direction=PricingDirection::Bidirectional;}
        auto result=DVRP_SimulationController{}.run(DynamicController(input,100,"stabilization_three_events"),o);
        check(result.status==SimulationStatus::Completed && result.stages.size()==3 && result.solves.size()==3,result.message);close(result.finalState.cumulativeActualDistance,28);
        for(std::size_t i=0;i<3;++i){const auto& stage=result.stages[i];const auto all=enumerateStage(stage.problem);const auto mip=solveFullMip(all);check(stage.executed && result.solves[i].incumbent,"stage not executed");
            auditWitness(all,*result.solves[i].incumbent);close(*result.solves[i].upperBound,*mip.routeCost);close(stage.actualDistanceToNextEvent,i==2?18:5);
            if(i){check(stage.problem.externalStarts.size()==1 && stage.problem.externalStarts[0].startKey==1,"dynamic external identity");close(stage.problem.externalStarts[0].startTime,30);}}
        ++count;
    }
    BpOptions options(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);options.nodeCg.stabilization.enabled=true;
    auto stopped=SimulationDetail::runWithSolver(DynamicController(input,100),options,[](const auto& stage,const auto& o){auto r=DVRP_BpController{}.solve(stage,o);check(r.status==BpStatus::Optimal && r.incumbent,"fault injection needs real witness");r.status=BpStatus::TimeLimit;return r;});
    check(stopped.status==SimulationStatus::StoppedTimeLimit && stopped.stoppedBp && stopped.stoppedBp->incumbent,"timeout with witness was not retained/stopped");
    check(stopped.stages.size()==1 && !stopped.stages[0].executed && stopped.finalState.vehicles.empty(),"timeout committed partial dynamic execution");close(stopped.finalState.cumulativeActualDistance,0);
    std::cout<<"independent dynamic three-event runs="<<count<<" timeout-with-witness=1\n";
}
}
int main(int argc,char** argv){try{const std::string name=argc>1?argv[1]:"";
    if(name=="state")state();else if(name=="rescoring")rescoring();else if(name=="matrix")matrix();else if(name=="random")random();else if(name=="isolation")isolation();else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown dual stabilization case");
    std::cout<<"PASS stabilization "<<name<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
