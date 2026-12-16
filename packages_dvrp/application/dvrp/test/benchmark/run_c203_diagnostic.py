"""C203/R211 paired trace: private source copies, CPLEX/no-u, serial 30 min each.

python -B packages_dvrp/application/dvrp/test/benchmark/run_c203_diagnostic.py
Use --prepare-only to build without solving; --output <printed-dir> --resume
continues interrupted preparation or pending runs. No production source edits.
"""
import argparse
import csv
import ctypes
from datetime import datetime
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
import run_routeopt_baseline as b
import run_alignment as a
import run_static_gap as gap
import run_dvrp_overnight as night
import static_gap_baseline as baseline
import c203_trace_patch as patch

ROOT = b.ROOT
SCHEMA = 6
TOOL_HASHES = dict(a.LOADED_TOOL_HASHES)
for _module in (night, gap, patch):
    TOOL_HASHES[str(Path(_module.__file__).resolve())] = b.digest(_module.__file__)
TOOL_HASHES[str(Path(__file__).resolve())] = b.digest(__file__)
_r211_entry=Path(__file__).with_name('run_r211_diagnostic.py')
TOOL_HASHES[str(_r211_entry.resolve())]=b.digest(_r211_entry)


def configuration(args, saved=None):
    cfg = dict(case='c203', seconds=1800., memoryMiB=6144., cpuMask=1, validation='smoke')
    if saved:
        cfg.update(saved)
    for attr, key in [('case', 'case'), ('seconds', 'seconds'), ('memory_mib', 'memoryMiB'),('validation','validation')]:
        value = getattr(args, attr, None)
        if value is not None:
            if saved and value != saved[key]:
                raise ValueError('Resume configuration differs: ' + key)
            cfg[key] = value
    if cfg['case'] not in ('c101', 'c203', 'r211'):
        raise ValueError('Only C101, C203 and R211 are supported')
    if cfg['validation'] not in ('smoke','full','none'):
        raise ValueError('validation must be smoke, full or none')
    for key, lo, hi in [('seconds', 3, 1800), ('memoryMiB', 128, 6144)]:
        if not math.isfinite(cfg[key]) or not lo <= cfg[key] <= hi:
            raise ValueError(f'{key} must be finite in [{lo}, {hi}]')
    return cfg


def source_names():
    # Explicit source scope: no research, AGENTS, Java or benchmark results.
    names = b.git('-c', 'core.longpaths=true', 'ls-files', '-z', '--cached', '--others',
                  '--exclude-standard', '--', 'packages_dvrp').split('\0')
    return sorted({p for p in names if p and (ROOT/p).is_file() and
                   not set(Path(p).parts).intersection(('build', 'bin', 'instance', '__pycache__'))})


def reader_fixtures():
    # Full CTest validates the two corpora separately, in their original subdirectories.
    root = ROOT / 'packages_dvrp/application/dvrp/instance'
    return [p.relative_to(ROOT).as_posix()
            for folder in ('legacy_java', 'chen_xu_2006_event_v1')
            for p in (root / folder).glob('*.txt') if p.is_file()]


def routeopt_names():
    names = [p for p in b.tracked('packages') if
             not set(Path(p).parts).intersection(('build','bin','instance','.git'))]
    for folder in ('packages/external/boost','packages/external/eigen',
                   'packages/external/xgb/include','packages/application/cvrp/lib/hgs/include',
                   'packages/application/cvrp/model'):
        names += [p.relative_to(ROOT).as_posix() for p in (ROOT/folder).rglob('*') if p.is_file()]
    for name in ('packages/external/cvrpsep/obj/Release/cvrpsep.lib',
                 'packages/external/xgb/lib/xgboost.lib','packages/external/xgb/lib/xgboost.dll',
                 'packages/application/cvrp/lib/hgs/lib/hgscvrp.lib'):
        if not (ROOT/name).is_file():raise ValueError('Missing prebuilt dependency: '+name)
        names.append(name)
    return sorted(set(names))


def copy_files(names, target):
    before = b.hashes(ROOT, names)
    for index, name in enumerate(names):
        dst = b.child_path(target, name)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT/name, dst)
        if index and index%1000==0:
            print(f'  copied {index}/{len(names)} files to {target.name}',flush=True)
    if b.changed(ROOT, before) or b.changed(target, before):
        raise ValueError('Source changed while copying; retry preparation after code edits finish')
    return before


def set_runtime(source, application, target, runtime):
    path = source/application/'CMakeLists.txt'
    with path.open('a', encoding='utf-8', newline='\n') as f:
        f.write('\n# Diagnostic copy only: separate runtime.\nset_target_properties(' + target +
                ' PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE "' + runtime.as_posix() + '")\n')


def prepare(out, cfg, cplex_arg):
    attempt = gap.next_attempt(out, 'prepare')
    short = Path(tempfile.mkdtemp(prefix='cd-', dir=ROOT/'build'))
    b.dump(attempt/'build-location.json', dict(root=str(short)))
    print('Private build root: ' + str(short), flush=True)
    if cfg['validation']!='none':
        # Fail fast on isolation/anchor/audit regressions before a long build.
        for pattern in ('test_c203_diagnostic.py','test_run_dvrp_overnight.py'):
            command=[sys.executable,'-B','-m','unittest','discover','-s',
                str(ROOT/'packages_dvrp/application/dvrp/test/benchmark'),'-p',pattern]
            b.logged_command(command,attempt/('validation-python-'+pattern.removeprefix('test_')+'.log'),ROOT)
    ro, dv = short/'ro', short/'dv'
    ro.mkdir(); dv.mkdir()
    # Vendor headers and prebuilt libs are copied; executable source is replaced
    # with verified tag blobs, never the possibly different workspace code.
    vendor_names = routeopt_names()
    protected = copy_files(vendor_names, ro)
    current_names=source_names()
    if cfg['validation']=='full':
        current_names += reader_fixtures()
    current = copy_files(sorted(set(current_names)), dv)
    protected.update(current)
    tag = b.git('rev-parse', baseline.TAG+'^{commit}').strip()
    texts = baseline._tag_texts(ROOT, tag)
    for file in (ro/'packages/application/cvrp/src').rglob('*.cpp'):
        if file.relative_to(ro).as_posix() not in texts:
            raise ValueError('Executable source outside fixed tag: '+str(file))
    tag_hashes = {name:hashlib.sha256(text.encode('utf-8')).hexdigest()
                  for name,text in texts.items()}
    for name, text in texts.items():
        dst = ro/name
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(text, encoding='utf-8', newline='\n')
    for model in (ro/'packages/application/cvrp/model').glob('*.bin'):
        name=model.relative_to(ro).as_posix()
        model.write_bytes(baseline._git(ROOT,'show',tag+':'+name))
    # This pair is type2 SINGLE_RESOURCE, identical to the adopted CPLEX control.
    b.check_profile(ro)
    b.atomic_text(attempt/'routeopt-trace.patch', patch.patch_tree(ro, 'routeopt'))
    b.atomic_text(attempt/'dvrp-trace.patch', patch.patch_tree(dv, 'dvrp'))
    audit_tools = a.freeze_audit_tools(attempt, TOOL_HASHES)
    inputs, _ = a.freeze_inputs(attempt, [cfg['case']])
    ref = ROOT/'reference/benchmark-reference/benchmark-reference.csv'
    protected[ref.relative_to(ROOT).as_posix()] = b.digest(ref)
    shutil.copy2(ref, attempt/'reference.csv')
    protected[inputs[cfg['case']]['source']] = inputs[cfg['case']]['sourceHash']
    cplex, zlib = b.local_dependencies(cplex_arg)
    dependencies = {str(p):b.digest(p) for folder,patterns in
        ((cplex,('include/ilcplex/*.h','lib/x64_windows_msvc14/stat_mda/cplex*.lib','bin/x64_win64/cplex*.dll')),
         (zlib,('include/zlib.h','lib/*z*.lib','bin/zlib.dll')))
        for pattern in patterns for p in folder.glob(pattern) if p.is_file()}
    runtime_ro, runtime_dv = short/'rr', short/'dr'
    set_runtime(ro, Path('packages/application/cvrp'), 'cvrp', runtime_ro)
    set_runtime(dv, Path('packages_dvrp/application/dvrp'), 'dvrp_solve', runtime_dv)
    source_hashes = {str(folder): gap.file_hashes(folder) for folder in (ro, dv)}
    # Save provenance before build; failed preparation is inspectable.
    b.dump(attempt/'source.json', dict(tag=baseline.TAG, tagCommit=tag, current=current,
        tagTextHashes=tag_hashes, patched=source_hashes))
    commands = []
    for engine, source, build, app, target in (
        ('routeopt', ro, short/'r', 'packages/application/cvrp', 'cvrp'),
        ('dvrp', dv, short/'d', 'packages_dvrp/application/dvrp', 'dvrp_solve')):
        configure = ['cmake', '-S', str(source/app), '-B', str(build), '-G', 'Visual Studio 17 2022',
            '-A', 'x64', '-DCMAKE_BUILD_TYPE=Release', '-DROUTEOPT_SOLVER=CPLEX',
            '-DCPLEX_ROOT='+str(cplex), '-DBUILD_TESTING=OFF']
        if engine == 'routeopt':
            configure += ['-DLABEL_ASSIGN_OVERRIDE=640000', '-DENABLE_VALGRIND_MEM_CHECK=OFF',
                          '-DZLIB_ROOT='+str(zlib)]
        else:
            configure += ['-DDVRP_BUILD_SOLVER=ON']
        compile_cmd = ['cmake', '--build', str(build), '--config', 'Release', '--target', target, '--parallel', '4']
        commands.extend([configure, compile_cmd])
        b.dump(attempt/'build-commands.json', commands)
        b.logged_command(configure, attempt/(engine+'-configure.log'), short)
        if engine=='routeopt':
            cache=b.read_cache(build/'CMakeCache.txt')
            for key in ('XGB_LIBRARY','HGS_LIBRARY','CVRPSEP_LIBRARY','XGB_INCLUDE_DIR','HGS_INCLUDE_DIR'):
                if not Path(cache.get(key,'')).resolve().is_relative_to(source):
                    raise ValueError('Build escaped frozen dependency: '+key)
        b.logged_command(compile_cmd, attempt/(engine+'-build.log'), short)
    dlls = sorted((cplex/'bin/x64_win64').glob('cplex*.dll'))
    if len(dlls) != 1:
        raise ValueError('Expected one installed CPLEX DLL')
    for runtime in (runtime_ro,runtime_dv):
        shutil.copy2(dlls[0],runtime/dlls[0].name)
    if cfg['validation']!='none':
        # Independent build tree; never overwrite the frozen production program.
        tests=short/'tests'
        check_config=['cmake','-S',str(dv/'packages_dvrp/application/dvrp'),'-B',str(tests),
            '-G','Visual Studio 17 2022','-A','x64','-DCMAKE_BUILD_TYPE=Release',
            '-DROUTEOPT_SOLVER=CPLEX','-DCPLEX_ROOT='+str(cplex),'-DBUILD_TESTING=ON',
            '-DDVRP_BUILD_SOLVER=ON','-DDVRP_BUILD_PRICING_TESTS=ON','-DDVRP_BUILD_BP_SOLVER_TESTS=ON',
            '-DDVRP_BUILD_RMP_TESTS=ON']
        if cfg['validation']=='full':
            check_config += ['-D'+name+'=ON' for name in ('DVRP_BUILD_REFERENCE_SOLVER','DVRP_BUILD_RMP_TESTS',
                'DVRP_BUILD_ROOT_CG_TESTS','DVRP_BUILD_BRANCHING_TESTS','DVRP_BUILD_BRANCHING_CG_TESTS',
                'DVRP_BUILD_BP_TESTS','DVRP_BUILD_SIMULATION_TESTS')]
        check_build=['cmake','--build',str(tests),'--config','Release','--parallel','4']
        if cfg['validation']=='smoke':
            check_build += ['--target','dvrp_solver_profile_test','dvrp_bidirectional_test',
                'dvrp_bidirectional_solver_test','dvrp_pricing_replay','dvrp_node_session_test',
                'dvrp_rmp_reuse_test','dvrp_cut_bp_test','dvrp_rank1_default_test']
        commands.extend([check_config,check_build]);b.dump(attempt/'build-commands.json',commands)
        print('Building user-run validation targets...',flush=True)
        b.logged_command(check_config,attempt/'validation-configure.log',short)
        b.logged_command(check_build,attempt/'validation-build.log',short)
        for exe in tests.rglob('*.exe'):
            shutil.copy2(dlls[0],exe.parent/dlls[0].name)
        ctest=['ctest','--test-dir',str(tests),'-C','Release','--output-on-failure','-j','1']
        if cfg['validation']=='smoke':
            ctest += ['-R',r'^dvrp_(solver_profile_.*|rank1_default_separation|bidirectional_routeopt|bidirectional_solver_routeopt|node_session_(lifecycle|alignment)|rmp_reuse_domain|cut_bp_routeopt_schedule(_rcc|_lm|_transition)?)$']
        print('Running correctness gate before the 30-minute pair...',flush=True)
        b.logged_command(ctest,attempt/'validation-ctest.log',short)
        b.dump(attempt/'validation.json',dict(mode=cfg['validation'],status='passed',commands=[check_config,check_build,ctest],
            note='Executed by the user-run script; no pre-delivery passing result is assumed.'))
    for runtime in (runtime_ro, runtime_dv):
        shutil.copy2(dlls[0], runtime/dlls[0].name)
    shutil.copy2(zlib/'bin/zlib.dll',runtime_ro/'zlib.dll')
    shutil.copytree(ro/'packages/application/cvrp/model',runtime_ro/'model')
    if any(b.changed(Path(folder), hashes) for folder, hashes in source_hashes.items()):
        raise ValueError('Private source changed while building')
    if b.changed(ROOT, protected):
        raise ValueError('Protected source/input changed during preparation')
    if any(not Path(p).is_file() or b.digest(p)!=sha for p,sha in dependencies.items()):
        raise ValueError('Solver SDK/link dependency changed during build')
    frozen = {str(folder): gap.file_hashes(folder) for folder in (runtime_ro, runtime_dv)}
    host = b.host_info()
    # Compare a language-independent scheme identifier, not a localized powercfg line.
    host['powerPlan'] = power_id(host['powerPlan'])
    manifest = dict(schema=SCHEMA, created=datetime.now().astimezone().isoformat(),
        config=cfg, tag=baseline.TAG, tagCommit=tag, head=b.git('rev-parse', 'HEAD').strip(),
        preparation=attempt.relative_to(out).as_posix(), shortRoot=str(short), host=host,
        inputs=inputs, protected=protected, currentSource=current, sources=source_hashes,
        runtime=frozen, executables=dict(routeopt=str(runtime_ro/'cvrp.exe'), dvrp=str(runtime_dv/'dvrp_solve.exe')),
        tools=audit_tools, evidence=gap.file_hashes(attempt),
        dependencies=dependencies,
        profiles=dict(routeopt=baseline.PROFILES['type2'], dvrp=dict(profile='aligned', extra=night.RECENT)),
        note='Instrumented diagnostic pair; nested timers and different master/resource strategies are not identical pricing inputs.')
    b.dump(out/'manifest.json', manifest)
    b.dump(out/'ready.json', dict(manifestHash=b.digest(out/'manifest.json')))
    return manifest


def power_id(value):
    found = re.search(r'[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}', value)
    return found[0].lower() if found else value


def verify(out, m):
    if m['schema'] != SCHEMA or b.read_json(out/'ready.json')['manifestHash'] != b.digest(out/'manifest.json'):
        raise ValueError('Manifest/ready mismatch')
    for folder, hashes in {**m['sources'], **m['runtime']}.items():
        if b.changed(Path(folder), hashes):
            raise ValueError('Frozen source/runtime changed: ' + folder)
    attempt = out/m['preparation']
    if b.changed(attempt, m['evidence']) or b.changed(ROOT, m['protected']):
        raise ValueError('Protected source/input or preparation evidence changed')
    a.verify_audit_tools(attempt, m['tools'])
    host = b.host_info(); host['powerPlan'] = power_id(host['powerPlan'])
    if any(host[k] != m['host'][k] for k in ('platform', 'cpu', 'logicalCpus', 'powerPlan')):
        raise ValueError('Machine/power scheme changed; use another batch')


def parse_trace(log, allow_truncated_tail=False):
    log = re.sub(r'\x1b\[[0-9;]*m', '', log)
    events = []
    lines=log.splitlines(keepends=True)
    for index,line in enumerate(lines):
        if not line.startswith('DIAG '):
            continue
        # A hard process cutoff may split the last cout record. Only discard
        # an unterminated tail when the monitor actually recorded interruption.
        if allow_truncated_tail and index==len(lines)-1 and not line.endswith(('\n','\r')):
            continue
        line=line.rstrip('\r\n')
        values = dict(re.findall(r'(\w+)=([^ ]+)', line))
        for name, value in list(values.items()):
            if name in ('engine', 'event'):
                continue
            number = float(value)
            if not math.isfinite(number):
                raise ValueError('Nonfinite trace field: '+name)
            values[name] = number
        if not {'engine', 'event', 't', 'call'} <= values.keys():
            raise ValueError('Malformed trace record')
        events.append(values)
    return events


def trace_summary(events):
    starts, ends = {}, {}
    for e in events:
        if e['event'] == 'pricing_begin':
            if e['call'] in starts:
                raise ValueError('Duplicate pricing call ID')
            starts[e['call']] = e
        if e['event'] == 'pricing_end':
            if e['call'] in ends or e['call'] not in starts:
                raise ValueError('Unpaired/duplicate pricing end')
            ends[e['call']] = e
    expensive = sorted(({**starts[k],**e} for k,e in ends.items()),key=lambda e:e['seconds'],reverse=True)[:10]
    last=events[-1]['t'] if events else 0
    unfinished=[dict(e,elapsedAtLastEvent=max(0.,last-e['t'])) for k,e in starts.items() if k not in ends]
    nodes=[]
    for e in events:
        if e['event']=='node_begin':nodes.append(dict(e,ended=False))
        elif e['event']=='node_end':
            matches=[n for n in nodes if n['node']==e['node'] and not n['ended']]
            if len(matches)!=1:raise ValueError('Unpaired/duplicate node end')
            matches[0].update(e,ended=True,beginTime=matches[0]['t'])
    return dict(pricingCalls=len(starts), completedCalls=len(ends),
                unfinished=unfinished,nodes=nodes,
                expensiveCalls=expensive, lastEvent=events[-1] if events else None,
                pricingSeconds=sum(e['seconds'] for e in ends.values()),
                pricingByLevel={str(level):dict(calls=sum(e.get('level')==level for e in starts.values()),
                    completed=sum(e.get('level')==level for e in ends.values()),
                    seconds=sum(e['seconds'] for e in ends.values() if e.get('level')==level)) for level in (0,1,2)},
                boundObservations=[e for e in events if e['event']=='bounds'])


SOURCES={1:'CG整数LP',2:'CG限时池MIP',3:'BP全局账本接收',
         101:'RouteOpt整数LP',102:'RouteOpt整数修复',104:'RouteOpt最终MIP'}


def audit_incumbents(work,events,stage,reference,engine):
    """Independent physical witness checks, NOT production route validation.

    Diagnostic snapshots never replace the final solver status/bound receipt.
    """
    records=[];errors=[];ids=set()
    epoch=next((e['t'] for e in events if e['event']=='solve_begin'),0.)
    for e in events:
        if e['event']!='incumbent':continue
        try:
            wid=e['witness']
            if wid<1 or wid!=int(wid) or wid in ids:raise ValueError('Invalid/duplicate witness ID')
            ids.add(wid);name='incumbent-'+str(int(wid))+'.json'
            obj=b.read_json(work/name)
            if obj.get('engine')!=engine or e['engine']!=engine:raise ValueError('Witness engine mismatch')
            if type(obj.get('scope')) is not int or obj['scope'] not in (0,1):raise ValueError('Invalid witness scope')
            if type(obj.get('node')) is not int or type(obj.get('source')) is not int:
                raise ValueError('Invalid witness node/source')
            for k in ('node','scope','source','upper'):
                if obj.get(k)!=e.get(k):raise ValueError('Witness/event metadata mismatch: '+k)
            if not math.isfinite(obj['upper']) or obj['upper']<0:raise ValueError('Invalid witness cost')
            if not math.isfinite(obj['t']) or obj['t']<0 or obj['t']>e['t']+1e-6:
                raise ValueError('Invalid witness time')
            routes=obj['routes']
            if not isinstance(routes,list) or not routes:raise ValueError('Empty witness routes')
            lines=[]
            for route in routes:
                if type(route.get('start')) is not int or not isinstance(route.get('customers'),list):
                    raise ValueError('Invalid route shape')
                if not all(type(i) is int for i in route['customers']):raise ValueError('Noninteger customer')
                lines.append('ROUTE start='+str(route['start'])+' customers=['+
                             ','.join(map(str,route['customers']))+']')
            if not b.check_witness('\n'.join(lines),stage,obj['upper']):raise ValueError('Independent route audit failed')
            if obj['upper']<reference-b.TOL:raise ValueError('Verified witness improves reference: review')
            records.append(dict(time=max(0.,obj['t']-epoch),node=obj['node'],scope=obj['scope'],
                scopeName='tree' if obj['scope']==0 else 'node-CG',source=obj['source'],
                sourceName=SOURCES.get(obj['source'],'unknown'),upper=obj['upper'],verified=True,
                referenceMatch=abs(obj['upper']-reference)<=b.TOL,file=name,sha256=b.digest(work/name)))
        except (OSError,ValueError,KeyError,TypeError,AssertionError,OverflowError) as exc:
            errors.append('Intermediate witness audit: '+str(exc))
    records.sort(key=lambda x:x['time'])
    adopted=[r for r in records if r['scope']==0]
    if any(current['upper']>previous['upper']+1e-5 for previous,current in zip(adopted,adopted[1:])):
        errors.append('Adopted global incumbent became worse')
    return dict(records=records,errors=errors,validated=len(records),
        bestDiscovered=min((r['upper'] for r in records),default=None),
        bestAdopted=min((r['upper'] for r in adopted),default=None),
        firstFeasible=records[0]['time'] if records else None,
        firstReference=next((r['time'] for r in records if r['referenceMatch']),None),
        unlinkedFiles=[p.name for p in work.glob('incumbent-*.json')
                       if p.name not in {r['file'] for r in records}])


def write_event_table(work,name,records):
    b.atomic_text(work/(name+'.jsonl'),''.join(json.dumps(e,allow_nan=False)+'\n' for e in records))
    stream=io.StringIO(newline='');fields=sorted({k for e in records for k in e})
    writer=csv.DictWriter(stream,fieldnames=fields);writer.writeheader();writer.writerows(records)
    b.atomic_text(work/(name+'.csv'),stream.getvalue())


def report(out, m, rows):
    latest = {r['engine']:r for r in rows}
    revision = (latest.get('dvrp',{}).get('profile') or {}).get('profile_revision','待记录')
    rows = list(latest.values())
    complete = len(rows)==2 and all(r['execution']['stopReason']!='Interrupted' for r in rows)
    lines = ['# '+m['config']['case'].upper()+'隔离诊断结果', '', '状态：'+('已完成运行' if complete else '准备/运行中'), '',
        f"实例：{m['config']['case']}，完整100客户静态VRPTW；CPLEX/no-u/单线程，串行各上限{m['config']['seconds']:g}秒。", '',
        f'这是加日志后的诊断时间，不替换固定性能基准。DVRP使用aligned revision {revision}主链候选，双方同一物理输入；车辆下界行、两阶段启动及适配实现仍有差别，轮次与对偶不一一对应。', '',
        '| 程序 | 状态 | 秒 | UB | LB | 路线核查 | 定价调用/结束 |', '|---|---|---:|---:|---:|---|---|']
    for r in rows:
        t=r['trace'];x=r['execution']
        lines.append(f"| {r['engine']} | {r['status']} | {x['wallSeconds']:.3f} | {r.get('ub')} | {r.get('lb')} | {r.get('validated')} | {t['pricingCalls']}/{t['completedCalls']} |")
    for r in rows:
        lines += ['', '## '+r['engine'], '', '未结束定价调用：`'+json.dumps(r['trace']['unfinished'], ensure_ascii=False)+'`', '',
                  '最后进展：`'+json.dumps(r['trace']['lastEvent'], ensure_ascii=False)+'`', '',
                  '| 慢调用 | 实际节点 | 树节点 | 层级 | 秒 | 候选 | 标签 | 支配 | 拼接秒 |', '|---|---:|---:|---|---:|---:|---:|---:|---:|']
        for e in r['trace']['expensiveCalls']:
            lines.append('| '+' | '.join(str(e.get(k,'—')) for k in ('call','node','tree_node','level','seconds','candidates','labels','dominance','join_seconds'))+' |')
        witness=r.get('incumbents',{})
        lines += ['', '### 定价层级（只累计已结束调用）', '',
                  '| 层级 | 开始/结束 | 累计秒 |','|---|---|---:|']
        for level,z in r['trace'].get('pricingByLevel',{}).items():
            lines.append(f"| {('LIGHT','HEAVY','EXACT')[int(level)]} | {z['calls']}/{z['completed']} | {z['seconds']:.3f} |")
        lines += ['', '### 独立核查的整数上界变化', '',
            '节点CG发现与树账本采用分列；前者不表示树从该时刻就已用它剪枝。中间见证不替代最终最优性证明。', '',
            '| 求解内秒 | 节点 | 范围 | 来源 | 已核查成本 |','|---:|---:|---|---|---:|']
        for w in witness.get('records',[]):
            lines.append(f"| {w['time']:.3f} | {w['node']} | {w['scopeName']} | {w['sourceName']} | {w['upper']:.7g} |")
        lines += ['', '最早可行见证秒：`'+str(witness.get('firstFeasible'))+
            '`；最早达到参考秒：`'+str(witness.get('firstReference'))+'`。', '',
            '### 树节点时间线', '', '| 节点 | 已结束 | 节点秒 | CG状态/节点值 |', '|---:|---|---:|---|']
        for n in r['trace'].get('nodes',[]):
            status=n.get('cg_status',n.get('node_value','NA'))
            if n.get('has_cg_status')==0:status='NA'
            lines.append('| '+' | '.join(str(n.get(k,'NA')) for k in ('node','ended','seconds'))+
                         ' | '+str(status)+' |')
        if r['engine']=='dvrp' and r.get('metrics'):
            metrics=r['metrics']
            lines += ['', '列生命周期：LP清理调用 `'+str(metrics.get('lp_cleanup_calls','NA'))+
                '`，删除真实列 `'+str(metrics.get('lp_columns_removed','NA'))+
                '`；历史目录当前/峰值/回收 `'+str(metrics.get('catalog_routes','NA'))+' / '+
                str(metrics.get('catalog_peak_routes','NA'))+' / '+str(metrics.get('catalog_retired_routes','NA'))+'`。',
                '目录统计是当前存活/峰值，不是累计供列；节点闭合前可以尚未登记继承列。']
        if r.get('errors'):
            lines += ['', '需审阅：'+'；'.join(r['errors'])]
        if r['trace'].get('truncatedTail'):
            lines += ['', '外部中断截断了最后一条日志，已保留原文；该半条不作为完整事件。']
    lines += ['', '## 阅读方式与边界', '',
        '- `runs/*/attempt-*/trace.jsonl`保存所有事件；`trace.csv`便于筛选，stdout/stderr保留原文。',
        '- `upper_bounds.jsonl/csv`只列独立核查的整数见证；`bound_observations.jsonl/csv`是观测值。原版节点/全局报表值未独立认证，不冒充新下界证明。',
        '- pricing的node是实际定价节点，tree_node是当时真正处理的树节点；原版强分支试探可能不同，不能混算正式子节点工作。',
        '- 不完整定价仅列最后观察到的耗时下界，没有完整返回就不发布最小rc证明。',
        '- pricing_begin/end界定调用；DVRP的cg_end是LP轮次，原版pricing_begin包含相应LP时间和列/行数。',
        '- level：两边0=LIGHT、1=HEAVY、2=EXACT；DVRP phase：0=可行性、1=成本。',
        '- DVRP每5秒检查点输出累计工作量；原版每桶完成输出进度。被硬截止的调用没有结束事件，不能记成零耗时或闭合。',
        '- 标签计数语义不同：DVRP labels为generatedLabels；原版pool_index是共享池索引，不能直接作同口径标签比。原版支配量在labeling_end，拼接量在join_end。',
        '- forward/backward/join等为嵌套计时；join可能包含启发式，不能直接与EXACT相加或相减归因。',
        '- 最小值只有has_minimum=1且Complete的EXACT返回才是完整证据。原版complete字段是既有控制器标志，不能单独当全局最优证明。',
        '- 首两次无分支、无割的EXACT输入保存为runs/dvrp/attempt-*/pricing-replay-*.txt；未出现该类调用时没有快照，不省略割/分支冒充同输入。',
        '- 下一步先看根/子节点、上界来源和昂贵调用，再考虑同域重放；本脚本不声称自动证明速度差的因果。', '']
    b.dump(out/'summary.json', dict(config=m['config'], rows=rows, complete=complete,
        needsReview=any(r.get('errors') for r in rows)))
    b.atomic_text(out/'summary.md', '\n'.join(lines))


def execute(out, m, rows):
    cfg=m['config'];attempt=out/m['preparation'];case=cfg['case']
    record=m['inputs'][case];stage=b.load_input(attempt/record['original'])
    reference=b.references(attempt/'reference.csv')[case]
    for engine in ('routeopt', 'dvrp'):
        if any(r['engine']==engine and r['execution']['stopReason']!='Interrupted' for r in rows):
            continue
        verify(out,m)
        work=gap.next_attempt(out/'runs'/engine, 'attempt')
        exe=m['executables'][engine]
        if engine=='routeopt':
            shutil.copytree(Path(exe).parent/'model',work/'model')
        command=([exe,str(attempt/record['original'])] if engine=='routeopt' else
                 night.command_for(exe, attempt/record['dvrp'], dict(variant='current'), cfg))
        b.dump(work/'command.json', command)
        print(f'{engine}: {case}, up to {cfg["seconds"]:g}s; logs: {work}',flush=True)
        pinned=False
        def monitor(p):
            nonlocal pinned
            if not pinned:
                if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(p._handle),ctypes.c_size_t(cfg['cpuMask'])):
                    if p.poll() is not None:return None
                    raise OSError('CPU affinity failed')
                pinned=True
            return b.peak_memory(p)
        x=b.run_process(command,work,cfg['seconds'],cfg['memoryMiB'],memory_reader=monitor)
        x['affinityApplied']=pinned;b.dump(work/'execution.json',x)
        log=(work/'stdout.log').read_text(encoding='utf-8',errors='replace')
        r=(b.assess(log,x['exit'],x['stopReason'],stage,reference,case) if engine=='routeopt' else
           a.assess(log,x,stage,reference,'aligned'))
        if engine=='dvrp' and r.get('profile'):
            night.check_echo(r,'current',cfg)
            for key,value in dict(profile_revision='10',rank1_search='adaptive',cut_schedule='routeopt',domain_updates='true',pool_mip='false',column_lifecycle='true',routeopt_schedule='true',softbox='true',
                resource_mode='single',routeopt_supply='true',frontier_joins='true',batch_size='30').items():
                if r['profile'].get(key)!=value:
                    r['errors'].append('Alignment configuration differs: '+key)
        try:
            events=parse_trace(log,allow_truncated_tail=bool(x['stopReason']))
            if any(e['engine']!=engine for e in events):raise ValueError('Mixed-engine trace')
            trace=trace_summary(events)
        except ValueError as exc:
            r['errors'].append('Trace audit: '+str(exc));events=[];trace=trace_summary([])
        if not events and not x['stopReason']:r['errors'].append('Missing diagnostic events')
        if not any(e['event']=='node_begin' for e in events) and not x['stopReason']:
            r['errors'].append('Missing tree node observations')
        incumbent_audit=audit_incumbents(work,events,stage,reference,engine)
        r['incumbents']=incumbent_audit;r['errors'].extend(incumbent_audit['errors'])
        if r.get('validated') and not incumbent_audit['records']:
            r['errors'].append('Final witness exists but intermediate incumbent observations are missing')
        if r.get('lb') is not None and incumbent_audit['bestDiscovered'] is not None:
            if r['lb']>incumbent_audit['bestDiscovered']+b.TOL:
                r['errors'].append('Final global LB exceeds independently verified intermediate witness')
        if engine=='dvrp' and r.get('reportedStatus') and not r.get('metrics'):
            r['errors'].append('Missing final METRICS record')
        if not pinned and x['stopReason']!='Interrupted':r['errors'].append('Affinity not applied')
        if r['errors']:
            r['optimal']=False
            if not x['stopReason'] and x['exit']==0:r['status']='AuditFailure'
        tail=re.sub(r'\x1b\[[0-9;]*m','',log).splitlines()
        trace['truncatedTail']=bool(x['stopReason'] and tail and tail[-1].startswith('DIAG ')
                                    and not log.endswith(('\n','\r')))
        r.update(engine=engine,execution=x,trace=trace,attempt=work.relative_to(out).as_posix())
        write_event_table(work,'trace',events)
        write_event_table(work,'upper_bounds',incumbent_audit['records'])
        write_event_table(work,'bound_observations',trace.get('boundObservations',[]))
        r['evidence']={p.relative_to(out).as_posix():b.digest(p) for p in work.rglob('*') if p.is_file()}
        rows.append(r);b.save_records(out,rows);report(out,m,rows);verify(out,m)
        print(f'  {r["status"]} {x["wallSeconds"]:.2f}s audit={r.get("validated")} UB={r.get("ub")} LB={r.get("lb")}',flush=True)
        if x['stopReason']=='Interrupted':return 130
        if r['errors']:raise ValueError('Review required: '+'; '.join(r['errors']))
    return 0


def main(argv=None, *, default_case='c203',default_validation='smoke'):
    if hasattr(sys.stdout,'reconfigure'):sys.stdout.reconfigure(encoding='utf-8',errors='replace')
    p=argparse.ArgumentParser(description=default_case.upper()+' isolated RouteOpt/DVRP pair; CPLEX/no-u, serial 30 min each')
    p.add_argument('--output');p.add_argument('--resume',action='store_true')
    p.add_argument('--prepare-only',action='store_true')
    p.add_argument('--case',choices=('c203','c101','r211'));p.add_argument('--seconds',type=float)
    p.add_argument('--memory-mib',type=float);p.add_argument('--cplex-root')
    p.add_argument('--validation',choices=('smoke','full','none'),
                   help='Optional user-run gates: smoke/full/none; C203 default smoke, R211 shortcut default none')
    args=p.parse_args(argv)
    if os.name!='nt':p.error('Windows build/monitor required; script tests are portable')
    if sys.flags.optimize:p.error('Do not use -O: independent route checks use assertions')
    if b.git('branch','--show-current').strip()!='dvrp':raise ValueError('Run on dvrp')
    if args.resume and not args.output:p.error('--resume requires --output')
    if not args.resume:
        if args.case is None:args.case=default_case
        if args.validation is None:args.validation=default_validation
    prefix=(args.case or default_case)+'-diag-'
    out=b.child_path(ROOT/'build',Path(args.output or ('build/'+prefix+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))).resolve())
    if out.exists() and any(out.iterdir()) and not args.resume:
        raise ValueError('Existing batch: use --resume or omit --output for a new unique directory')
    if args.resume and not out.is_dir():raise ValueError('Resume directory does not exist')
    out.mkdir(parents=True,exist_ok=True)
    print('Output: '+str(out),flush=True)
    lock_root=ROOT/'build/alignment-performance-lock';lock_root.mkdir(parents=True,exist_ok=True)
    with b.run_lock(lock_root), b.run_lock(out):
        awake=bool(ctypes.windll.kernel32.SetThreadExecutionState(0x80000001))
        if not awake:print('WARNING: could not prevent idle sleep; keep the machine awake.',flush=True)
        try:
            return run_batch(out,args)
        finally:
            if awake:ctypes.windll.kernel32.SetThreadExecutionState(0x80000000)


def run_batch(out,args):
    if (out/'ready.json').is_file():
        m=b.read_json(out/'manifest.json');configuration(args,m['config']);verify(out,m)
    else:
        request=out/'request.json'
        if request.is_file():
            record=b.read_json(request)
            if record.get('schema')!=SCHEMA:raise ValueError('Diagnostic protocol changed; use a NEW batch')
            cfg=configuration(args,record['config'])
        else:
            if args.resume:raise ValueError('No saved preparation configuration; use a NEW batch')
            cfg=configuration(args);b.dump(request,dict(schema=SCHEMA,config=cfg))
        m=prepare(out,cfg,args.cplex_root);verify(out,m)
    rows=night.load_rows(out)
    if any(r.get('errors') for r in rows):raise ValueError('Previous review failure retained; inspect summary')
    # Interrupted attempt stays as evidence but is replaced only in the derived summary.
    active=[r for r in rows if r['execution']['stopReason']!='Interrupted']
    report(out,m,active)
    if args.prepare_only:return 0
    try:return execute(out,m,rows)
    finally:
        verify(out,m)
        print('Send back: '+str(out/'summary.md')+' and '+str(out/'summary.json'),flush=True)


if __name__=='__main__':
    try:sys.exit(main())
    except KeyboardInterrupt:sys.exit('Interrupted; evidence kept. Resume with the same output directory.')
    except (OSError,ValueError,KeyError) as exc:sys.exit('ERROR: '+str(exc))
