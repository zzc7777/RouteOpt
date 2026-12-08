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
#include <utility>
namespace C203Trace {
inline const auto epoch=std::chrono::steady_clock::now();
inline double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now()-epoch).count();}
inline unsigned long long serial=0,current=0,joins=0,extensions=0;
inline const char* engine="unknown";
inline double nextProgress=5;
inline std::function<void()> progress;
inline void emit(const char* event,std::initializer_list<std::pair<const char*,double>> fields={}) {
    const auto flags=std::cout.flags();const auto precision=std::cout.precision();
    std::cout<<std::defaultfloat<<std::setprecision(17)<<"\nDIAG engine="<<engine<<" event="<<event<<" t="<<now()<<" call="<<current;
    for(const auto& f:fields)std::cout<<' '<<f.first<<'='<<f.second;
    std::cout<<std::endl;std::cout.flags(flags);std::cout.precision(precision);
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
        C203Trace::emit("pricing_begin",{{"stage",double(r.stageId)},{"node",double(r.context.nodeId)},
            {"phase",double(int(d.phase))},{"level",double(int(o.level))},{"direction",double(int(r.direction))},
            {"batch",double(o.maxNegativeRoutesPerStart)},{"revision",double(d.modelRevision)},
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
            {"level",double(int(o.level))},{"candidates",double(r.candidates.size())},
            {"minimum",hasMinimum?minimum:0},{"has_minimum",double(hasMinimum)},
            {"labels",double(z.generatedLabels)},{"extensions",double(z.extendedLabels)},
            {"dominance",double(z.dominanceChecks)},{"forward",double(z.forwardLabels)},{"backward",double(z.backwardLabels)},
            {"forward_seconds",z.forwardSeconds},{"backward_seconds",z.backwardSeconds},{"join_seconds",z.joinSeconds},
            {"joins",double(z.joinChecks)},{"feasible_joins",double(z.feasibleJoins)},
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
                    {"objective",log.objective.value_or(0)},{"has_objective",double(bool(log.objective))},
                    {"artificial",log.artificialSum.value_or(0)},{"lp_seconds",log.lpSeconds},
                    {"pricing_seconds",log.pricingSeconds},{"level",double(int(log.pricingLevel))},
                    {"ng_max",double(log.ngMaxNeighborhood)},{"ng_reduced",double(log.ngMemoryReduced)},
                    {"ng_rollback",double(log.ngRolledBack)}});}};
''')])
    else:
        root = 'packages/application/cvrp/src/'
        edit(root+'main/src/cg.cpp', [
            ('        double t_lp, t_pricing;\n        int lp_method = SOLVER_BARRIER;\n',
             '        double t_lp, t_pricing;\n        int lp_method = SOLVER_BARRIER;\n        double traceStarted=0;\n'),
            ('            t_pricing = TimeSetter::measure([&]() {', '''            C203Trace::engine="routeopt";C203Trace::current=++C203Trace::serial;
            traceStarted=C203Trace::now();
            C203Trace::emit("pricing_begin",{{"node",double(node->getIdx())},{"iteration",double(iter)},
                {"level",cg_mode==PRICING_LEVEL::EXACT?2.:cg_mode==PRICING_LEVEL::HEAVY?1.:0.},{"columns",double(num_col)},{"rows",double(num_row)},
                {"objective",prior_value},{"lp_seconds",t_lp},
                {"rcc",double(node->getRCCs().size())},{"lm",double(node->getR1Cs().size())}});
            t_pricing = TimeSetter::measure([&]() {'''),
            ('            spt += t_pricing;', '''            C203Trace::emit("pricing_end",{{"seconds",C203Trace::now()-traceStarted},
                {"level",cg_mode==PRICING_LEVEL::EXACT?2.:cg_mode==PRICING_LEVEL::HEAVY?1.:0.},{"candidates",double(ccnt)},
                {"complete",double(pricing_controller.getIfCompleteCG())}});
            spt += t_pricing;''')])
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
