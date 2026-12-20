// Independent original-ID segmented-floor oracle. No production cut transition,
// backward transform or join is used to compute the expected route coefficients.
#include "cut_test_support.hpp"
#include "bidirectional_internal.hpp"
#include <algorithm>
#include <iostream>
#include <numeric>
#include <tuple>
using namespace CutTest;
namespace {
namespace Cuts=RouteOpt::Cuts;
using namespace PricingDetail;
std::size_t calls{},witnesses{},transforms{},joins{},dominanceChecks{},removed{},fallbacks{},certificates{};
struct Expected {
    std::map<int,double> minima;
    std::map<std::pair<int,std::vector<int>>,std::pair<double,double>> routes;
    Expected(const StageProblem& s,const std::vector<EnumeratedRoute>& all,const RmpDuals& d) {
        minima[s.originStart.startKey]=INF;for(const auto& k:s.externalStarts)minima[k.startKey]=INF;
        for(const auto& r:all){const auto rc=mixedRc(r,d);minima.at(r.route.startKey)=std::min(minima.at(r.route.startKey),rc);
            routes.emplace(std::make_pair(r.route.startKey,r.route.customerSequence),std::make_pair(r.cost,rc));}
    }
};
void verify(const PricingResult& r,const Expected& e) {
    ++calls;check(r.status==PricingStatus::Complete,r.message);check(r.starts.size()==e.minima.size(),"missing arc-memory start");
    auto witness=[&](const PricedRoute& p){auto it=e.routes.find({p.route.startKey,p.route.customerSequence});
        check(it!=e.routes.end(),"arc-memory witness outside independent universe");close(p.cost,it->second.first);close(p.reducedCost,it->second.second);++witnesses;};
    for(const auto& k:r.starts){const double best=e.minima.at(k.startKey);check(k.hasFeasibleRoute==std::isfinite(best),"arc-memory route existence");
        if(std::isfinite(best)){check(k.minimumReducedCost && k.bestRoute,"missing arc-memory minimum");close(*k.minimumReducedCost,best);witness(*k.bestRoute);}
        else check(!k.minimumReducedCost && !k.bestRoute,"infeasible arc-memory start has evidence");}
    for(const auto& p:r.candidates){check(p.reducedCost<-1e-5,"nonnegative arc-memory candidate");witness(p);}
    removed+=r.statistics.safeArcsRemoved;fallbacks+=r.statistics.safeArcFallbacks;certificates+=r.statistics.safeArcCertificates;
}
StageProblem five() {
    auto s=sample();while(s.customers.size()<5){const int i=int(s.customers.size());s.customers.push_back({101+13*i,{double(i),double(i%2)},1,0,80,0});}
    return s;
}
std::shared_ptr<const CutState> memoryCuts(const std::shared_ptr<const StageData>& data,int variant,bool rcc=true,bool mixed=true) {
    Cuts::CutId id=1;auto node=rcc?appendRccCuts(data,{},allSets(data->stage),id):nullptr;
    node=appendLmSrcCuts(data,node,rank1Specs(data->stage,variant),id);
    auto next=std::make_shared<CutState>(*node);next->revision+=1+variant;
    for(auto& c:next->definitions)if(c.family==Cuts::CutFamily::LmSrc && (!mixed || c.id%3)) {
        c.memoryMode=Cuts::LmMemoryMode::Arc;c.memory.clear();
        for(int i=1;i<=data->n();++i)for(int j=i;j<=data->n();++j)
            if(variant%5==1 || (variant%5!=0 && (i*17+j*7+variant+int(c.id))%4))c.arcMemory.emplace_back(i,j);
    }
    validateCutState(*next,*data);return next;
}
RmpDuals duals(const StageProblem& s,const BranchContext& context,const std::shared_ptr<const NgState>& ng,
              const std::shared_ptr<const CutState>& cuts,int variant,RmpPhase phase=RmpPhase::Cost) {
    RmpDuals d;d.stageId=s.stageId;d.context=context;d.phase=phase;d.ng=ng;d.cuts=cuts;
    d.stamp={31,ng?ng->revision:0,cuts?cuts->revision:0};
    for(const auto& c:s.customers)d.customers[c.id]=double((c.id*7+variant)%31)-8;
    for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double((k.startKey+variant)%13)-4;
    if(ng)for(const auto& a:ngBranchRows(context))d.branches[a]=double(variant%7)-3.25;
    if(cuts)for(const auto& c:cuts->definitions)d.cutDuals[c.id]=variant%4?-double(1+c.id%5):-1e-10;
    return d;
}
void exercise(const StageProblem& s,int variant,bool thorough) {
    const auto data=std::make_shared<const StageData>(s);const auto cuts=memoryCuts(data,variant);
    const auto elementary=enumerateStage(s);
    for(auto strategy:strategies) {
        BranchContext context{19,strategy,{}};const auto arcs=candidates(elementary,strategy);
        if(variant%3 && !arcs.empty()){auto a=arcs[variant%arcs.size()];a.use=variant%2;context.decisions.push_back(a);}
        context=normalizeBranches(s,context);
        for(bool relaxed:{false,true}) {
            const auto ng=relaxed?makeNgState(data,1+variant%2):nullptr;
            const auto all=universe(s,context,ng);DVRP_PricingController engine(data,context);engine.bindNg(ng);engine.bindCuts(cuts);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
                const auto d=duals(s,context,ng,cuts,variant,phase);const Expected expected(s,all,d);
                for(auto backend:backends) {
                    PricingOptions o;o.backend=backend;o.bucketCount=1+variant%7;o.maxNegativeRoutesPerStart=16;o.balanceBidirectional=false;
                    verify(engine.price(d,o),expected);o.direction=PricingDirection::Bidirectional;
                    const auto splits=thorough?std::vector<double>{0.,.3,.5,1.}:std::vector<double>{double(variant%5)/4};
                    for(double split:splits)for(bool share:{false,true}){o.meetingFraction=split;o.shareBackwardLabels=share;verify(engine.price(d,o),expected);}
                }
            }
        }
    }
}
void fixtures() {
    auto s=five();exercise(s,0,true);exercise(s,1,true);exercise(s,2,true);
    // Equal numeric keys do not give a customer the identity of a source.
    s.customers.front().id=s.externalStarts.front().startKey;exercise(s,3,true);
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;}
    for(auto& k:s.externalStarts){k.location={0,0};k.remainingCapacity=0;k.startTime=80;}
    exercise(s,4,true);
    // Hand-check the decisive C->C boundary, using an empty Arc memory.
    auto data=std::make_shared<const StageData>(s);const auto cuts=memoryCuts(data,0,false,false);
    const auto& c=*std::find_if(cuts->definitions.begin(),cuts->definitions.end(),[](const auto& cut){return cut.customers.size()==3;});
    StageRoute route{s.originStart.startKey,{s.customers[c.customers[0]-1].id,s.customers[c.customers[1]-1].id}};
    check(oracleCut(route,*cuts,c)==0,"missing C-to-C arc memory should split the two weights");
}
void random() {
    std::mt19937 rng(20261202);
    for(int trial=0;trial<16;++trial){auto s=randomStage(rng,trial);
        while(s.customers.size()<5){const int i=int(s.customers.size());s.customers.push_back({301+i*13,{double(rng()%11),double(rng()%7)},1,0,90,0});}
        try{exercise(s,trial,false);}catch(const std::exception& e){save(s,trial,e.what(),20261202);throw;}}
}
std::vector<int> original(const StageProblem& s,const std::vector<int>& local) {
    std::vector<int> result;for(int j:local)result.push_back(s.customers.at(j-1).id);return result;
}
// Independent first/last segment residues, formed from sets of ORIGINAL IDs.
int segmentResidue(const StageRoute& r,const CutState& state,const Cuts::CutDefinition& c,bool first) {
    std::map<int,int> weights;std::set<int> nodes;std::set<std::pair<int,int>> edges;
    for(std::size_t j=0;j<c.customers.size();++j)weights[state.data->stage.customers.at(c.customers[j]-1).id]=c.multipliers.empty()?1:c.multipliers[j];
    for(int j:c.memory)nodes.insert(state.data->stage.customers.at(j-1).id);
    for(auto [a,b]:c.arcMemory){a=state.data->stage.customers.at(a-1).id;b=state.data->stage.customers.at(b-1).id;if(a>b)std::swap(a,b);edges.emplace(a,b);}
    int sum=0,previous=0;bool havePrevious=false;
    for(int j:r.customerSequence) {
        bool split=c.memoryMode==Cuts::LmMemoryMode::Node?!nodes.contains(j):false;
        if(c.memoryMode==Cuts::LmMemoryMode::Arc && havePrevious){auto edge=std::minmax(previous,j);split=!edges.contains({edge.first,edge.second});}
        if(split){if(first)return sum%c.denominator;sum=0;}
        if(c.memoryMode==Cuts::LmMemoryMode::Arc || nodes.contains(j))sum+=weights[j];
        previous=j;havePrevious=true;
    }
    return sum%c.denominator;
}
void transformAudit(bool relaxed) {
    auto s=five();for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;c.readyTime=0;c.dueDate=90;}
    s.originStart.location={0,0};s.originStart.remainingCapacity=3;s.externalStarts.clear();
    auto data=std::make_shared<const StageData>(s);const auto cuts=memoryCuts(data,3,false,true);
    PreparedStage prepared(data,{});prepared.cuts=cuts;prepared.ng=relaxed?makeNgState(data,1):nullptr;
    auto d=duals(s,{},prepared.ng,cuts,3);for(auto& [id,value]:d.customers)value=0;
    PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;
    Work w(prepared,s.originStart,d,budget,stats);
    const auto& plan=w.costs.rank1;
    check(plan.rules.size()==cuts->definitions.size(),"nonzero dual lost from prepared Rank-1 slots");
    for(std::size_t p=0;p<w.labels.size();++p)for(int j=1;j<=data->n();++j)if(auto next=w.extend(p,j))w.retain(*next);
    SearchWorkspace storage;BackwardSearch b(w,storage,0,0);
    for(std::size_t p=0;p<b.labels.size();++p)for(int j=1;j<=data->n();++j)if(auto next=b.extend(p,j))b.retain(*next);
    std::vector<std::vector<int>> front(w.labels.size()),back(b.labels.size());
    std::map<std::vector<int>,std::size_t> fi{{{},0}},bi{{{},0}};
    for(std::size_t p=1;p<w.labels.size();++p){front[p]=front[w.labels[p].predecessor];front[p].push_back(w.labels[p].vertex);fi.emplace(front[p],p);}
    for(std::size_t p=1;p<b.labels.size();++p){back[p]={b.labels[p].vertex};const auto& tail=back[b.labels[p].predecessor];back[p].insert(back[p].end(),tail.begin(),tail.end());bi.emplace(back[p],p);}
    bool sawRemappedSlot=false;
    auto audit=[&](const auto& sequences,const auto& labels,bool reverse) {
        const auto& mem=reverse?storage:w.workspace;
        for(std::size_t p=0;p<labels.size();++p){const StageRoute route{s.originStart.startKey,original(s,sequences[p])};double rc=0;
            const auto& l=labels[p];std::set<std::size_t> active;
            // The sparse list is vertex-local. Compare with the independent
            // original-ID floor oracle in global rule order, in both directions.
            const auto& v=plan.vertices.at(l.vertex);
            for(std::size_t k=0;k<l.lmCount;++k) {
                const auto local=mem.lmActive.at(l.lmBegin+k);
                const auto global=v.global.at(local);
                check(v.local.at(global)==local,"active residue mapping is not invertible");
                check(v.penalties.at(local)==plan.rules.at(global).penalty,"wrong local compensation");
                sawRemappedSlot|=local!=global;
                active.insert(global);
            }
            check(active.size()==l.lmCount,"duplicate active residue slot");
            for(std::size_t c=0;c<plan.rules.size();++c){const auto& cut=cuts->definitions.at(plan.rules[c].definition);rc-=d.cutDuals.at(cut.id)*oracleCut(route,*cuts,cut);
                const int expected=segmentResidue(route,*cuts,cut,reverse);
                check(expected==plan.residue(mem,l,c),"arc/node segment residue differs");
                check(active.contains(c)==(expected!=0),"arc/node sparse active set differs");++transforms;}
            close(labels[p].rc,rc,"directional label cut cost differs from independent floor");}
    };audit(front,w.labels,false);audit(back,b.labels,true);
    check(sawRemappedSlot,"arc/node fixture did not exercise differing local and global slots");
    for(const auto& [sequence,p]:fi)for(std::size_t split=0;split<=sequence.size();++split) {
        const std::vector<int> prefix(sequence.begin(),sequence.begin()+split),suffix(sequence.begin()+split,sequence.end());
        const auto& f=w.labels[fi.at(prefix)];const auto& tail=b.labels[bi.at(suffix)];double rc=f.rc+tail.rc;
        check(plan.concatenate(rc,w.labels[p].rc,w.workspace,f,storage,tail),"equal-cost witness pruned");
        close(rc,w.labels[p].rc,"prefix/bridge/suffix transform differs");
        if(rc>f.rc+tail.rc) {
            double lower=f.rc+tail.rc;
            check(!plan.concatenate(lower,rc-.5,w.workspace,f,storage,tail),"carry cutoff ignored");
        }
        ++joins;
    }
    // The same one-carry compensation is required in both directions. Test all
    // residue pairs for every active weighted template without other resource differences.
    for(std::size_t cut=0;cut<plan.rules.size();++cut) {
        const auto& rule=plan.rules[cut];
        Label a,c;a.vertex=c.vertex=cuts->definitions.at(rule.definition).customers.front();
        const auto& v=plan.vertices.at(a.vertex);
        c.lmState=v.initial.size();c.lmBegin=1;
        for(int x=0;x<rule.denominator;++x)for(int y=0;y<rule.denominator;++y){
            a.lmCount=x!=0;c.lmCount=y!=0;
            for(auto* mem:{&w.workspace,&storage}) {
                mem->lmStates.assign(2*c.lmState,0);
                mem->lmActive.assign(2,v.local.at(cut));
                mem->lmStates.at(v.local.at(cut))=static_cast<unsigned char>(x);
                mem->lmStates.at(c.lmState+v.local.at(cut))=static_cast<unsigned char>(y);
            }
            a.rc=0;c.rc=x>y?rule.penalty:0;
            check(w.dominates(a,c)&&b.dominates(a,c),"valid arc-memory compensated dominance rejected");++dominanceChecks;
            if(x>y){c.rc-=.01;check(!w.dominates(a,c)&&!b.dominates(a,c),"arc-memory compensation omitted");++dominanceChecks;}
        }
    }
}
void multiwordMemory() {
    // >128 nonzero slots at customer 1. Route 1->2->19 tests an unweighted
    // intermediate endpoint, reversed edge lookup and a tiny final carry.
    auto s=sample();s.externalStarts.clear();s.customers.clear();
    for(int i=1;i<=20;++i)s.customers.push_back({i,{0,0},1,0,90,0});
    auto data=std::make_shared<const StageData>(s);
    std::vector<Cuts::LmSrcSpec> specs;
    for(int i=3;i<19;++i)for(int j=i+1;j<=19;++j) {
        auto& spec=specs.emplace_back();spec.customers={1,i,j};spec.memoryMode=Cuts::LmMemoryMode::Arc;
        spec.arcMemory={{2,1}};
        if(i%2==0)spec.arcMemory.emplace_back(19,2);
    }
    Cuts::CutId next=1;const auto cuts=appendLmSrcCuts(data,{},specs,next);
    auto d=duals(s,{},nullptr,cuts,1);
    for(auto& [id,x]:d.customers)x=0;
    for(auto& [id,x]:d.cutDuals)x=-1.;
    d.cutDuals.begin()->second=0;d.cutDuals.rbegin()->second=-1e-10;
    PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;
    PreparedStage prepared(data,{});prepared.cuts=cuts;
    Work w(prepared,s.originStart,d,budget,stats);
    const auto& plan=w.costs.rank1;
    const auto first=w.retain(w.extend(0,1).value());
    check(w.labels[first].lmCount==135 && plan.rules.size()==135,"multiword slot count");
    check(w.extend(first,20)->lmCount==0,"leaving all memory did not reset trial");
    const auto middle=w.retain(w.extend(first,2).value());
    const auto full=w.retain(w.extend(middle,19).value());
    SearchWorkspace mem;BackwardSearch back(w,mem,3,0);
    const auto last=back.retain(back.extend(0,19).value());
    double joined=0;
    check(plan.concatenate(joined,INF,w.workspace,w.labels[middle],mem,back.labels[last]),"multiword join rejected");
    // Carries for i=4,6,...,18; the last one has magnitude 1e-10.
    check(w.labels[full].rc==7.+1e-10 && joined==w.labels[full].rc,"multiword arc or tiny dual lost");
}
void transformsCase(){transformAudit(false);transformAudit(true);multiwordMemory();check(transforms>1000&&joins>1000&&dominanceChecks>100,"transform coverage did not execute");}
void compareBackward(const PricingResult& a,const PricingResult& b) {
    auto same=[](const PricedRoute& x,const PricedRoute& y) {
        return x.route.startKey==y.route.startKey && x.route.customerSequence==y.route.customerSequence &&
               x.cost==y.cost && x.reducedCost==y.reducedCost;
    };
    check(a.status==b.status && a.cutTimedOutStart==b.cutTimedOutStart && a.starts.size()==b.starts.size() &&
          std::equal(a.candidates.begin(),a.candidates.end(),b.candidates.begin(),b.candidates.end(),same),
          "backward cache changed status or ordered candidates");
    for(std::size_t i=0;i<a.starts.size();++i) {
        const auto& x=a.starts[i];const auto& y=b.starts[i];
        check(x.startKey==y.startKey && x.hasFeasibleRoute==y.hasFeasibleRoute && x.minimumReducedCost==y.minimumReducedCost &&
              bool(x.bestRoute)==bool(y.bestRoute) && (!x.bestRoute || same(*x.bestRoute,*y.bestRoute)),
              "backward cache changed minimum or witness");
    }
    auto work=[](const PricingStatistics& s) {
        return std::tie(s.forwardLabels,s.backwardLabels,s.backwardGroups,s.backwardReuseStarts,s.extendedLabels,
                        s.dominanceChecks,s.joinChecks,s.feasibleJoins,s.meetingPoint,s.heuristicBackwardSoftStops,
                        s.heuristicForwardSoftStops,s.heuristicJoinSoftStops);
    };
    check(work(a.statistics)==work(b.statistics),"backward cache changed logical work");
}
void backwardCache(const std::shared_ptr<const StageData>& data,RmpDuals d,const Expected& expected) {
    constexpr auto bytes=PricingOptions::backwardCacheLimit;
    PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;
    o.bidirectionalHeuristics=o.routeoptSupply=o.frontierJoins=o.bidirectionalBucketBounds=true;
    o.meetingFraction=.025;o.balanceBidirectional=false;o.maxNegativeRoutesPerStart=16;o.heuristicTimeLimitSeconds=30;
    auto price=[&](std::size_t capacity) {
        // Identical cold start: no opposing seeds or inherited traversal from the other arm.
        DVRP_PricingController p(data);p.bindCuts(d.cuts);p.bindNg(d.ng);
        o.backwardCacheBytes=capacity;return p.price(d,o);
    };
    for(auto level:{PricingLevel::Light,PricingLevel::Heavy,PricingLevel::Exact}) {
        o.level=level;
        const auto base=price(0),cached=price(bytes),small=price(1);
        compareBackward(base,cached);compareBackward(base,small);
        if(level==PricingLevel::Exact)verify(cached,expected);
        else check(cached.status==PricingStatus::HeuristicFinished && cached.starts.empty(),"heuristic proof leak");
        check(!base.statistics.backwardCacheHits && !base.statistics.backwardCacheFallbacks &&
              cached.statistics.backwardCacheHits && cached.statistics.backwardCacheSkippedArcs &&
              !cached.statistics.backwardCacheFallbacks && small.statistics.backwardCacheFallbacks &&
              !small.statistics.backwardCacheHits,"backward cache hit or memory fallback not exercised");
    }
    o.level=PricingLevel::Heavy;o.heuristicMaxLabels=6;
    const auto soft=price(bytes);compareBackward(price(0),soft);
    check(soft.status==PricingStatus::HeuristicLimit && soft.starts.empty() &&
          soft.statistics.heuristicBackwardSoftStops,"backward soft quota bypassed");
    o.level=PricingLevel::Exact;o.cutDirectionByStart={{42,0.}};
    const auto stopped=price(bytes);
    check(stopped.status==PricingStatus::TimeLimit && stopped.cutTimedOutStart==42 &&
          stopped.starts.empty() && stopped.candidates.empty(),"cached directional timeout leaked evidence");
    o.timeLimitSeconds=0.;
    const auto hard=price(bytes);
    check(hard.status==PricingStatus::TimeLimit && !hard.cutTimedOutStart &&
          hard.starts.empty() && hard.candidates.empty(),"cached hard deadline charged to a start");
    // Distinct capacity prices change physical edge prices even with identical travel data.
    o.timeLimitSeconds=60.;o.cutDirectionByStart.clear();d.relaxCapacity=true;d.capacityDuals={{3,-1.},{42,-2.}};
    const auto isolated=price(bytes);compareBackward(price(0),isolated);
    check(isolated.status==PricingStatus::Complete && isolated.statistics.backwardGroups==3 &&
          !isolated.statistics.backwardCacheHits,"reused backward edge prices across different capacity duals");
    d.capacityDuals.at(42)=-1.;
    const auto compatible=price(bytes);compareBackward(price(0),compatible);
    check(compatible.status==PricingStatus::Complete && compatible.statistics.backwardCacheHits,
          "compatible external prices did not reuse physical edges");
}
void perStartPricing() {
    // Same locations, different keys (3 is also a customer ID). The same
    // route 3->11->5 must cost one carry more at O than at 42.
    auto s=sample();s.customers.push_back({11,{0,0},1,0,90,1});
    for(auto& c:s.customers){c.location={0,0};c.serviceTime=1;}
    for(auto& k:s.externalStarts){k.location={0,0};k.remainingCapacity=3;}
    const auto data=std::make_shared<const StageData>(s);
    DVRP_PricingController engine(data);
    for(bool differentNode:{false,true}) {
        Cuts::LmSrcSpec spec;spec.customers={3,5,8};
        spec.byStart[0]={Cuts::LmMemoryMode::Node,{3,5,8,11},{}};
        spec.byStart[3]=spec.byStart[0];
        if(differentNode)spec.byStart[3].memory.pop_back();
        spec.byStart[42]={Cuts::LmMemoryMode::Arc,{},{{3,5},{3,8},{5,8},{5,11}}};
        Cuts::CutId next=1;const auto cuts=appendLmSrcCuts(data,{},{spec},next);
        engine.bindCuts(cuts);
        for(bool relaxed:{false,true}) {
            const auto ng=relaxed?makeNgState(data,1):nullptr;engine.bindNg(ng);
            auto d=duals(s,{},ng,cuts,1);
            d.customers={{3,20.},{5,18.},{8,1.},{11,10.}};
            d.externalStarts={{3,0.},{42,0.}};d.cutDuals.begin()->second=-12.;
            const auto all=universe(s,{},ng);
            // Oracle uses only original IDs and the specified rule, not the
            // compiled cut or its key projection. Every visit except 11 weighs 1/2.
            auto expected=[&] {
                Expected e(s,{},d);
                for(const auto& r:all) {
                    const int key=r.route.startKey;
                    int previous=0,segment=0,value=0;
                    for(int id:r.route.customerSequence) {
                        const bool split=key==42?
                            ((previous==11 && id!=5) || (id==11 && previous!=5)):
                            (key==3 && differentNode && id==11);
                        if(split){value+=segment/2;segment=0;}
                        segment+=id!=11;previous=id;
                    }
                    const double rc=NgOracle::rc(r,d)-(value+segment/2)*d.cutDuals.begin()->second;
                    e.minima.at(key)=std::min(e.minima.at(key),rc);
                    e.routes[{key,r.route.customerSequence}]={r.cost,rc};
                }
                return e;
            };
            const auto e=expected();
            close(e.routes.at({0,{3,11,5}}).second,-36.);
            close(e.routes.at({42,{3,11,5}}).second,-48.);
            if(relaxed)close(e.routes.at({42,{3,11,3}}).second,-50.);
            backwardCache(data,d,e);
            PricingOptions o;o.backend=PricingBackend::BucketGraph;o.maxNegativeRoutesPerStart=16;
            verify(engine.price(d,o),e);
            o.direction=PricingDirection::Bidirectional;o.balanceBidirectional=false;o.bidirectionalBucketBounds=true;
            for(bool aligned:{false,true})for(bool share:{false,true}) {
                o.routeoptSupply=o.frontierJoins=aligned;o.shareBackwardLabels=share;
                o.splitResource=aligned?BidirectionalSplitResource::Capacity:BidirectionalSplitResource::Time;
                o.meetingFraction=aligned?.5:.025;
                const auto result=engine.price(d,o);verify(result,e);
                check(result.statistics.backwardGroups==(share && !differentNode?2:3),"incompatible backward plans shared");
            }
            d.cutDuals.begin()->second=0.;
            const auto free=engine.price(d,o);verify(free,expected());
            check(free.statistics.backwardGroups==1,"zero-priced rows split backward plans");
            d.cutDuals.begin()->second=-12.;
            for(int key:{0,3,42}) {
                o.cutDirectionByStart={{key,0.}};
                const auto interrupted=engine.price(d,o);
                check(interrupted.status==PricingStatus::TimeLimit && interrupted.cutTimedOutStart==key &&
                      interrupted.starts.empty() && interrupted.candidates.empty(),"wrong directional timeout attribution");
            }
            o.timeLimitSeconds=0.;
            const auto hard=engine.price(d,o);
            check(hard.status==PricingStatus::TimeLimit && !hard.cutTimedOutStart,"hard deadline charged to a start");
            o.timeLimitSeconds=60.;o.cutDirectionByStart.clear();verify(engine.price(d,o),e);
        }
    }
}
void backwardCacheCapacity() {
    // Identical geometry; different strict capacities must not share a row.
    // The last two plans have enough work to exhaust one page mid-search.
    auto s=sample();
    for(int i=11;i<=17;++i)s.customers.push_back({i,{0,0},1,0,90,1});
    for(auto& c:s.customers){c.location={0,0};c.serviceTime=1;}
    s.originStart.remainingCapacity=10;
    s.externalStarts[0].remainingCapacity=8;s.externalStarts[1].remainingCapacity=9;
    for(bool compatible:{false,true}) {
        if(compatible)s.externalStarts[0].remainingCapacity=9;
        const auto data=std::make_shared<const StageData>(s);
        Cuts::LmSrcSpec spec;spec.customers={3,5,8};
        spec.byStart[0]={Cuts::LmMemoryMode::Node,{3,5,8},{}};
        spec.byStart[3]={Cuts::LmMemoryMode::Node,{3,5,8,11},{}};
        spec.byStart[42]={Cuts::LmMemoryMode::Node,{3,5,8,12},{}};
        Cuts::CutId next=1;const auto cuts=appendLmSrcCuts(data,{},{spec},next);
        auto d=duals(s,{},nullptr,cuts,1);
        for(auto& [id,v]:d.customers)v=20.;
        auto price=[&](std::size_t bytes) {
            DVRP_PricingController p(data);p.bindCuts(cuts);
            PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;
            o.routeoptSupply=o.frontierJoins=true;o.backwardCacheBytes=bytes;
            return p.price(d,o);
        };
        const auto original=price(0),limited=price(BackwardCache::pageBytes),cached=price(PricingOptions::backwardCacheLimit);
        check(original.status==PricingStatus::Complete && original.statistics.backwardGroups==3,"strict group fixture");
        compareBackward(original,limited);compareBackward(original,cached);
        check(limited.statistics.backwardCacheFallbacks==std::size_t(compatible) &&
              bool(cached.statistics.backwardCacheHits)==compatible,"strict capacity isolation / mid-row budget fallback");
    }
}
void isolation() {
    perStartPricing();
    backwardCacheCapacity();
    const auto s=five();auto data=std::make_shared<const StageData>(s);const auto first=memoryCuts(data,1),second=memoryCuts(data,0),third=memoryCuts(data,3);
    DVRP_PricingController p(data);PricingOptions o;o.backend=PricingBackend::BucketGraph;o.direction=PricingDirection::Bidirectional;o.balanceBidirectional=false;
    std::size_t hit=0;
    for(const auto& cuts:{first,second,third,first})for(bool relaxed:{false,true}) {
        auto ng=relaxed?makeNgState(data,1):nullptr;p.bindNg(ng);p.bindCuts(cuts);
        BranchContext ctx{71,BranchStrategy::StartDirectedArc,{}};
        if(relaxed)ctx.decisions.push_back(ArcDecision{{s.externalStarts.front().startKey,C(s.customers[0].id),C(s.customers[1].id)},false});
        ctx=normalizeBranches(s,ctx);p.bindContext(ctx);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(int prices:{0,1,2}) {
            auto d=duals(s,ctx,ng,cuts,prices,phase);if(prices==1)for(auto& [id,v]:d.cutDuals)v=0;
            o.cacheBucketGraph=prices!=2;o.bucketCount=prices==2?3:7;
            const auto r=p.price(d,o);verify(r,Expected(s,universe(s,ctx,ng),d));hit+=r.statistics.graphCacheHits;
            auto stale=d;stale.cuts=cuts==first?second:first;stale.stamp.cutRevision=stale.cuts->revision;
            const auto rejected=p.price(stale,o);check(rejected.status==PricingStatus::Error&&rejected.starts.empty()&&rejected.candidates.empty(),"stale arc memory accepted");
        }
    }
    check(hit>0,"arc memory revisions did not reuse physical topology");
    p.bindCuts(first);p.bindNg({});p.bindContext({});auto d=duals(s,{},nullptr,first,3);o.cacheBucketGraph=true;o.bucketCount=7;
    auto good=p.price(d,o);verify(good,Expected(s,universe(s,{},nullptr),d));
    o.maxGraphNodes=0;auto stop=p.price(d,o);check(stop.status==PricingStatus::ResourceLimit&&stop.starts.empty()&&stop.candidates.empty(),"arc graph budget proof leak");
    o.maxGraphNodes=100000;o.maxLabels=0;stop=p.price(d,o);check(stop.status==PricingStatus::ResourceLimit&&stop.starts.empty()&&stop.candidates.empty(),"arc label budget proof leak");
    o.maxLabels=200000;o.timeLimitSeconds=0;stop=p.price(d,o);check(stop.status==PricingStatus::TimeLimit&&stop.starts.empty()&&stop.candidates.empty(),"arc time proof leak");
    o.timeLimitSeconds=60;verify(p.price(d,o),Expected(s,universe(s,{},nullptr),d));
    p.bindCuts({});d=duals(s,{},nullptr,nullptr,3);verify(p.price(d,o),Expected(s,universe(s,{},nullptr),d));
}
void safeArcs() {
    auto s=sample();s.externalStarts.clear();s.originStart.location={0,0};s.originStart.remainingCapacity=3;
    s.returnDepot.location={0,0};s.returnDepot.deadline=100;
    s.customers={{3,{10,0},1,0,90,0},{5,{-10,0},1,0,90,0},{8,{10,0},1,0,10,20}};
    auto data=std::make_shared<const StageData>(s);const auto cuts=memoryCuts(data,2,false,false);
    auto d=duals(s,{},nullptr,cuts,3);for(auto& [id,value]:d.customers)value=id==8?20.:0.;
    const Expected expected(s,universe(s,{},nullptr),d);DVRP_PricingController p(data);p.bindCuts(cuts);
    for(auto direction:{PricingDirection::Forward,PricingDirection::Bidirectional})for(bool enabled:{false,true})for(bool jump:{false,true}) {
        PricingOptions o;o.backend=PricingBackend::BucketGraph;o.bucketCount=10;o.direction=direction;o.balanceBidirectional=false;
        o.safeArcs.enabled=enabled;o.safeArcs.jumpArcs=jump;o.incumbentRouteCost=40;
        verify(p.price(d,o),expected);
    }
    check(removed>0&&certificates+fallbacks>0,"A06/Arc compatibility did not use a reduced graph");
}
}
int main(int argc,char** argv){try{check(argc==2,"arc memory pricing case required");const std::string mode=argv[1];
    if(mode=="fixtures")fixtures();else if(mode=="random")random();else if(mode=="transforms")transformsCase();
    else if(mode=="isolation")isolation();else if(mode=="safe_arcs")safeArcs();else throw std::runtime_error("unknown arc memory pricing case");
    std::cout<<"PASS arc-memory pricing "<<mode<<" calls="<<calls<<" witnesses="<<witnesses<<" transforms="<<transforms<<" joins="<<joins
        <<" dominance="<<dominanceChecks<<" removed="<<removed<<" certificates="<<certificates<<" fallbacks="<<fallbacks<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
