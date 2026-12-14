// Independent small route universe. Never calls production feasibility/branch filters.
#include "pricing_internal.hpp"
#include "bidirectional_internal.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
double dist(Location a,Location b){float q=float((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y));return std::floor((double(std::sqrt(q))+1e-6)*10)/10;}
bool allowed(const StageRoute& r,const BranchContext& context){
    auto member=[&](RfElement e){return e.kind==RfElementKind::ExternalStart?r.startKey==e.key:std::find(r.customerSequence.begin(),r.customerSequence.end(),e.key)!=r.customerSequence.end();};
    for(const auto& d:context.decisions){
        if(const auto* f=std::get_if<RfDecision>(&d)){bool a=member(f->first),b=member(f->second);if(f->together?a!=b:a&&b)return false;}
        else {const auto& e=std::get<ArcDecision>(d);const auto& seq=r.customerSequence;bool has=false,incident=false;
            for(std::size_t j=0;j<=seq.size();++j){ArcEndpoint a=j?ArcEndpoint{ArcEndpointKind::Customer,seq[j-1]}:ArcEndpoint{ArcEndpointKind::Source,0};
                ArcEndpoint b=j<seq.size()?ArcEndpoint{ArcEndpointKind::Customer,seq[j]}:ArcEndpoint{ArcEndpointKind::Return,0};
                if(a==e.arc.from&&b==e.arc.to)has=true;}
            for(int id:seq)if((e.arc.from.kind==ArcEndpointKind::Customer&&id==e.arc.from.customerId)||(e.arc.to.kind==ArcEndpointKind::Customer&&id==e.arc.to.customerId))incident=true;
            if(!e.use){if(r.startKey==e.arc.startKey&&has)return false;}
            else if(incident && (r.startKey!=e.arc.startKey||!has))return false;
            else if(e.arc.from.kind==ArcEndpointKind::Source&&e.arc.to.kind==ArcEndpointKind::Return&&r.startKey==e.arc.startKey&&!seq.empty())return false;
        }
    }return true;
}
struct OracleRoute{StageRoute route;double cost;};
std::vector<OracleRoute> universe(const StageProblem& s,const BranchContext& context){
    std::vector<OracleRoute> all;std::vector<StartSpec> starts{s.originStart};starts.insert(starts.end(),s.externalStarts.begin(),s.externalStarts.end());
    for(const auto& k:starts)for(unsigned mask=0;mask<(1u<<s.customers.size());++mask){
        std::vector<int> ids;for(unsigned i=0;i<s.customers.size();++i)if(mask&(1u<<i))ids.push_back(s.customers[i].id);std::sort(ids.begin(),ids.end());
        do{if(ids.empty()&&k.kind==StartKind::Origin)continue;StageRoute r{k.startKey,ids};if(!allowed(r,context))continue;
            double time=k.startTime,load=0,cost=0;Location p=k.location;bool good=true;
            for(int id:ids){const auto& c=*std::find_if(s.customers.begin(),s.customers.end(),[&](const auto& x){return x.id==id;});double a=dist(p,c.location);cost+=a;time=std::max(time+a,c.readyTime);load+=c.demand;
                if(time>c.dueDate+1e-6||load>k.remainingCapacity+1e-6)good=false;time+=c.serviceTime;p=c.location;}
            double a=dist(p,s.returnDepot.location);if(good&&time+a<=s.returnDepot.deadline+1e-6)all.push_back({r,cost+a});
        }while(std::next_permutation(ids.begin(),ids.end()));
    }return all;
}
double reduced(const OracleRoute& r,const RmpDuals& d){double rc=d.phase==RmpPhase::Cost?r.cost:0;for(int id:r.route.customerSequence)rc-=d.customers.at(id);if(r.route.startKey)rc-=d.externalStarts.at(r.route.startKey);return rc;}
StageProblem sample(){StageProblem s;s.stageId=11;s.originStart={0,StartKind::Origin,0,{0,0},0,3};s.returnDepot={{0,0},60};s.customers={{3,{2,0},1,0,40,1},{9,{3,0},1,0,40,1},{17,{4,0},1,0,40,1}};s.externalStarts={{3,StartKind::External,99,{1,0},5,2},{8,StartKind::External,88,{5,0},10,0}};return s;}
RmpDuals duals(const StageProblem& s,const BranchContext& c,RmpPhase phase){RmpDuals d;d.stageId=s.stageId;d.modelRevision=3;d.context=c;d.phase=phase;for(const auto& x:s.customers)d.customers[x.id]=phase==RmpPhase::Cost?10:1;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=phase==RmpPhase::Cost?12:1;return d;}
void audit(const PricingResult& p,const std::vector<OracleRoute>& all,const RmpDuals& d){
    if(p.status!=PricingStatus::HeuristicFinished&&p.status!=PricingStatus::HeuristicLimit)throw std::runtime_error("not heuristic status: "+p.message);check(p.starts.empty(),"heuristic published exact minima");
    std::set<std::pair<int,std::vector<int>>> seen;
    for(const auto& r:p.candidates){check(seen.emplace(r.route.startKey,r.route.customerSequence).second,"duplicate candidate");
        auto it=std::find_if(all.begin(),all.end(),[&](const auto& x){return x.route.startKey==r.route.startKey&&x.route.customerSequence==r.route.customerSequence;});
        check(it!=all.end(),"candidate absent from independent universe");check(std::abs(it->cost-r.cost)<1e-8&&std::abs(reduced(*it,d)-r.reducedCost)<1e-8&&r.reducedCost<-1e-5,"incorrect cost/rc");}
}
void earlyBatches(){
    {
        auto stage=sample();stage.externalStarts.clear();
        stage.customers={{3,{10,0},1,10,15,0},{9,{10,0},1,40,45,0}};
        const auto all=universe(stage,{});
        DVRP_PricingController engine(stage);
        PricingOptions o;o.direction=PricingDirection::Bidirectional;o.backend=PricingBackend::BucketGraph;
        o.routeoptSupply=o.bidirectionalHeuristics=o.frontierJoins=o.bidirectionalBucketBounds=true;
        o.maxNegativeRoutesPerStart=30;o.balanceBidirectional=false;o.heuristicTimeLimitSeconds=10.;
        for(auto level:{PricingLevel::Light,PricingLevel::Heavy}) {
            auto d=duals(stage,{},RmpPhase::Cost);
            d.customers[3]=d.customers[9]=0.;o.level=level;
            auto p=engine.price(d,o);audit(p,all,d);
            check(p.candidates.empty()&&p.statistics.joinSuffixBoundSkips>0&&p.statistics.joinChecks==0,
                  "heuristic joined positive suffixes for a minimum it cannot publish");
            o.level=PricingLevel::Exact;p=engine.price(d,o);
            check(p.status==PricingStatus::Complete&&p.starts.size()==1&&p.starts.front().minimumReducedCost==20.,
                  "positive exact minimum was suppressed");
            d.customers[3]=d.customers[9]=12.;o.level=level;
            p=engine.price(d,o);audit(p,all,d);
            check(p.candidates.size()==1&&p.candidates.front().reducedCost==-4.,
                  "two positive singleton routes hid an improving join");
        }
    }
    auto s=sample();s.originStart.remainingCapacity=6;s.externalStarts[0].remainingCapacity=5;
    for(int id:{25,31,42})s.customers.push_back({id,{double(id%11+1),double(id%3)},1,0,50,0});
    const auto all=universe(s,{});std::size_t batchStops=0,largeStops=0;
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
    for(auto level:{PricingLevel::Light,PricingLevel::Heavy})for(std::size_t batch:{1,16}){
        DVRP_PricingController controller(s);auto d=duals(s,{},RmpPhase::Cost);
        for(auto& [id,value]:d.customers)value=100;
        for(auto& [id,value]:d.externalStarts)value=100;
        PricingOptions o;o.backend=backend;o.level=level;o.maxNegativeRoutesPerStart=batch;
        o.heuristicTimeLimitSeconds=30;o.heuristicMaxLabels=200000;o.heuristicEarlySupply=true;
        auto p=controller.price(d,o);audit(p,all,d);batchStops+=p.statistics.heuristicBatchStops;
        if(batch==16)largeStops+=p.statistics.heuristicBatchStops;
        std::map<int,std::size_t> counts;for(const auto& r:p.candidates)++counts[r.route.startKey];
        check(counts.size()==3,"early supply skipped a later external start");
        for(auto [id,count]:counts)check(count<=batch,"early supply exceeded per-start batch");
        if(batch==1)check(p.statistics.heuristicBatchStops==3 && p.candidates.size()==3,"unit batch did not stop every start");
        o.heuristicEarlySupply=false;auto legacy=controller.price(d,o);audit(legacy,all,d);
        check(legacy.statistics.heuristicBatchStops==0,"disabled early supply stopped a batch");
        // EXACT must ignore both early-supply and exhausted soft quotas. Compare
        // every start against enumeration, not against another production result.
        o.level=PricingLevel::Exact;o.heuristicTimeLimitSeconds=0;o.heuristicMaxLabels=0;
        for(bool enabled:{true,false}){
            o.heuristicEarlySupply=enabled;auto exact=controller.price(d,o);
            check(exact.status==PricingStatus::Complete,"EXACT obeyed heuristic early stop/quota");
            check(exact.statistics.heuristicBatchStops==0,"EXACT published heuristic batch stop");
            for(const auto& k:exact.starts){double best=1e100;for(const auto& r:all)if(r.route.startKey==k.startKey)best=std::min(best,reduced(r,d));
                check(k.minimumReducedCost && std::abs(*k.minimumReducedCost-best)<1e-8,"early flag changed exact minimum");}
        }
    }
    check(batchStops>=12 && largeStops>0,"batch16 boundary never exercised");
    std::cout<<"early batch stops="<<batchStops<<" batch16="<<largeStops<<'\n';
}
void earlyContexts(){
    auto s=sample();std::size_t checked=0;
    const std::vector<BranchContext> contexts{
        {1,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,9},true}}},
        {2,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::ExternalStart,3},{RfElementKind::Customer,17},false}}},
        {3,BranchStrategy::StartDirectedArc,{ArcDecision{{0,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,9}},true}}},
        {4,BranchStrategy::StartDirectedArc,{ArcDecision{{3,{ArcEndpointKind::Source,0},{ArcEndpointKind::Return,0}},false}}}};
    for(auto context:contexts)for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        context=normalizeBranches(s,context);DVRP_PricingController controller(s,context);const auto all=universe(s,context);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){
            auto d=duals(s,context,phase);PricingOptions o;o.backend=backend;o.level=level;o.heuristicEarlySupply=true;
            o.maxNegativeRoutesPerStart=1;o.heuristicTimeLimitSeconds=10;
            auto p=controller.price(d,o);audit(p,all,d);checked+=p.candidates.size();
            // A genuine soft stop may keep complete columns, but cannot leak
            // exact evidence. Hard failure clears both, then workspace is reusable.
            o.maxNegativeRoutesPerStart=16;o.heuristicMaxLabels=2;
            p=controller.price(d,o);audit(p,all,d);check(p.status==PricingStatus::HeuristicLimit,"soft label limit was not reached");
            o.timeLimitSeconds=0;p=controller.price(d,o);check(p.status==PricingStatus::TimeLimit && p.candidates.empty() && p.starts.empty(),"hard timeout leaked candidates");
            o.timeLimitSeconds=60;o.maxLabels=1;p=controller.price(d,o);check(p.status==PricingStatus::ResourceLimit && p.candidates.empty() && p.starts.empty(),"hard label limit leaked candidates");
            o.maxLabels=200000;o.heuristicMaxLabels=5000;p=controller.price(d,o);audit(p,all,d);
        }
    }
    check(checked>0,"no branch-aware early candidates");
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        // The first start hands over a checked negative column. At the next
        // start, a strongly negative equality dual makes all routes nonnegative;
        // search then exhausts the HARD retained-label allowance. Nothing from
        // the completed first start may escape this failed whole pricing call.
        DVRP_PricingController controller(s);auto d=duals(s,{},RmpPhase::Cost);
        d.externalStarts[3]=-1000;
        PricingOptions o;o.backend=backend;o.level=PricingLevel::Light;o.heuristicEarlySupply=true;
        o.maxNegativeRoutesPerStart=1;o.maxLabels=4;o.heuristicTimeLimitSeconds=30;
        auto failed=controller.price(d,o);
        check(failed.statistics.heuristicBatchStops>=1,"hard-stop fixture never produced an earlier batch");
        check(failed.status==PricingStatus::ResourceLimit && failed.candidates.empty() && failed.starts.empty(),"later-start hard failure leaked earlier candidates");
        o.maxLabels=200000;auto recovered=controller.price(d,o);audit(recovered,universe(s,{}),d);
        check(!recovered.candidates.empty(),"hard failure poisoned later independent pricing call");
    }
}
void sameBucketDominance(){
    using namespace PricingDetail;
    // Detours to reach 1 via 2 (or to return via 2) are dominated in
    // another bin. RouteOpt skips extension but retains them for the join.
    for(bool aligned:{false,true})for(auto level:{PricingLevel::Exact,PricingLevel::Heavy,PricingLevel::Light}) {
        auto stageData=sample();stageData.externalStarts.clear();
        stageData.customers={{1,{1,0},1,0,60,0},{2,{0,11},1,0,60,0}};
        PreparedStage prepared(stageData);auto costs=duals(stageData,{},RmpPhase::Cost);
        costs.customers[1]=costs.customers[2]=0.;
        PricingOptions opts;opts.routeoptSupply=aligned;opts.level=level;
        opts.direction=PricingDirection::Bidirectional;opts.heuristicTimeLimitSeconds=10.;
        Budget timer{Clock::now(),opts};PricingStatistics st;
        Work f(prepared,stageData.originStart,costs,timer,st);
        auto verify=[&](const SearchWorkspace& ws) {
            const auto it=std::find_if(ws.labels.begin(),ws.labels.end(),[](const auto& a){return a.vertex==1 && a.visits==2;});
            check(it!=ws.labels.end()&&it->active==aligned&&it->extended,"unexpected cross-bin disposition");
            std::size_t count=0;
            for(const auto& bin:ws.buckets)count+=std::count(bin.labels.begin(),bin.labels.end(),std::size_t(it-ws.labels.begin()));
            check(count==std::size_t(aligned),"unexpected retained join label count");
        };
        runBucket(f,buildBucketGraph(f));verify(f.workspace);
        SearchWorkspace ws;BackwardSearch b(f,ws,stageData.originStart.remainingCapacity,0);
        const auto graph=buildBucketGraph(f,true);b.run(&graph);verify(ws);
        check(st.crossBinDominated>=2,"did not exercise both directions");
        auto tie=[&](auto& search) {
            Label a;a.vertex=1;a.time=2;a.rc=-1;
            std::vector<std::size_t> ids;const auto old=search.insert(ids,a);
            a.rc-=1e-6;const auto precise=search.insert(ids,a);
            const bool expect=aligned && level!=PricingLevel::Exact;
            check(old && bool(precise)!=expect && search.labels[*old].active==expect,"heuristic RC band leaked");
            a.rc-=1e-4;
            check(bool(search.insert(ids,a))&&ids.size()==1,"distinct label price discarded");
        };
        tie(f);tie(b);
    }
    const auto s=sample();PreparedStage stage(s);auto d=duals(s,{},RmpPhase::Cost);
    PricingOptions o;o.level=PricingLevel::Exact;Budget budget{Clock::now(),o};PricingStatistics stats;
    Work front(stage,s.originStart,d,budget,stats);
    SearchWorkspace storage;BackwardSearch back(front,storage,s.originStart.remainingCapacity,0);
    auto exercise=[&](auto& search,double worseTime){
        // Synthetic labels at the same endpoint; reverse time order for suffixes.
        std::vector<std::size_t> ids;
        Label a;a.vertex=1;a.rc=-5;a.time=10;a.load=1;a.visited.set(1);
        Label b=a;b.time+=worseTime;b.rc-=1e-9; // Neither the tiny RC gain nor time can be discarded.
        const auto x=search.insert(ids,a),y=search.insert(ids,b);
        check(x&&y&&ids==std::vector<std::size_t>{*x,*y},"incomparable same-bucket labels lost");
        const auto before=stats.dominanceChecks;
        check(!search.insert(ids,a)&&ids==std::vector<std::size_t>{*y,*x}
              &&stats.dominanceChecks==before+2,"equivalent label did not promote the old ID");
        check(!search.insert(ids,a)&&stats.dominanceChecks==before+3,"promoted label not checked first");
        Label required=a;required.pendingNext=2;
        const auto z=search.insert(ids,required);check(bool(z),"different adjacency obligation lost");
        Label better=b;better.time=a.time; // Equal RC vs b, strictly better resource.
        const auto best=search.insert(ids,better);
        check(best&&ids==std::vector<std::size_t>{*z,*best}&&!search.labels[*x].active
              &&!search.labels[*y].active&&search.labels[*z].active,"multiple replacement or direction error");
        search.labels[*best].active=false; // A cross-bin rejection may leave an inactive ID.
        const auto again=search.insert(ids,a);
        check(again&&ids==std::vector<std::size_t>{*z,*again},"inactive label rejected fresh candidate");
    };
    exercise(front,1);exercise(back,-1);
}
void atomicHeuristicInsert(){
    using namespace PricingDetail;
    const auto s=sample();PreparedStage stage(s);auto d=duals(s,{},RmpPhase::Cost);
    for(auto level:{PricingLevel::Light,PricingLevel::Heavy}) {
        PricingOptions o;o.level=level;o.heuristicTimeLimitSeconds=30;o.heuristicMaxLabels=2;
        Budget budget{Clock::now(),o};PricingStatistics stats;
        Work front(stage,s.originStart,d,budget,stats);
        std::vector<std::size_t> ids;auto old=front.extend(0,1);check(bool(old),"forward insertion fixture invalid");
        auto first=front.insert(ids,*old);check(bool(first),"forward old label missing");
        auto better=*old;better.rc-=1; // Synthetic cost only tests insertion atomicity, not a route certificate.
        bool stopped=false;try{front.insert(ids,better);}catch(const HeuristicQuotaReached&){stopped=true;}
        check(stopped&&front.labels.size()==2&&front.labels[*first].active&&ids==std::vector<std::size_t>{*first},
              "forward soft limit invalidated old label before replacement was retained");
        o.heuristicMaxLabels=3;auto replacement=front.insert(ids,better);
        check(replacement&&!front.labels[*first].active&&ids==std::vector<std::size_t>{*replacement},"forward insertion retry failed");

        o.heuristicMaxLabels=2;Work rules(stage,s.originStart,d,budget,stats,nullptr,nullptr,false);
        SearchWorkspace storage;BackwardSearch back(rules,storage,s.originStart.remainingCapacity,0);
        ids.clear();old=back.extend(0,1);check(bool(old),"backward insertion fixture invalid");
        first=back.insert(ids,*old);check(bool(first),"backward old label missing");
        better=*old;better.rc-=1;stopped=false;
        try{back.insert(ids,better);}catch(const HeuristicQuotaReached&){stopped=true;}
        check(stopped&&back.labels.size()==2&&back.labels[*first].active&&ids==std::vector<std::size_t>{*first},
              "backward soft limit invalidated old suffix before replacement was retained");
        o.heuristicMaxLabels=3;replacement=back.insert(ids,better);
        check(replacement&&!back.labels[*first].active&&ids==std::vector<std::size_t>{*replacement},"backward insertion retry failed");
    }
}
void bidirectionalPartial(){
    atomicHeuristicInsert();
    auto s=sample();s.originStart.remainingCapacity=5;
    s.externalStarts[0].remainingCapacity=1;s.externalStarts[0].startTime=38;
    s.customers.push_back({25,{6,0},1,0,45,1});
    s.customers.push_back({31,{7,1},1,0,45,1});
    const auto all=universe(s,{});auto d=duals(s,{},RmpPhase::Cost);
    for(auto& [id,value]:d.customers)value=100;
    for(auto& [id,value]:d.externalStarts)value=100;
    auto auditExact=[&](const PricingResult& result){
        check(result.status==PricingStatus::Complete,"EXACT did not finish after a heuristic call");
        for(const auto& start:result.starts){double expected=1e100;
            for(const auto& route:all)if(route.route.startKey==start.startKey)expected=std::min(expected,reduced(route,d));
            check(start.hasFeasibleRoute==(expected<1e99),"EXACT route existence changed");
            if(start.hasFeasibleRoute)check(start.minimumReducedCost&&std::abs(*start.minimumReducedCost-expected)<1e-8,"EXACT minimum differs from independent ordered-subset oracle");
        }
    };
    std::size_t partialGroups=0,joined=0,forwardStops=0;
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
    for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){
        DVRP_PricingController warm(s),control(s);
        PricingOptions exact;exact.backend=backend;exact.direction=PricingDirection::Bidirectional;
        exact.bidirectionalBucketBounds=true;exact.maxNegativeRoutesPerStart=16;
        const auto before=warm.price(d,exact),controlBefore=control.price(d,exact);
        auditExact(before);auditExact(controlBefore);
        check(before.statistics.meetingPoint==controlBefore.statistics.meetingPoint,"initial adaptive split differs");
        auto o=exact;o.level=level;o.bidirectionalHeuristics=true;
        if(backend==PricingBackend::BucketGraph) {
            auto aligned=o;aligned.routeoptSupply=true;aligned.frontierJoins=true;
            aligned.heuristicTimeLimitSeconds=30;aligned.heuristicMaxLabels=200000;
            aligned.balanceBidirectional=false;aligned.meetingFraction=.2;
            DVRP_PricingController reuse(s);
            const auto full=reuse.price(d,aligned);audit(full,all,d);
            check(full.status==PricingStatus::HeuristicFinished && !full.candidates.empty() &&
                  full.statistics.backwardIndexReuses==s.externalStarts.size()+1 &&
                  full.statistics.joinBucketBoundChecks>0,"completed heuristic suffix bins were not used");
            aligned.heuristicMaxLabels=4;
            const auto interrupted=reuse.price(d,aligned);audit(interrupted,all,d);
            check(interrupted.status==PricingStatus::HeuristicLimit &&
                  interrupted.statistics.heuristicPartialBackwardGroups>0 &&
                  !interrupted.statistics.backwardIndexReuses && !interrupted.statistics.joinBucketBoundChecks,
                  "unfinished heuristic used stale bucket bounds");
            aligned.heuristicMaxLabels=200000;aligned.bidirectionalBucketBounds=false;
            const auto plain=reuse.price(d,aligned);audit(plain,all,d);
            check(!plain.statistics.backwardIndexReuses&&!plain.statistics.joinBucketBoundChecks,"bounds off");
            aligned.bidirectionalBucketBounds=true;aligned.level=PricingLevel::Exact;
            auditExact(reuse.price(d,aligned));
        }
        o.meetingFraction=.2;o.heuristicTimeLimitSeconds=30;o.heuristicMaxLabels=12;
        // Five backward source extensions cannot all fit in four retained
        // records (including sink). This forces a partial backward index by
        // count, not by wall-clock timing or a probabilistic search pattern.
        const auto p=warm.price(d,o);audit(p,all,d);
        check(p.direction==PricingDirection::Bidirectional,"enabled heuristic remained forward-only");
        check(p.status==PricingStatus::HeuristicLimit,"small shared soft-label budget did not interrupt heuristic search");
        check(p.statistics.heuristicBackwardSoftStops>0&&p.statistics.heuristicPartialBackwardGroups>0,
              "partial backward-label fixture did not exercise local soft-stop recovery");
        check(p.statistics.heuristicJoinedNegativeCandidates>0&&!p.candidates.empty(),
              "partial backward labels never supplied a real joined negative route");
        check(p.statistics.backwardIndexReuses==0&&p.statistics.joinBucketBoundChecks==0,
              "heuristic used completed-bucket evidence for a partial backward search");
        check(std::any_of(p.candidates.begin(),p.candidates.end(),[](const auto& route){return route.route.startKey==8&&route.route.customerSequence.empty();}),
              "later zero-capacity external start lost its feasible direct return");
        partialGroups+=p.statistics.heuristicPartialBackwardGroups;
        joined+=p.statistics.heuristicJoinedNegativeCandidates;
        forwardStops+=p.statistics.heuristicForwardSoftStops;
        const auto after=warm.price(d,exact),controlAfter=control.price(d,exact);
        auditExact(after);auditExact(controlAfter);
        check(after.statistics.meetingPoint==controlAfter.statistics.meetingPoint,
              "heuristic read or mutated EXACT adaptive meeting state");
        o.bidirectionalHeuristics=false;const auto legacy=warm.price(d,o);audit(legacy,all,d);
        check(legacy.direction==PricingDirection::Forward&&legacy.statistics.backwardLabels==0,
              "disabled option changed existing forward heuristic behavior");
        o.bidirectionalHeuristics=true;auto phaseOne=d;phaseOne.phase=RmpPhase::Feasibility;
        const auto feasibility=warm.price(phaseOne,o);audit(feasibility,all,phaseOne);
        check(feasibility.direction==PricingDirection::Forward&&feasibility.statistics.backwardLabels==0,
              "Cost-only bidirectional option changed Phase-I search");
        o.timeLimitSeconds=0;auto stop=warm.price(d,o);
        check(stop.status==PricingStatus::TimeLimit&&stop.candidates.empty()&&stop.starts.empty(),"bidirectional hard time stop leaked candidates/proof");
        o.timeLimitSeconds=60;o.maxLabels=1;stop=warm.price(d,o);
        check(stop.status==PricingStatus::ResourceLimit&&stop.candidates.empty()&&stop.starts.empty(),"bidirectional hard label stop leaked candidates/proof");
        o.maxLabels=200000;o.heuristicTimeLimitSeconds=0;stop=warm.price(d,o);
        check(stop.status==PricingStatus::HeuristicLimit&&stop.candidates.empty()&&stop.starts.empty(),"zero soft time created evidence");
        auditExact(warm.price(d,exact));
    }
    check(partialGroups>=4&&joined>=4,"partial bidirectional test coverage missing");
    std::cout<<"partial backward groups="<<partialGroups<<" joined negative candidates="<<joined
             <<" forward soft stops="<<forwardStops<<"; independent routes and EXACT state checked\n";
}
void bidirectionalUniqueBatch(){
    // Both ordered two-customer routes have rc=-18 (or -20 for the external
    // start). They can be recovered as a forward completion, a full backward
    // suffix, or a one-customer prefix/suffix join. Those representations must
    // not occupy three batch slots for only two different ordered routes.
    StageProblem s;s.stageId=71;
    s.originStart={0,StartKind::Origin,0,{0,0},0,2};
    s.returnDepot={{0,0},100};
    s.customers={{3,{1,0},1,0,90,0},{9,{1,0},1,0,90,0}};
    // Same geometry, distinct ownership and departure time; startKey collides
    // with a customer ID deliberately. Route identities stay source-specific.
    s.externalStarts={{3,StartKind::External,17,{0,0},5,2}};
    const auto all=universe(s,{});check(all.size()==9,"unique batch fixture universe changed");
    auto d=duals(s,{},RmpPhase::Cost);d.externalStarts[3]=2;
    std::size_t duplicates=0,heuristicRcDuplicates=0;
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
    for(bool bounds:{false,true}){
        DVRP_PricingController controller(s);
        PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
        o.bidirectionalBucketBounds=bounds;o.balanceBidirectional=false;
        o.meetingFraction=.5;o.timeLimitSeconds=30;
        for(std::size_t cap:{1,3,64}){
            o.maxNegativeRoutesPerStart=cap;const auto p=controller.price(d,o);
            check(p.status==PricingStatus::Complete,"unique joined batch did not complete EXACT pricing");
            check(p.starts.size()==2,"join dedup lost a pricing start");
            duplicates+=p.statistics.joinDuplicateCandidates;
            std::map<int,std::set<std::vector<int>>> seen;
            for(const auto& route:p.candidates){
                check(seen[route.route.startKey].insert(route.route.customerSequence).second,"duplicate sequence escaped joined batch");
                const auto found=std::find_if(all.begin(),all.end(),[&](const auto& r){
                    return r.route.startKey==route.route.startKey&&r.route.customerSequence==route.route.customerSequence;});
                check(found!=all.end(),"joined unique candidate absent from independent ordered universe");
                check(std::abs(found->cost-route.cost)<1e-8&&std::abs(reduced(*found,d)-route.reducedCost)<1e-8,
                      "joined unique candidate cost or rc changed");
            }
            for(const auto& start:p.starts){
                double expected=1e100;std::size_t count=0;
                for(const auto& route:all)if(route.route.startKey==start.startKey){expected=std::min(expected,reduced(route,d));++count;}
                check(start.hasFeasibleRoute&&start.minimumReducedCost&&std::abs(*start.minimumReducedCost-expected)<1e-8,
                      "join batch dedup changed the exact minimum certificate");
                check(seen[start.startKey].size()==std::min(cap,count),
                      "multiple cuts of one joined route consumed unique batch capacity");
                if(cap>=3){
                    check(seen[start.startKey].contains({3,9})&&seen[start.startKey].contains({9,3}),
                          "equal reduced costs incorrectly merged different ordered routes");
                    check(seen[start.startKey].contains({3})||seen[start.startKey].contains({9}),
                          "duplicate best-route cuts displaced the third distinct negative route");
                }
                if(cap==64)for(const auto& route:all)if(route.route.startKey==start.startKey)
                    check(seen[start.startKey].contains(route.route.customerSequence),"large unique batch omitted an independently enumerated negative route");
            }
            if(cap==3)check(p.statistics.joinDuplicateCandidates>0,"multiple-split fixture did not exercise sequence dedup");
        }
        // RouteOpt-like rc diversity is a SUPPLY heuristic, not route identity
        // or a pricing certificate. It must not leak into the EXACT rounds
        // above/below, which retain distinct equal-rc ordered routes.
        for(auto level:{PricingLevel::Light,PricingLevel::Heavy})for(bool early:{false,true}){
            auto h=o;h.level=level;h.bidirectionalHeuristics=true;
            h.heuristicEarlySupply=early;h.maxNegativeRoutesPerStart=3;
            h.heuristicTimeLimitSeconds=30;h.heuristicMaxLabels=10000;
            const auto priced=controller.price(d,h);audit(priced,all,d);
            check(priced.direction==PricingDirection::Bidirectional&&!priced.candidates.empty(),
                  "heuristic rc-diversity fixture did not produce bidirectional columns");
            check(priced.statistics.heuristicRcDuplicateCandidates>0,
                  "equal-rc fixture did not exercise heuristic rc diversity");
            heuristicRcDuplicates+=priced.statistics.heuristicRcDuplicateCandidates;
            std::map<int,std::vector<double>> costs;
            for(const auto& candidate:priced.candidates){
                auto& perStart=costs[candidate.route.startKey];
                for(double previous:perStart)check(std::abs(candidate.reducedCost-previous)>=RouteOpt::TOLERANCE,
                    "heuristic supplied two near-equal-rc columns from the same start");
                perStart.push_back(candidate.reducedCost);
                check(perStart.size()<=h.maxNegativeRoutesPerStart,"heuristic rc diversity exceeded per-start batch cap");
            }
            // Same controller/workspace, original duals and EXACT options:
            // recompute against the independent ordered-route universe.
            const auto exact=controller.price(d,o);
            check(exact.status==PricingStatus::Complete&&exact.starts.size()==2,
                  "EXACT failed after heuristic rc-diverse supply");
            check(exact.statistics.heuristicRcDuplicateCandidates==0,
                  "heuristic rc filtering remained enabled in EXACT pricing");
            for(const auto& start:exact.starts){double expected=1e100;
                for(const auto& route:all)if(route.route.startKey==start.startKey)expected=std::min(expected,reduced(route,d));
                check(start.hasFeasibleRoute&&start.minimumReducedCost&&std::abs(*start.minimumReducedCost-expected)<1e-8,
                      "heuristic rc-diversity changed subsequent exact minimum");
                std::set<std::vector<int>> orders;
                for(const auto& candidate:exact.candidates)if(candidate.route.startKey==start.startKey)
                    orders.insert(candidate.route.customerSequence);
                check(orders.contains({3,9})&&orders.contains({9,3}),
                      "heuristic rc diversity suppressed equal-rc distinct EXACT routes");
            }
        }
        // Candidate-free minima remain certificates: no negative route is not
        // the same as no feasible route. Reuse the workspace after every cap.
        auto nonnegative=d;for(auto& [id,value]:nonnegative.customers)value=0;
        nonnegative.externalStarts[3]=-2;
        const auto positive=controller.price(nonnegative,o);
        check(positive.status==PricingStatus::Complete&&positive.candidates.empty(),"positive-minimum round emitted negative evidence");
        for(const auto& start:positive.starts){double expected=1e100;
            for(const auto& route:all)if(route.route.startKey==start.startKey)expected=std::min(expected,reduced(route,nonnegative));
            check(start.minimumReducedCost&&std::abs(*start.minimumReducedCost-expected)<1e-8,
                  "unique negative batch contaminated nonnegative exact minimum");
        }
    }
    check(duplicates>0,"joined duplicate regression never exercised");
    check(heuristicRcDuplicates>0,"heuristic rc-diversity regression never exercised");
    std::cout<<"joined duplicate representations removed="<<duplicates
             <<" heuristic rc duplicates removed="<<heuristicRcDuplicates
             <<"; unique per-start batches, level-specific rc diversity, and independent EXACT minima checked\n";
}
void run(const std::string& name){
    if(name=="bidirectional_unique_batch"){bidirectionalUniqueBatch();return;}
    if(name=="bidirectional_partial"){bidirectionalPartial();return;}
    if(name=="early_batches"){earlyBatches();return;}
    if(name=="early_contexts"){earlyContexts();return;}
    auto s=sample();
    if(name=="random"){
        std::mt19937 rng(20261111);std::size_t candidates=0;
        for(int t=0;t<200;++t){s=sample();s.originStart.remainingCapacity=1+rng()%4;
            for(auto& c:s.customers){c.location={double(rng()%12),double(rng()%9)};c.demand=rng()%2;c.readyTime=rng()%5;c.dueDate=10+rng()%40;}
            for(auto& k:s.externalStarts){k.startTime=rng()%12;k.remainingCapacity=rng()%(unsigned(s.originStart.remainingCapacity)+1);}
            BranchContext ctx;ctx.nodeId=t%3;ctx.strategy=t%2?BranchStrategy::RyanFoster:BranchStrategy::StartDirectedArc;
            if(t%3==0)ctx.decisions.push_back(RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,9},t%2==0}),ctx.strategy=BranchStrategy::RyanFoster;
            else if(t%3==1)ctx.decisions.push_back(RfDecision{{RfElementKind::ExternalStart,3},{RfElementKind::Customer,17},t%2==0}),ctx.strategy=BranchStrategy::RyanFoster;
            else ctx.decisions.push_back(ArcDecision{{t%2?3:0,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,9}},t%2==0}),ctx.strategy=BranchStrategy::StartDirectedArc;
            auto all=universe(s,ctx);DVRP_PricingController controller(s,ctx);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}){auto d=duals(s,normalizeBranches(s,ctx),phase);for(auto& [id,v]:d.customers)v=double(int(rng()%31)-10);
                for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){
                    PricingOptions o;o.backend=backend;o.level=level;o.maxNegativeRoutesPerStart=16;o.heuristicTimeLimitSeconds=5;
                    auto p=controller.price(d,o);audit(p,all,d);candidates+=p.candidates.size();
                    o.level=PricingLevel::Exact;auto exact=controller.price(d,o);check(exact.status==PricingStatus::Complete,"exact after heuristic failed");
                    for(const auto& k:exact.starts){double best=1e100;for(const auto& r:all)if(r.route.startKey==k.startKey)best=std::min(best,reduced(r,d));
                        check(k.hasFeasibleRoute==(best<1e99),"exact route existence polluted");if(k.hasFeasibleRoute)check(std::abs(*k.minimumReducedCost-best)<1e-8,"exact minimum polluted");}
                }}
        }check(candidates>0,"no candidate coverage");std::cout<<"200 stages, 1600 heuristic + 1600 exact calls, candidates="<<candidates<<'\n';return;
    }
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        DVRP_PricingController controller(s);auto d=duals(s,{},RmpPhase::Cost);PricingOptions o;o.backend=backend;o.level=PricingLevel::Light;o.maxNegativeRoutesPerStart=16;
        if(name=="quotas"){
            o.heuristicMaxLabels=2;auto p=controller.price(d,o);check(p.status==PricingStatus::HeuristicLimit,"label quota not distinguished");check(!p.candidates.empty(),"soft quota discarded complete external witnesses");audit(p,universe(s,{}),d);
            o.heuristicTimeLimitSeconds=0;p=controller.price(d,o);check(p.status==PricingStatus::HeuristicLimit&&p.candidates.empty()&&p.starts.empty(),"zero soft budget certificate");
            o.level=PricingLevel::Exact;p=controller.price(d,o);check(p.status==PricingStatus::Complete&&!p.candidates.empty(),"empty heuristic suppressed true negatives");
            o.level=PricingLevel::Heavy;o.timeLimitSeconds=0;p=controller.price(d,o);check(p.status==PricingStatus::TimeLimit&&p.candidates.empty(),"hard time ignored");
            o.timeLimitSeconds=60;o.heuristicTimeLimitSeconds=10;o.maxLabels=1;p=controller.price(d,o);check(p.status==PricingStatus::ResourceLimit&&p.candidates.empty(),"hard resource ignored");
            o.maxLabels=200000;o.heuristicMaxLabels=5000;
            if(backend==PricingBackend::BucketGraph){o.maxGraphNodes=1;p=controller.price(d,o);check(p.status==PricingStatus::ResourceLimit&&p.candidates.empty(),"cached graph budget ignored");o.maxGraphNodes=100000;}
            o.level=PricingLevel::Exact;check(controller.price(d,o).status==PricingStatus::Complete,"failure polluted next call");
        }else if(name=="dominance"){
            using namespace PricingDetail;PreparedStage p(s);PricingStatistics stats;Budget b{Clock::now(),o};Work w(p,s.originStart,d,b,stats);
            Label a,c;a.vertex=c.vertex=1;a.rc=-5;c.rc=-3;a.time=20;c.time=10;a.load=2;c.load=1;a.visited.set(1);a.visited.set(2);c.visited.set(1);c.visited.set(3);
            check(w.dominates(a,c),"LIGHT did not relax resource/memory comparison");o.level=PricingLevel::Heavy;check(!w.dominates(a,c),"HEAVY ignored resources");a.time=5;a.load=0;check(w.dominates(a,c),"HEAVY did not relax visited inclusion");
            o.level=PricingLevel::Exact;check(!w.dominates(a,c),"EXACT relaxed memory");o.level=PricingLevel::Light;
            // Compile RF through the real context, rather than mutate one internal
            // mask after construction (other compiled fields must stay consistent).
            BranchContext rf{0,BranchStrategy::RyanFoster,{RfDecision{
                {RfElementKind::Customer,s.customers[1].id},{RfElementKind::Customer,s.customers[2].id},true}}};
            PreparedStage rp(s,rf);auto rd=d;rd.context=rp.context;
            Work rw(rp,s.originStart,rd,b,stats);check(!rw.dominates(a,c),"LIGHT discarded RF state");
        }else if(name=="isolation"){
            auto all=universe(s,{});for(int i=0;i<12;++i){o.level=i%2?PricingLevel::Light:PricingLevel::Heavy;d.phase=i%3?RmpPhase::Cost:RmpPhase::Feasibility;++d.modelRevision;o.bucketCount=i%2?4:25;audit(controller.price(d,o),all,d);}
            o.level=PricingLevel::Exact;check(controller.price(d,o).status==PricingStatus::Complete,"reset failed");
        }else throw std::runtime_error("unknown case");
    }
    if(name=="dominance") {
        sameBucketDominance();
        // LIGHT at B/C keeps the cheaper prefix through A, although it exhausts Q.
        // Thus A-B/A-C cost 3/2 in rc, while the omitted B-C route has rc=-5.
        StageProblem t;t.stageId=11;t.originStart={0,StartKind::Origin,0,{0,0},0,2};t.returnDepot={{0,0},100};
        t.customers={{1,{10,0},1,0,90,0},{2,{10,0},1,0,90,0},{3,{10,0},1,0,90,0}};
        auto d=duals(t,{},RmpPhase::Cost);d.customers={{1,5},{2,12},{3,13}};
        DVRP_PricingController controller(t);PricingOptions o;o.level=PricingLevel::Light;o.heuristicTimeLimitSeconds=10;
        auto h=controller.price(d,o);check(h.status==PricingStatus::HeuristicFinished&&h.candidates.empty()&&h.starts.empty(),"LIGHT missed-column counterexample changed");
        o.level=PricingLevel::Exact;auto e=controller.price(d,o);check(e.status==PricingStatus::Complete&&e.starts.size()==1&&!e.candidates.empty(),"EXACT failed after empty LIGHT");
        check(std::abs(*e.starts[0].minimumReducedCost+5)<1e-8,"counterexample exact rc");
        const auto all=universe(t,{});double best=1e100;for(const auto& r:all)best=std::min(best,reduced(r,d));check(std::abs(best+5)<1e-8,"counterexample oracle");
    }
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");run(argv[1]);std::cout<<"layered pricing passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
