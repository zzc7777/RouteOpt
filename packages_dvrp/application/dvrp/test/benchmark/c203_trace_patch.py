"""Observation-only patches, applied exclusively to a frozen build/ source copy.

Original implementation copyright RouteOpt contributors, GPL-3.0. No changes
to propagation, dominance, candidate thresholds or stopping conditions.
"""
import difflib
from pathlib import Path

HEADER = r'''#pragma once
#include <chrono>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <filesystem>
#include <cmath>
#include <map>
#include <vector>
#include <string>
#include <stdexcept>
#include <utility>
namespace C203Trace {
inline const auto epoch=std::chrono::steady_clock::now();
inline double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now()-epoch).count();}
inline unsigned long long serial=0,current=0,joins=0,extensions=0;
inline const char* engine="unknown";
inline double nextProgress=5;
inline std::function<void()> progress;
inline unsigned replayCount=0;
inline int capturedRank1[2]{};
// Root-only, at most one snapshot for each memory mode. The solver never reads these files.
template<class Data,class Lp,class Columns,class Views,class Opt,class Budget>
inline void rank1(const Data& d,const Lp& lp,const Columns& columns,const Views& views,
                  const Opt& o,const Budget& budget){
    const int mode=int(o.memoryMode),n=d.n();
    if(mode<0 || mode>1 || capturedRank1[mode]>=(mode?1:2) || !lp.context.decisions.empty())return;
    std::ofstream f(mode?"rank1-arc.txt":(capturedRank1[mode]?"rank1-node-next.txt":"rank1-node.txt"));
    f.exceptions(std::ios::badbit|std::ios::failbit);
    f<<std::setprecision(17)<<n<<' '<<views.size()<<'\n';
    for(int i=0;i<=n;++i){
        for(int j=0;j<=n;++j)f<<(i?(j?d.distances.at(i).at(j):d.distances.at(i).at(n+1)):
            (j?d.sourceDistances.at(d.stage.originStart.startKey).at(j):0.))<<' ';
        f<<'\n';
    }
    auto seq=[&](const auto& v){f<<v.size();for(auto i:v)f<<' '<<i;f<<'\n';};
    for(std::size_t j=0;j<views.size();++j){
        f<<columns[j].route.startKey<<' '<<views[j].weight<<' ';seq(views[j].customers);
    }
    f<<"RANK1_V1 "<<mode<<' '<<o.maxBaseSize<<' '<<o.maxCandidates<<' '<<o.maxUpdates<<' '
     <<o.maxActiveCuts<<' '<<o.maxStatesPerCustomer<<' '<<o.smallFamilyUpdates<<' '<<o.balancedSelection<<' '
     <<o.maxMemory<<' '<<o.maxArcMemory<<' '<<o.optimizeMemory<<' '<<o.violationTolerance<<' '
     <<o.supportTolerance<<' '<<budget.maxWork<<'\n';
    f<<(lp.cuts?lp.cuts->definitions.size():0)<<'\n';
    if(lp.cuts)for(const auto& c:lp.cuts->definitions){
        f<<c.id<<' '<<int(c.family)<<' '<<c.rhs<<' '<<c.denominator<<' '<<int(c.memoryMode)<<' '<<c.requiredForFeasibility<<'\n';
        seq(c.customers);seq(c.multipliers);seq(c.memory);f<<c.arcMemory.size();
        for(auto [a,b]:c.arcMemory)f<<' '<<a<<' '<<b;
        f<<'\n';
    }
    f<<lp.stageId<<' '<<lp.modelRevision<<' '<<lp.objective.value_or(0)<<' '<<int(lp.phase)<<' '
     <<lp.context.nodeId<<' '<<int(lp.context.strategy)<<" 0 "<<lp.stamp.modelGeneration<<' '
     <<lp.stamp.cutRevision<<' '<<lp.stamp.ngRevision<<' '<<lp.relaxCapacity<<'\n';
    for(const auto& c:d.stage.customers)f<<c.id<<' ';
    f<<'\n'<<d.stage.externalStarts.size()+1<<'\n';
    auto start=[&](const auto& s){f<<s.startKey<<' '<<s.locationCustomerId<<' '<<s.startTime<<' '<<s.remainingCapacity<<'\n';};
    start(d.stage.originStart);for(const auto& s:d.stage.externalStarts)start(s);
    f<<(lp.ng?lp.ng->neighborhoods.size():0)<<'\n';
    if(lp.ng)for(const auto& bits:lp.ng->neighborhoods)f<<bits.to_string()<<'\n';
    f.close();++capturedRank1[mode];
}
inline long long treeNode=-1;
inline double treeDepth=-1,integerSource=101;
inline unsigned long long witnessSerial=0;
inline std::map<std::pair<int,long long>,double> seenUpper;
template<class Stage,class Dual,class Options>
inline void replayInput(std::ostream& f,int version,const Stage& s,const Dual& d,const Options& o) {
    f<<std::setprecision(17)<<"DVRP_REPLAY "<<version<<'\n'<<s.stageId<<' '<<std::quoted(s.instanceName)<<' '
     <<s.currentTime<<' '<<s.fixedCostAfterTau<<' '<<s.returnDepot.location.x<<' '<<s.returnDepot.location.y<<' '
     <<s.returnDepot.deadline<<' '<<s.customers.size()<<' '<<s.externalStarts.size()<<'\n';
    auto start=[&](const auto& k){f<<k.startKey<<' '<<int(k.kind)<<' '<<k.locationCustomerId<<' '
        <<k.location.x<<' '<<k.location.y<<' '<<k.startTime<<' '<<k.remainingCapacity<<'\n';};
    start(s.originStart);
    for(const auto& c:s.customers)f<<c.id<<' '<<c.location.x<<' '<<c.location.y<<' '<<c.demand<<' '
        <<c.readyTime<<' '<<c.dueDate<<' '<<c.serviceTime<<'\n';
    for(const auto& k:s.externalStarts)start(k);
    f<<d.modelRevision<<' '<<int(d.phase)<<' '<<int(d.context.strategy)<<' '<<d.context.nodeId<<' '<<d.relaxCapacity<<' '
     <<d.stamp.modelGeneration<<' '<<d.stamp.ngRevision<<' '<<d.stamp.cutRevision<<'\n';
    f<<int(o.backend)<<' '<<int(o.direction)<<' '<<int(o.splitResource)<<' '<<o.meetingFraction<<' '
     <<o.bucketCount<<' '<<o.maxLabels<<' '<<o.maxNegativeRoutesPerStart<<' '<<o.timeLimitSeconds<<' '
     <<o.maxGraphNodes<<' '<<o.maxGraphArcs<<' '<<o.routeoptSupply<<' '<<o.frontierJoins<<' '
     <<o.bidirectionalBucketBounds<<' '<<o.shareBackwardLabels<<' '<<o.resourceCertifiedVisitDominance<<'\n';
    for(const auto& c:s.customers)f<<d.customers.at(c.id)<<'\n';
    for(const auto& k:s.externalStarts)f<<d.externalStarts.at(k.startKey)<<' '
        <<(d.capacityDuals.contains(k.startKey)?d.capacityDuals.at(k.startKey):0.)<<'\n';
    f<<bool(d.ng)<<'\n';
    if(d.ng){f<<d.ng->revision<<' '<<d.ng->neighborhoods.size()<<'\n';
        for(const auto& bits:d.ng->neighborhoods)f<<bits.to_string()<<'\n';}
}
template<class Stage,class Dual,class Options>
inline void replay(const Stage& s,const Dual& d,const Options& o) {
    // Legacy root/no-cut snapshots. Cut replay is explicitly opt-in below.
    if(int(o.level)!=2 || replayCount>=2 || !d.context.decisions.empty() ||
       (d.cuts && !d.cuts->definitions.empty()))return;
    std::ofstream f("pricing-replay-"+std::to_string(++replayCount)+".txt");
    replayInput(f,1,s,d,o);
    if(!f)throw std::runtime_error("pricing replay write failed");
}
inline void emit(const char* event,std::initializer_list<std::pair<const char*,double>> fields={}) {
    const auto flags=std::cout.flags();const auto precision=std::cout.precision();
    std::cout<<std::defaultfloat<<std::setprecision(17)<<"\nDIAG engine="<<engine<<" event="<<event<<" t="<<now()<<" call="<<current;
    for(const auto& f:fields)std::cout<<' '<<f.first<<'='<<f.second;
    std::cout<<std::endl;std::cout.flags(flags);std::cout.precision(precision);
}
inline int routeStart(const std::vector<int>&){return 0;}
inline const std::vector<int>& routeSequence(const std::vector<int>& r){return r;}
template<class R>inline int routeStart(const R& r){return r.startKey;}
template<class R>inline const auto& routeSequence(const R& r){return r.customerSequence;}
// scope=0: the solver/tree accepted this incumbent; scope=1: a node CG
// discovered it. Never promote a local discovery into the tree's UB here.
template<class Routes>inline void incumbent(long long node,int scope,int source,double upper,const Routes& routes){
    if(routes.empty())return;
    if(!std::isfinite(upper)||upper<0)throw std::runtime_error("nonfinite diagnostic incumbent");
    const auto key=std::make_pair(scope,scope==0?-1LL:node);
    const auto found=seenUpper.find(key);
    if(found!=seenUpper.end()&&upper>=found->second)return;
    const auto id=++witnessSerial;
    const auto name="incumbent-"+std::to_string(id)+".json",tmp=name+".tmp";
    const auto at=now();
    std::ofstream f(tmp);
    if(!f)throw std::runtime_error("cannot create diagnostic incumbent");
    f<<std::setprecision(17)<<"{\"engine\":\""<<engine<<"\",\"t\":"<<at
     <<",\"node\":"<<node<<",\"scope\":"<<scope<<",\"source\":"<<source
     <<",\"upper\":"<<upper<<",\"routes\":[";
    bool firstRoute=true;
    for(const auto& route:routes){
        if(!firstRoute)f<<',';firstRoute=false;
        f<<"{\"start\":"<<routeStart(route)<<",\"customers\":[";
        bool firstCustomer=true;
        for(int customer:routeSequence(route)){if(!firstCustomer)f<<',';firstCustomer=false;f<<customer;}
        f<<"]}";
    }
    f<<"]}\n";f.close();
    if(!f)throw std::runtime_error("diagnostic incumbent write failed");
    std::filesystem::rename(tmp,name);
    seenUpper[key]=upper;
    emit("incumbent",{{"node",double(node)},{"tree_node",double(treeNode)},
        {"scope",double(scope)},{"source",double(source)},{"upper",upper},{"witness",double(id)}});
}
inline void poll(double elapsed){if(progress && elapsed>=nextProgress){nextProgress=elapsed+5;progress();}}
struct Exit {std::function<void()> f;~Exit() noexcept {try{f();}catch(...){}}};
}
'''

# Only in the isolated DVRP binary. The v4 capture is written AFTER price()
# times the search, but inspection/IO still counts against the stage clock.
CUT_REPLAY = r'''
#include <cstdlib>
#include <set>
#include <sstream>
namespace C203Trace {
inline bool selectedReplay(){
    static const auto calls=[]{
        std::set<unsigned long long> ids;
        const char* text=std::getenv("DVRP_REPLAY_CALLS");
        if(!text||!*text)return ids;
        std::istringstream input(text);
        std::string id;
        while(std::getline(input,id,',')){
            if(id.empty()||id.find_first_not_of("0123456789")!=std::string::npos||
               !std::stoull(id)||!ids.insert(std::stoull(id)).second)
                throw std::invalid_argument("DVRP_REPLAY_CALLS requires unique positive call numbers");
        }
        return ids;
    }();
    return calls.count(current)!=0;
}
inline std::string replayName(){return "pricing-cut-"+std::to_string(current)+".txt";}
inline unsigned long long capturedPriceId=0;
inline std::vector<double> rawDual,rawRc;
template<class Data,class Dual,class Options,class Result,class Graph,class Slots>
inline bool capturePrice(const Data& data,const Dual& d,const Options& o,const Options& effective,
                         const Slots& slots,const Result& r,const Graph& forward,const Graph& backward,double tol,double rcTol){
    const auto& s=data.stage;
    // This schema cannot discard a branch, external start, safe-arc mask,
    // heuristic price, or one side of a partially populated topology cache.
    const bool supportedResources=(int(o.splitResource)==0 && d.relaxCapacity) ||
                                  (int(o.splitResource)==1 && !d.relaxCapacity);
    if(treeDepth!=0 || !d.context.decisions.empty() || !d.branches.empty() || !s.externalStarts.empty() ||
       !supportedResources || !d.ng || !d.cuts || d.cuts->definitions.empty() || d.heuristicOnly ||
       int(o.level)!=2 || int(d.phase)!=1 || int(o.backend)!=1 || int(o.direction)!=1 ||
       o.safeArcs.enabled || !o.cacheBucketGraph ||
       !forward || !backward || r.statistics.graphCacheHits!=2 || r.statistics.graphBuilds!=0){
        emit("pricing_capture_unsupported");return false;
    }
    const auto name=replayName();
    if(std::filesystem::exists(name))throw std::runtime_error("pricing capture already exists: "+name);
    std::ofstream f(name+".tmp");f.exceptions(std::ios::badbit|std::ios::failbit);
    replayInput(f,5,s,d,effective);
    f<<"CALL "<<current<<' '<<o.meetingFraction<<' '<<o.balanceBidirectional<<' '
     <<o.bidirectionalHeuristics<<' '<<o.cacheBucketGraph<<' '<<o.safeArcs.enabled<<' '
     <<o.safeArcs.jumpArcs<<' '<<o.safeArcs.maxWork<<' '<<bool(o.incumbentRouteCost)<<' '
     <<o.incumbentRouteCost.value_or(0)<<' '<<tol<<' '<<rcTol<<'\n';
    if(forward->axis!=backward->axis)throw std::logic_error("replay axes disagree");
    f<<"TRIAL "<<int(forward->axis)<<' '<<bool(o.cutDirectionSeconds)<<' '
     <<o.cutDirectionSeconds.value_or(0.)<<'\n';
    if(forward->topology!=backward->topology)throw std::logic_error("replay orders disagree");
    f<<"ORDER "<<int(forward->topology)<<'\n';
    f<<"SLOTS "<<slots.size();
    for(const auto& kv:slots)f<<' '<<kv.first<<' '<<kv.second;
    f<<'\n';
    auto seq=[&](const auto& v){f<<v.size();for(auto x:v)f<<' '<<x;f<<'\n';};
    f<<"CUTS "<<d.cuts->revision<<' '<<d.cuts->definitions.size()<<'\n';
    for(const auto& c:d.cuts->definitions){
        f<<c.id<<' '<<int(c.family)<<' '<<c.rhs<<' '<<c.numerator<<' '<<c.denominator<<' '
         <<int(c.memoryMode)<<' '<<c.requiredForFeasibility<<' '<<d.cutDuals.at(c.id)<<'\n';
        seq(c.customers);seq(c.multipliers);seq(c.memory);
        f<<c.arcMemory.size();for(auto [a,b]:c.arcMemory)f<<' '<<a<<' '<<b;f<<'\n';
    }
    // Preserve the actual ordered arcs and SCC traversal, not just their sizes.
    for(auto g:{&*forward,&*backward}){
        f<<"GRAPH "<<g->dependencyEntries<<'\n';seq(g->lower);
        for(const auto& bucket:g->buckets)seq(bucket.bucketArcs);
        for(const auto& bin:g->order){f<<bin.size()<<'\n';for(const auto& component:bin)seq(component);}
    }
    const auto& z=r.statistics;
    f<<"RESULT "<<int(r.status)<<' '<<r.seconds<<' '<<z.meetingPoint<<' '<<z.forwardSeconds<<' '
     <<z.backwardSeconds<<' '<<z.joinSeconds<<' '<<z.forwardLabels<<' '<<z.backwardLabels<<' '
     <<z.dominanceChecks<<' '<<z.joinChecks<<' '<<r.starts.size()<<' '<<r.candidates.size()<<'\n';
    auto route=[&](const auto& p){f<<p.route.startKey<<' '<<p.cost<<' '<<p.reducedCost<<' ';seq(p.route.customerSequence);};
    for(const auto& k:r.starts){
        f<<k.startKey<<' '<<k.hasFeasibleRoute<<'\n';
        if(k.hasFeasibleRoute){f<<k.minimumReducedCost.value()<<'\n';route(k.bestRoute.value());}
    }
    for(const auto& p:r.candidates)route(p);
    f.close();return true;
}
template<class Model,class Lp>
inline void captureModel(const Model& model,const Lp& lp,bool root,bool repricing,double softLimit){
    if(!root || lp.softBoxActive)throw std::runtime_error("expected root Cost LP without perturbations");
    const auto m=model.inspectModel(); // Also copies the solver prices before projection.
    const auto& columns=model.columns();
    if(m.stamp!=lp.stamp || m.modelRevision!=lp.modelRevision || m.cuts!=lp.cuts ||
       m.ng!=lp.ng || m.rows.size()!=rawDual.size() || m.columns.size()!=rawRc.size())
        throw std::runtime_error("stale pricing capture");
    const auto name=replayName(),tmp=name+".tmp";
    std::ofstream f(tmp,std::ios::app);f.exceptions(std::ios::badbit|std::ios::failbit);
    f<<std::setprecision(17)<<"LP "<<lp.objective.value()<<' '<<repricing<<' '
     <<(repricing && std::isfinite(softLimit)?softLimit:-1.)<<' '<<m.rows.size()<<' '<<columns.size()<<'\n';
    for(const auto& row:m.rows){
        const int h=row.lpRow;
        f<<h<<' '<<row.key<<' '<<row.cutId.value_or(0)<<' '<<m.rhs.at(h)<<' '<<m.senses.at(h)<<' '<<rawDual.at(h)<<'\n';
    }
    for(const auto& col:m.columns)if(col.routeId){
        const auto j=*col.routeId;const auto& c=columns.at(j);
        if(c.lpColumn!=col.lpColumn || c.id!=j)throw std::runtime_error("LP column identity mismatch");
        f<<j<<' '<<col.lpColumn<<' '<<lp.lambda.at(j)<<' '<<rawRc.at(col.lpColumn)<<' '
         <<c.route.startKey<<' '<<col.objective<<' '<<lp.reducedCosts.at(j)<<' '<<c.route.customerSequence.size();
        for(int id:c.route.customerSequence)f<<' '<<id;
        f<<' '<<col.coefficients.size();for(auto [h,value]:col.coefficients)f<<' '<<h<<' '<<value;
        f<<'\n';
    }
    f<<"END\n";f.close();
    std::filesystem::rename(tmp,name);
    emit("pricing_capture",{{"columns",double(columns.size())},{"rows",double(m.rows.size())}});
}
}
'''


def patch_tree(source, engine):
    source = Path(source).resolve()
    # Enforce isolation even when called outside the runner.
    if 'build' not in source.parts or engine not in ('routeopt', 'dvrp'):
        raise ValueError('Trace patches require a private build/ source tree')
    header = source/'c203_trace.hpp'
    if header.exists():
        raise ValueError('Trace anchor already patched; use a fresh private source tree')
    header.write_text(HEADER + (CUT_REPLAY if engine == 'dvrp' else ''), encoding='utf-8', newline='\n')
    include = '#include "' + header.as_posix() + '"\n'
    patches = []

    def edit(relative, substitutions):
        path = source/relative
        old = path.read_text(encoding='utf-8-sig')
        new = include + old
        for needle, replacement in substitutions:
            if new.count(needle) != 1:
                raise ValueError('Trace anchor changed: ' + relative + ': ' + needle[:90])
            new = new.replace(needle, replacement, 1)
        path.write_text(new, encoding='utf-8', newline='\n')
        patches.extend(difflib.unified_diff(old.splitlines(True), new.splitlines(True),
                                           fromfile='a/'+relative, tofile='b/'+relative))

    if engine == 'dvrp':
        root = 'packages_dvrp/application/dvrp/src/'
        anchor = '        static_cast<Cuts::LmSrcSeparationResult&>(out)=Rank1Cuts::separate('
        edit(root+'cuts/src/cut_controller.cpp', [
            (anchor, '''        C203Trace::rank1(*data,lp,columns,views,o,budget);
        C203Trace::emit("rank1_begin",{{"columns",double(views.size())},{"mode",double(o.memoryMode)},
            {"revision",double(lp.modelRevision)},{"old",double(existing.size())},{"cap",double(o.maxUpdates)}});
'''+anchor),
            ('    out.statistics.work=work.used;out.statistics.accepted=out.candidates.size();',
             '''    C203Trace::emit("rank1_end",{{"status",double(out.status)},{"selected",double(out.candidates.size())},
            {"generated",double(out.statistics.generated)},{"full_violated",double(out.statistics.fullViolated)},
            {"work",double(work.used)},{"nonzero",double(out.statistics.nonzeroColumns)},
            {"high_seconds",out.statistics.highSeconds},{"memory_seconds",out.statistics.memorySeconds},
            {"selection_seconds",out.statistics.selectionSeconds},{"verify_seconds",out.statistics.verificationSeconds},
            {"memory_calls",double(out.statistics.memoryCalls)},{"selections",double(out.statistics.selections)},
            {"seeds",double(out.statistics.highSeeds)},{"evaluations",double(out.statistics.highEvaluations)},
            {"moves",double(out.statistics.highMoves)},{"permutations",double(out.statistics.highPermutations)}});
    out.statistics.work=work.used;out.statistics.accepted=out.candidates.size();''')])
        edit(root+'pricing/src/pricing_controller.cpp', [
            ('        try {\n            auto require=', '''        C203Trace::engine="dvrp";C203Trace::current=++C203Trace::serial;
        C203Trace::nextProgress=5;
        auto replayOptions=o;
        const auto& bi=impl_->bidirectional;
        const auto replaySlots=bi.frontierSlots;
        if(o.balanceBidirectional && bi.hasBalance && bi.configuredFraction==o.meetingFraction &&
           bi.configuredSplitResource==o.splitResource && bi.alignedBalance==o.routeoptSupply &&
           (o.level==PricingLevel::Exact || o.routeoptSupply))
            replayOptions.meetingFraction=bi.balancedFraction;
        C203Trace::replay(impl_->data.stage,d,replayOptions);
        C203Trace::emit("pricing_begin",{{"stage",double(r.stageId)},{"node",double(r.context.nodeId)},
            {"tree_node",double(C203Trace::treeNode)},{"tree_depth",C203Trace::treeDepth},
            {"phase",double(int(d.phase))},{"level",double(int(o.level))},{"direction",double(int(r.direction))},
            {"batch",double(o.maxNegativeRoutesPerStart)},{"revision",double(d.modelRevision)},
            {"relaxed_capacity",double(d.relaxCapacity)},
            {"ng_revision",double(d.stamp.ngRevision)},{"cuts",double(d.cuts?d.cuts->definitions.size():0)}});
        auto traceProgress=[&]{const auto& z=r.statistics;C203Trace::emit("pricing_progress",{
            {"labels",double(z.generatedLabels)},{"extensions",double(z.extendedLabels)},
            {"dominance",double(z.dominanceChecks)},{"joins",double(z.joinChecks)},
            {"bound_skips",double(z.boundSkips)}});};
        auto previousProgress=std::move(C203Trace::progress);C203Trace::progress=traceProgress;
        C203Trace::Exit traceRestore{[&]{C203Trace::progress=std::move(previousProgress);}};
        try {
            auto require='''),
            ('        return r;\n', '''        double minimum=0;bool hasMinimum=false;
        for(const auto& start:r.starts)if(start.minimumReducedCost){
            if(!hasMinimum || *start.minimumReducedCost<minimum)minimum=*start.minimumReducedCost;hasMinimum=true;}
        const auto& z=r.statistics;
        C203Trace::emit("pricing_end",{{"seconds",r.seconds},{"status",double(int(r.status))},
            {"node",double(r.context.nodeId)},{"tree_node",double(C203Trace::treeNode)},
            {"level",double(int(o.level))},{"candidates",double(r.candidates.size())},
            {"minimum",hasMinimum?minimum:0},{"has_minimum",double(hasMinimum)},
            {"labels",double(z.generatedLabels)},{"extensions",double(z.extendedLabels)},
            {"dominance",double(z.dominanceChecks)},{"forward",double(z.forwardLabels)},{"backward",double(z.backwardLabels)},
            {"forward_seconds",z.forwardSeconds},{"backward_seconds",z.backwardSeconds},{"join_seconds",z.joinSeconds},
            {"joins",double(z.joinChecks)},{"feasible_joins",double(z.feasibleJoins)},
            {"frontier_connections",double(z.frontierConnections)},
            {"threshold_queries",double(z.candidateThresholdQueries)},{"tuple_updates",double(z.candidateTupleUpdates)},
            {"bound_skips",double(z.boundSkips)},{"graph_seconds",z.graphBuildSeconds}});
        if(C203Trace::selectedReplay() && C203Trace::capturePrice(impl_->data,d,o,replayOptions,replaySlots,r,
            impl_->graph,bi.graph,RouteOpt::TOLERANCE,RouteOpt::RC_TOLERANCE))
            C203Trace::capturedPriceId=C203Trace::current;
        return r;
''')])
        edit(root+'node/src/rmp_controller.cpp', [
            ('        RmpModelSnapshot s;\n', '''        RmpModelSnapshot s;
        if(C203Trace::capturedPriceId && C203Trace::capturedPriceId==C203Trace::current){
            C203Trace::rawDual=p.rawDualBuffer;C203Trace::rawRc=p.rawReducedCostBuffer;
        }
''')])
        edit(root+'pricing/src/labeling_common.cpp', [
            ('        if(elapsed>=options.timeLimitSeconds)\n', '        C203Trace::poll(elapsed);\n        if(elapsed>=options.timeLimitSeconds)\n')])
        edit(root+'column_generation/src/root_cg_controller.cpp', [
            ('                log.pricingStatus=p.status; log.pricingSeconds=p.seconds;',
             '''                if(C203Trace::capturedPriceId && C203Trace::capturedPriceId==C203Trace::current){
                    C203Trace::captureModel(rmp,lp,result.rootNode,cutRepricing,cutPricingLimit);
                    C203Trace::capturedPriceId=0;
                }
                log.pricingStatus=p.status; log.pricingSeconds=p.seconds;'''),
            ('                log.nodeId=result.context.nodeId;\n', '''                log.nodeId=result.context.nodeId;
                C203Trace::engine="dvrp";
                C203Trace::emit("cg_begin",{{"node",double(log.nodeId)},{"iteration",double(log.iteration)}});
                C203Trace::Exit traceCg{[&]{C203Trace::emit("cg_end",{
                    {"node",double(log.nodeId)},{"iteration",double(log.iteration)},{"phase",double(int(log.phase))},
                    {"revision",double(log.modelRevision)},{"columns_before",double(log.columnsBefore)},
                    {"columns_after",double(log.columnsAfter)},{"added",double(log.addedColumns)},
                    {"removed",double(log.removedColumns)},
                    {"domain_updated",double(log.domainUpdatedInPlace)},
                    {"domain_fallback",double(!log.domainFallbackReason.empty())},
                    {"root_ng_started",double(result.rootNgPreprocessStarted)},
                    {"cut_arc_conversions",double(result.cutStatistics.arcConversions)},
                    {"cut_round_rollbacks",double(result.cutStatistics.roundRollbacks)},
                    {"objective",log.objective.value_or(0)},{"has_objective",double(bool(log.objective))},
                    {"artificial",log.artificialSum.value_or(0)},{"lp_seconds",log.lpSeconds},
                    {"softbox",double(log.softBoxActive)},{"softbox_mass",log.softBoxMass},{"relaxed_capacity",double(log.relaxedCapacity)},
                    {"pricing_seconds",log.pricingSeconds},{"level",double(int(log.pricingLevel))},
                    {"ng_max",double(log.ngMaxNeighborhood)},{"ng_reduced",double(log.ngMemoryReduced)},
                    {"has_node_bound",double(bool(result.retainedLowerBound))},
                    {"node_bound",result.retainedLowerBound.value_or(0)},
                    {"ng_rollback",double(log.ngRolledBack)}});}};
'''),
            ('                            result.incumbent=std::move(witness);\n', '''                            result.incumbent=std::move(witness);
                            C203Trace::incumbent(result.context.nodeId,1,1,result.incumbent->routeCost,result.incumbent->routes);
'''),
            ('                        log.poolMip=solvePoolMip(s,result.context,rmp.columns(),o.poolMip,allowance);', '''                        C203Trace::emit("pool_begin",{{"node",double(result.context.nodeId)},{"scope",1},
                            {"allowance",allowance},{"stage_spent",usage.seconds},{"stage_calls",double(usage.calls)},
                            {"columns",double(rmp.columns().size())}});
                        log.poolMip=solvePoolMip(s,result.context,rmp.columns(),o.poolMip,allowance);
                        C203Trace::emit("pool_end",{{"node",double(result.context.nodeId)},{"scope",1},
                            {"seconds",log.poolMip->seconds},{"status",double(int(log.poolMip->status))},
                            {"has_witness",double(bool(log.poolMip->witness))}});'''),
            ('                                result.incumbent=std::move(log.poolMip->witness);\n', '''                                result.incumbent=std::move(log.poolMip->witness);
                                C203Trace::incumbent(result.context.nodeId,1,2,result.incumbent->routeCost,result.incumbent->routes);
''')])
        edit(root+'branch_and_price/src/bp_controller.cpp', [
            ('    result.stageId=s.stageId; result.strategy=o.strategy; result.backend=o.nodeCg.pricing.backend;', '''    C203Trace::engine="dvrp";
    C203Trace::emit("solve_begin");
    C203Trace::Exit traceSolve{[&]{C203Trace::emit("solve_end",{{"status",double(int(result.status))}});}};
    result.stageId=s.stageId; result.strategy=o.strategy; result.backend=o.nodeCg.pricing.backend;'''),
            ('        result.upperBound=result.incumbent?std::optional<double>(result.incumbent->routeCost):std::nullopt;', '''        result.upperBound=result.incumbent?std::optional<double>(result.incumbent->routeCost):std::nullopt;
        if(result.incumbent)C203Trace::incumbent(C203Trace::treeNode,0,3,result.incumbent->routeCost,result.incumbent->routes);'''),
            ('    };\n    try {\n        BpDetail::validateStage', '''        C203Trace::emit("bounds",{{"node",double(C203Trace::treeNode)},{"scope",0},{"certified_lower",1},
            {"has_lower",double(bool(result.lowerBound))},{"lower",result.lowerBound.value_or(0)},
            {"has_upper",double(bool(result.upperBound))},{"upper",result.upperBound.value_or(0)}});
    };
    try {
        BpDetail::validateStage'''),
            ('            auto logTime=[&]{log.seconds=std::chrono::duration<double>(Clock::now()-nodeBegan).count();};', '''            auto logTime=[&]{log.seconds=std::chrono::duration<double>(Clock::now()-nodeBegan).count();};
            const auto tracePreviousNode=C203Trace::treeNode;
            const auto tracePreviousDepth=C203Trace::treeDepth,traceStarted=C203Trace::now();
            const auto traceNodeId=static_cast<long long>(node.id);
            C203Trace::treeNode=traceNodeId;C203Trace::treeDepth=double(node.depth);
            C203Trace::emit("node_begin",{{"node",double(traceNodeId)},{"depth",double(node.depth)},
                {"inherited_lower",node.lowerBound},{"has_upper",double(bool(result.incumbent))},
                {"upper",result.incumbent?result.incumbent->routeCost:0}});
            C203Trace::Exit traceNode{[&,traceNodeId,traceStarted,tracePreviousNode,tracePreviousDepth]{
                C203Trace::emit("node_end",{{"node",double(traceNodeId)},{"depth",double(log.depth)},
                    {"seconds",C203Trace::now()-traceStarted},{"has_cg_status",double(bool(log.cgStatus))},
                    {"cg_status",log.cgStatus?double(int(*log.cgStatus)):-1.},
                    {"has_lower",double(bool(log.nodeLowerBound))},{"lower",log.nodeLowerBound.value_or(0)},
                    {"has_upper",double(bool(result.incumbent))},{"upper",result.incumbent?result.incumbent->routeCost:0}});
                C203Trace::treeNode=tracePreviousNode;C203Trace::treeDepth=tracePreviousDepth;
            }};''')])
    else:
        root = 'packages/application/cvrp/src/'
        edit(root+'main/src/cg.cpp', [
            ('        double t_lp, t_pricing;\n        int lp_method = SOLVER_BARRIER;\n',
             '        double t_lp, t_pricing;\n        int lp_method = SOLVER_BARRIER;\n        double traceStarted=0;\n'),
            ('            t_pricing = TimeSetter::measure([&]() {', '''            C203Trace::engine="routeopt";C203Trace::current=++C203Trace::serial;
            traceStarted=C203Trace::now();
            C203Trace::emit("pricing_begin",{{"node",double(node->getIdx())},{"iteration",double(iter)},
                {"tree_node",double(C203Trace::treeNode)},{"tree_depth",C203Trace::treeDepth},
                {"reported_upper",std::isfinite(ub)?ub:0},{"has_reported_upper",double(std::isfinite(ub))},
                {"level",cg_mode==PRICING_LEVEL::EXACT?2.:cg_mode==PRICING_LEVEL::HEAVY?1.:0.},{"columns",double(num_col)},{"rows",double(num_row)},
                {"objective",prior_value},{"lp_seconds",t_lp},
                {"rcc",double(node->getRCCs().size())},{"lm",double(node->getR1Cs().size())}});
            t_pricing = TimeSetter::measure([&]() {'''),
            ('            spt += t_pricing;', '''            C203Trace::emit("pricing_end",{{"seconds",C203Trace::now()-traceStarted},
                {"node",double(node->getIdx())},{"tree_node",double(C203Trace::treeNode)},
                {"reported_upper",std::isfinite(ub)?ub:0},{"has_reported_upper",double(std::isfinite(ub))},
                {"level",cg_mode==PRICING_LEVEL::EXACT?2.:cg_mode==PRICING_LEVEL::HEAVY?1.:0.},{"candidates",double(ccnt)},
                {"complete",double(pricing_controller.getIfCompleteCG())}});
            spt += t_pricing;'''),
            ('                updateIPOptSol(X, cols, ip_opt_sol);', '''                updateIPOptSol(X, cols, ip_opt_sol);
                C203Trace::incumbent(C203Trace::treeNode,0,int(C203Trace::integerSource),ub,ip_opt_sol);''')])
        edit(root+'main.cpp', [
            ('    CVRPSolver *cvrp = app_type == APPLICATION_TYPE::CVRP', '''    C203Trace::engine="routeopt";C203Trace::emit("solve_begin");
    C203Trace::Exit traceSolve{[]{C203Trace::emit("solve_end");}};
    CVRPSolver *cvrp = app_type == APPLICATION_TYPE::CVRP''')])
        edit(root+'main/src/call_pricing.cpp', [
            ('                        std::cout << "\\x1b[36mUpdated UB: " << ub << "\\x1b[0m" << std::endl;', '''                        C203Trace::incumbent(C203Trace::treeNode,0,102,ub,ip_opt_sol);
                        std::cout << "\\x1b[36mUpdated UB: " << ub << "\\x1b[0m" << std::endl;''')])
        edit(root+'main/src/solve_mip.cpp', [
            ('        node->solveMIP(ub);', '''        const auto tracePreviousSource=C203Trace::integerSource,traceMipStart=C203Trace::now();
        C203Trace::integerSource=104;C203Trace::emit("mip_begin",{{"node",double(C203Trace::treeNode)}});
        C203Trace::Exit traceMip{[&,tracePreviousSource,traceMipStart]{
            C203Trace::emit("mip_end",{{"node",double(C203Trace::treeNode)},{"seconds",C203Trace::now()-traceMipStart}});
            C203Trace::integerSource=tracePreviousSource;
        }};
        node->solveMIP(ub);''')])
        edit('packages/branching/bbt/include/workflow.hpp', [
            ('            auto [edge, dir, tree_level] = lastBrcExtractor(node);', '''            auto [edge, dir, tree_level] = lastBrcExtractor(node);
            C203Trace::engine="routeopt";
            const auto tracePreviousNode=C203Trace::treeNode;
            const auto tracePreviousDepth=C203Trace::treeDepth,traceStarted=C203Trace::now();
            const auto traceNodeId=static_cast<long long>(idxExtractor(node));
            double traceNodeValue=val;
            C203Trace::treeNode=traceNodeId;C203Trace::treeDepth=double(tree_level);
            C203Trace::emit("node_begin",{{"node",double(traceNodeId)},{"depth",double(tree_level)},
                {"node_value",val},{"reported_upper",ub_ref.get()}});
            // node can be deleted or reused as a child before this guard runs.
            // Only copied identity/value fields and the live tree/UB are read.
            C203Trace::Exit traceNode{[&,traceNodeId,traceStarted,tracePreviousNode,tracePreviousDepth]{
                C203Trace::emit("node_end",{{"node",double(traceNodeId)},{"seconds",C203Trace::now()-traceStarted},
                    {"node_value",traceNodeValue},{"reported_upper",ub_ref.get()},{"queued",double(tree.size())}});
                C203Trace::treeNode=tracePreviousNode;C203Trace::treeDepth=tracePreviousDepth;
            }};'''),
            ('                pricing(node);', '                pricing(node);\n                traceNodeValue=valueExtractor(node);'),
            ('                cutting(node);', '                cutting(node);\n                traceNodeValue=valueExtractor(node);'),
            ('            updateBounds();', '''            updateBounds();
            C203Trace::emit("bounds",{{"node",double(traceNodeId)},{"scope",0},{"certified_lower",0},
                {"has_lower",double(std::isfinite(getLowerBound()))},{"lower",std::isfinite(getLowerBound())?getLowerBound():0},
                {"has_upper",double(std::isfinite(ub_ref.get()))},{"upper",std::isfinite(ub_ref.get())?ub_ref.get():0}});''')])
        edit(root+'pricing/include/run_labeling.hpp', [
            ('        bool if_suc;\n', '''        const auto traceStart=C203Trace::now();
        auto traceDom=num_dominance_checks;
        C203Trace::emit("labeling_begin",{{"direction",double(dir)},{"level",pricing_level==PRICING_LEVEL::EXACT?2.:pricing_level==PRICING_LEVEL::HEAVY?1.:0.},
            {"last_half",double(if_last_half)}});
        C203Trace::Exit traceLabels{[&]{C203Trace::emit("labeling_end",{
            {"direction",double(dir)},{"level",pricing_level==PRICING_LEVEL::EXACT?2.:pricing_level==PRICING_LEVEL::HEAVY?1.:0.},
            {"seconds",C203Trace::now()-traceStart},{"pool_index",double(idx_glo)},
            {"dominance",double(num_dominance_checks-traceDom)},
            {"finished",double(if_exact_labeling_finished)},{"short_memory",double(if_short_memory)}});}};
        bool if_suc;
'''),
            ('        auto beg = std::chrono::high_resolution_clock::now();',
             '        traceDom=num_dominance_checks; // initializeLabels may reset the counter.\n        auto beg = std::chrono::high_resolution_clock::now();'),
            ('            min_sorted_b = b;\n', '''            min_sorted_b = b;
            C203Trace::emit("bucket_progress",{{"direction",double(dir)},{"bucket",double(b)},
                {"pool_index",double(idx_glo)},{"dominance",double(num_dominance_checks-traceDom)}});
'''),
            ('        double tmp_rc;\n        int i, j, arr_bj;', '''        const auto traceStart=C203Trace::now(),traceJoins=double(C203Trace::joins);
        C203Trace::emit("join_begin");
        C203Trace::Exit traceJoin{[&]{C203Trace::emit("join_end",{{"seconds",C203Trace::now()-traceStart},
            {"joins",double(C203Trace::joins)-traceJoins}});}};
        double tmp_rc;
        int i, j, arr_bj;''')])
        edit(root+'pricing/include/pricing_functors.hpp', [
            ('            for (auto &kj: label_arr) {\n', '            for (auto &kj: label_arr) {\n                ++C203Trace::joins;\n')])
    return ''.join(patches)
