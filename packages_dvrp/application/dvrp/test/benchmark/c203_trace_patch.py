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
inline long long treeNode=-1;
inline double treeDepth=-1,integerSource=101;
inline unsigned long long witnessSerial=0;
inline std::map<std::pair<int,long long>,double> seenUpper;
template<class Stage,class Dual,class Options>
inline void replay(const Stage& s,const Dual& d,const Options& o) {
    // Root/no-cut snapshots only. Reject unsupported domains, never silently
    // omit a branch or cut and call that an identical-input replay.
    if(int(o.level)!=2 || replayCount>=2 || !d.context.decisions.empty() ||
       (d.cuts && !d.cuts->definitions.empty()))return;
    std::ofstream f("pricing-replay-"+std::to_string(++replayCount)+".txt");
    if(!f)throw std::runtime_error("cannot write pricing replay");
    f<<std::setprecision(17)<<"DVRP_REPLAY 1\n"<<s.stageId<<' '<<std::quoted(s.instanceName)<<' '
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


def patch_tree(source, engine):
    source = Path(source).resolve()
    # Enforce isolation even when called outside the runner.
    if 'build' not in source.parts or engine not in ('routeopt', 'dvrp'):
        raise ValueError('Trace patches require a private build/ source tree')
    header = source/'c203_trace.hpp'
    if header.exists():
        raise ValueError('Trace anchor already patched; use a fresh private source tree')
    header.write_text(HEADER, encoding='utf-8', newline='\n')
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
        edit(root+'pricing/src/pricing_controller.cpp', [
            ('        try {\n            auto require=', '''        C203Trace::engine="dvrp";C203Trace::current=++C203Trace::serial;
        C203Trace::nextProgress=5;
        auto replayOptions=o;
        const auto& bi=impl_->bidirectional;
        if(o.balanceBidirectional && bi.hasBalance && bi.configuredFraction==o.meetingFraction && bi.configuredSplitResource==o.splitResource)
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
        return r;
''')])
        edit(root+'pricing/src/labeling_common.cpp', [
            ('        if(elapsed>=options.timeLimitSeconds)\n', '        C203Trace::poll(elapsed);\n        if(elapsed>=options.timeLimitSeconds)\n')])
        edit(root+'column_generation/src/root_cg_controller.cpp', [
            ('                log.nodeId=result.context.nodeId;\n', '''                log.nodeId=result.context.nodeId;
                C203Trace::engine="dvrp";
                C203Trace::emit("cg_begin",{{"node",double(log.nodeId)},{"iteration",double(log.iteration)}});
                C203Trace::Exit traceCg{[&]{C203Trace::emit("cg_end",{
                    {"node",double(log.nodeId)},{"iteration",double(log.iteration)},{"phase",double(int(log.phase))},
                    {"revision",double(log.modelRevision)},{"columns_before",double(log.columnsBefore)},
                    {"columns_after",double(log.columnsAfter)},{"added",double(log.addedColumns)},
                    {"removed",double(log.removedColumns)},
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
