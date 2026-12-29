"""Build a separate instrumented dvrp_solve. No changes to the project targets."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[5]


def audit_instrument(src, edit):
    # These hooks run in a copy. Only store root state during optimization.
    shutil.copyfile(HERE/'audit_price.cpp',src/'audit_price.cpp')
    shutil.copyfile(HERE/'audit_customer.cpp',src/'audit_customer.cpp')
    with (src.parent/'CMakeLists.txt').open('a',encoding='utf8') as cmake:
        cmake.write("""
add_executable(dvrp_audit_price src/audit_price.cpp)
target_include_directories(dvrp_audit_price PRIVATE ${DVRP_PRICING_DIR}/include ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
target_link_libraries(dvrp_audit_price PRIVATE dvrp_labeling)
if(MSVC)
    target_compile_options(dvrp_audit_price PRIVATE /utf-8)
endif()
add_executable(dvrp_audit_customer src/audit_customer.cpp)
target_include_directories(dvrp_audit_customer PRIVATE ${DVRP_PRICING_DIR}/include ${DVRP_DYNAMIC_INCLUDE_DIR} ${ROUTEOPT_CONFIG_INCLUDE_DIR})
target_link_libraries(dvrp_audit_customer PRIVATE dvrp_labeling)
if(MSVC)
    target_compile_options(dvrp_audit_customer PRIVATE /utf-8)
endif()
""")
    shutil.copyfile(HERE/'root_audit.hpp',src.parents[2]/'common/cuts/include/root_audit.hpp')
    shutil.copyfile(HERE/'replay_main.cpp',src/'solve_main.cpp')
    edit('solve_main.cpp',[
        ('#include <charconv>', '#include <charconv>\n#include "root_audit.hpp"'),
        ('solveLog(bp, dynamic);','solveLog(bp, dynamic);\n        RouteOpt::RootAudit::finish();')
    ])
    marker='if(input.routeoptSchedule)return routeoptNextCuts(session,lp,columns,input,deadline,result,absoluteGapTolerance,relativeGapTolerance,history,axis,retired);'
    edit('column_generation/src/node_refinement.cpp',[
        ('#include "node_cg_internal.hpp"', '#include "node_cg_internal.hpp"\n#include "root_audit.hpp"'),
        ('const auto stop=routeoptCutTailOff(state,first.boundBefore.value(),after,seconds,upper);',
         '''if(result.rootNode)RootAudit::history<<std::setprecision(17)
            <<"GAIN before="<<first.boundBefore.value()<<" after="<<after
            <<" ub="<<upper.value_or(-1)<<" tail="<<state.tailCounter<<'\\n';
        const auto stop=routeoptCutTailOff(state,first.boundBefore.value(),after,seconds,upper);'''),
        (marker, '''if(input.routeoptSchedule) {
                const auto calls=result.cutStatistics.calls;
                auto next=routeoptNextCuts(session,lp,columns,input,deadline,result,
                                           absoluteGapTolerance,relativeGapTolerance,history,axis,retired);
                if(result.rootNode && !next && !retired && result.status==RootCgStatus::LpConverged) {
                    require(result.snapshot && result.snapshot->bound &&
                            result.snapshot->bound->modelRevision==lp.modelRevision &&
                            result.snapshot->bound->stamp==lp.stamp,"uncertified audit snapshot");
                    const auto o=effectiveCutOptions(input,result);
                    const auto& stats=result.cutStatistics;
                    RootAudit::freeze(session.data(),std::make_shared<const CutRoundInput>(session.data(),lp,columns),
                        o.lm,result.snapshot->bound->lowerBound,stats.calls,stats.rounds,stats.calls-calls,
                        stats.stopReason==CutStopReason::BoundTailOff?"BoundTailOff":
                        stats.stopReason==CutStopReason::NoUsableCandidate?"NoUsableCandidate":
                        stats.stopReason==CutStopReason::RepricingCost?"RepricingCost":"Other",
                        [bytes=o.maxLibraryBytes](auto data,auto frozen,const auto& options){
                            Cuts::SeparationBudget budget;
                            budget.maxWork=std::numeric_limits<std::size_t>::max()/8;
                            budget.maxLibraryBytes=bytes;
                            return separateLmSrcCuts(data,frozen->lp,frozen->columns,options,budget,frozen);
                        });
                }
                return next;
            }''')])
    edit('../../../rank1_cuts/src/mixed_r1c.cpp',[
        ('#include "mixed_r1c.hpp"', '#include "mixed_r1c.hpp"\n#include "root_audit.hpp"'),
        ('evaluator.project(base);','RootAudit::inspect(base,d);\n                evaluator.project(base);'),
        ('stats.mixedViolated=out.size();','RootAudit::winners(out);\n    stats.mixedViolated=out.size();')])


def instrument(src, audit=False):
    def edit(name, replacements, *headers):
        path = src / name
        code = path.read_text(encoding='utf-8-sig')
        for old, new in replacements:
            if code.count(old) != 1:
                raise RuntimeError(f'{path}: unexpected trace hook count for {old!r}')
            code = code.replace(old, new)
        for header in headers:
            shutil.copyfile(HERE / header, path.parent / header)
            code = f'#include "{header}"\n' + code
        path.write_text(code, encoding='utf-8')

    if audit:
        audit_instrument(src, edit)
        return
    price = 'pricing/src/'
    edit(price+'pricing_controller.cpp', [
        ('        impl_->donor.reset();\n        const auto began=Clock::now();',
         '        const auto traceCall=Trace::begin();\n        impl_->donor.reset();\n        const auto began=Clock::now();'),
        ('const RoundCosts costs(data,d,budget);',
         'const RoundCosts costs(data,d,budget);\n'
         '            Trace::t.active=costs.rank1.rules.size();\n'
         '            Trace::traceMemory(traceCall,data,d,costs);'),
        ('        return r;\n    }\n}', '        Trace::finish(traceCall,r,1+impl_->data.stage.externalStarts.size());\n        return r;\n    }\n}')
    ], 'memory_trace.hpp', 'pricing_trace.hpp')
    for side, file, check in [('fw','labeling_common.cpp','lm.dominates(workspace,a,b)'),
                              ('bw','labeling_backward.cpp','w.lm.dominates(memory,a,b)')]:
        t = 'Trace::t.'+side
        args = 'lm,workspace' if side=='fw' else 'w.lm,memory'
        changes = [('if(a.lmCount && !'+check+')return false;',
                    '++'+t+'.qualified;\n        if(a.lmCount && !'+check+'){++'+t+'.blocked;'
                    +t+'.explain('+args+',a,b);return false;}\n        ++'+t+'.success;'),
                   ('labels.push_back(std::move(l));', 'labels.push_back(std::move(l));'+t+'.keep(labels.back());')]
        if side == 'fw':
            cond = '!hasRfMemory || (a.visited & rfMask)==(b.visited & rfMask)'
            changes.append(('return '+cond+';', 'return ('+cond+') && '+t+'.yes();'))
        else:
            for level in ('Light','Heavy'):
                token = 'if(w.budget.options.level==PricingLevel::'+level+')return true;'
                changes.append((token,token.replace('return true;', 'return '+t+'.yes();')))
        edit(price+file,changes,'pricing_trace.hpp')
    edit(price+'labeling_bidirectional.cpp',[
        ('std::vector<StartPricingResult> answers(starts.size());','''
        // Count the partition before the lm-plan identity test. Do not merge searches.
        Trace::t.groups=groups.size();
        for(std::size_t i=0;i<groups.size();++i) {
            bool distinct=true;
            if(compareStarts)for(std::size_t j=0;j<i;++j)
                if(static_cast<const PhysicalKey&>(groups[i].key)==static_cast<const PhysicalKey&>(groups[j].key)) {
                    distinct=false;break;
                }
            Trace::t.physical+=distinct;
        }
        std::vector<StartPricingResult> answers(starts.size());'''),
        ('const auto& tail=b.labels[id];','++Trace::t.direct;const auto& tail=b.labels[id];')
    ],'pricing_trace.hpp')
    edit('cuts/src/cut_controller.cpp',[
        ('std::size_t mixedCount=0;', '''std::size_t mixedCount=0;
    std::vector<Cuts::CutColumnView> traceSupport;
    if(batch.options.mixedOnly)for(auto j:nonzero)
        traceSupport.push_back({local[j],lp.lambda[j],columns[j].route.startKey});'''),
        ('specs.emplace_back();for(int i:c.customers)', '''if(batch.options.mixedOnly)
            Trace::explain(c,found==previous.end()?nullptr:found->second,traceSupport,batch.options);
        specs.emplace_back();for(int i:c.customers)''')
    ],'residue_trace.hpp')
    shutil.copyfile(HERE/'replay_main.cpp',src/'solve_main.cpp')


def record_selection(out):
    """Test-only trace of signed support and the actual selected definitions in each round."""
    shutil.copyfile(HERE/'root_audit.hpp',out/'packages_dvrp/common/cuts/include/root_audit.hpp')
    path=out/'packages_dvrp/rank1_cuts/src/lm_src_controller.cpp'
    code=path.read_text(encoding='utf-8-sig')
    marker='result.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return result;'
    if code.count(marker)!=1:
        raise ValueError('unexpected lm separation boundary')
    hook=r'''if(o.mixedOnly) {
        const auto* file=std::getenv("DVRP_TRACE_SELECTED");
        if(!file || !*file)throw std::runtime_error("missing selection log");
        std::ofstream log(file,std::ios::app);
        log.exceptions(std::ios::failbit|std::ios::badbit);
        log<<std::setprecision(17)<<"ROUND n="<<n<<" pool="<<columns.size()
           <<" active="<<existing.size()<<" quota="<<o.mixedMaxUpdates
           <<" selected="<<result.candidates.size()<<" status="<<int(result.status)<<'\n';
        for(const auto& c:columns)if(c.weight!=0) {
            log<<"COL start="<<c.startKey<<" x="<<c.weight<<" path=";
            RootAudit::list(log,std::vector<int>(c.customers.begin(),c.customers.end()));
            log<<'\n';
        }
        for(const auto& item:result.candidates)
            RootAudit::row(log,"PICK",item.definition,item.violation);
    }
    '''
    path.write_text('#include "root_audit.hpp"\n'+code.replace(marker,hook+marker),encoding='utf8')


def build(out, cplex, audit=False, replay=False, selection=False):
    out.mkdir(parents=True, exist_ok=False)
    paths = subprocess.check_output(['git','ls-files','-z','--','packages_dvrp'],cwd=ROOT)
    hashes = {}
    for raw in paths.split(b'\0'):
        if not raw:
            continue
        rel = Path(raw.decode('utf8'))
        if 'instance' in rel.parts or rel.suffix.lower() not in (
                '.cpp','.hpp','.h','.c','.cc','.cmake','.inl','.ipp','.tpp','.inc','.in','.txt'):
            continue
        dest=out/rel
        dest.parent.mkdir(exist_ok=True,parents=True)
        shutil.copyfile(ROOT/rel,dest)
        hashes[rel.as_posix()]=hashlib.sha256(dest.read_bytes()).hexdigest()
    app=out/'packages_dvrp/application/dvrp'
    if replay or selection:
        shutil.copyfile(HERE/'replay_main.cpp',app/'src/solve_main.cpp')
        if selection:
            record_selection(out)
    else:
        instrument(app/'src',audit)
    (out/'trace_kind.txt').write_text('selection' if selection else 'root' if audit else 'replay' if replay else 'pricing',encoding='ascii')
    (out/'source_hashes.json').write_text(json.dumps(hashes,indent=2),encoding='utf8')
    cmd=['cmake','-S',str(app),'-B',str(out/'b'),'-DDVRP_BUILD_SOLVER=ON',
         '-DBUILD_TESTING=OFF','-DROUTEOPT_SOLVER=CPLEX','-DCMAKE_BUILD_TYPE=Release']
    if sys.platform=='win32':
        cmd.extend(['-G','Visual Studio 17 2022','-A','x64'])
    if cplex:
        cmd.append('-DCPLEX_ROOT='+str(cplex))
    subprocess.run(cmd, check=True)
    targets=['dvrp_solve','dvrp_audit_price','dvrp_audit_customer'] if audit else ['dvrp_solve']
    subprocess.run(['cmake','--build',str(out/'b'),'--config','Release','-j','1' if audit or replay or selection else '2','--target',*targets],check=True)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--cplex-root',type=Path)
    mode=cli.add_mutually_exclusive_group()
    mode.add_argument('--root-audit',action='store_true',help='Terminal pure-mixed root and post-solve separation only')
    mode.add_argument('--replay-only',action='store_true',help='Run a single stage with no diagnostic hooks')
    mode.add_argument('--record-selection',action='store_true',help='Stage replay with signed support and selected rows')
    args=cli.parse_args()
    build(args.directory.resolve(),args.cplex_root,args.root_audit,args.replay_only,args.record_selection)
