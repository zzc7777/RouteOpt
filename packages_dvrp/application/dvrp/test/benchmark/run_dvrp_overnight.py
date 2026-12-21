"""Overnight static100 diagnostics: frozen current DVRP, no known UB, Windows.

Default: 55 cases (except R208), plus two controls for six representatives.
67 serial runs, 300 seconds each, at most 5h35 solving plus build/audit overhead.
Current full screen: --cases all56 --no-controls (56 runs, at most 4h40 at the default limit).
Use --seconds 1800 for a half-hour diagnostic; default remains 300.
No arguments: unique timestamped output. Resume: --output <printed-dir> --resume.
"""
import argparse
from collections import Counter
import ctypes
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
import alignment_harness as h
import run_alignment as a
import run_routeopt_baseline as b
import run_static_gap as gap

ROOT = h.ROOT
SCHEMA = 6
REPRESENTATIVES = ('c101', 'c201', 'r101', 'r201', 'rc101', 'rc201')
DEFAULT_CASES = [x for x in b.CASES if x != 'r208']
RECENT = ['--exact-batch-size', '1000', '--bidirectional-heuristics', 'on',
          '--ng-adaptive', 'on', '--enumeration', 'on', '--pool-mip', 'off']
# Explicit controls: aligned itself now enables several of the old opt-ins.
# Never call an empty override list the former "core" after changing its defaults.
CORE = ['--batch-size', '16', '--exact-batch-size', '16', '--bidirectional-heuristics', 'off',
        '--ng-adaptive', 'off', '--enumeration', 'off', '--pool-mip', 'off']
VARIANTS = {'current': RECENT, 'core': CORE, 'plain': [*RECENT, '--pricing', 'plain']}
TOOLS = {str(p): b.digest(p) for p in set(a.AUDIT_TOOLS) | {Path(__file__).resolve(), Path(gap.__file__).resolve()}}


def configuration(args, saved=None):
    cfg = dict(cases=DEFAULT_CASES, seconds=300., memoryMiB=6144., cpuMask=1, controls=True, validation='none', routeoptPolicy=False)
    if saved is not None:
        cfg.update(saved)
    for attr, key in [('cases', 'cases'), ('seconds', 'seconds'), ('memory_mib', 'memoryMiB'),
                      ('cpu_affinity_mask', 'cpuMask'), ('no_controls', 'controls'), ('validation', 'validation'),
                      ('routeopt_policy','routeoptPolicy')]:
        value = getattr(args, attr, None)
        if value is None:
            continue
        if key == 'cases':
            value = (list(b.CASES) if value in ('all56','all-56') else list(DEFAULT_CASES)
                     if value in ('all','all55') else [x.strip().lower() for x in value.split(',')])
        if key == 'controls':
            value = not value
        if saved is not None and saved[key] != value:
            raise ValueError('Resume configuration differs: ' + key)
        cfg[key] = value
    if not cfg['cases'] or len(set(cfg['cases'])) != len(cfg['cases']) or not set(cfg['cases']) <= set(b.CASES):
        raise ValueError('Use distinct Solomon names, all56 (including R208), or all/all55 (excluding R208)')
    for key, lo, hi in [('seconds', 3, 1800), ('memoryMiB', 128, 6144)]:
        if not math.isfinite(cfg[key]) or not lo <= cfg[key] <= hi:
            raise ValueError(f'{key} must be finite in [{lo}, {hi}]')
    mask = cfg['cpuMask']
    if mask <= 0 or mask & (mask - 1):
        raise ValueError('CPU affinity mask must be one positive bit')
    if cfg['validation'] not in ('none','rmp'):
        raise ValueError('validation must be none or rmp')
    if cfg['routeoptPolicy'] and cfg['controls']:
        raise ValueError('--routeopt-policy requires --no-controls')
    return cfg


def tasks(cfg):
    # Representative controls are adjacent and early, even if the night ends early.
    ordered = [x for x in REPRESENTATIVES if x in cfg['cases']]
    ordered += [x for x in cfg['cases'] if x not in ordered]
    return [dict(case=case, variant=variant) for case in ordered
            for variant in (('core', 'current', 'plain') if cfg['controls'] and case in REPRESENTATIVES
                            else ('current',))]


def key(task):
    return task['case'] + '-' + task['variant']


def policy_fields(case):
    if case not in b.CASES:
        raise ValueError('RouteOpt resource policy needs a known Solomon case')
    type1 = a.family(case) == 'type1'
    return dict(resource_mode='full' if type1 else 'single',
                split_resource='capacity' if type1 else 'time',
                branching='arc-undirected-aggregate', lp_reuse='1', branch_testing='true', branch_bkf='true',
                branch_lp_population='100', branch_heuristic_population='4',
                branch_lp_candidates='60', branch_heuristic_candidates='3', branch_exact_candidates='1')


def command_for(exe, fixture, task, cfg):
    extra = []
    if cfg.get('routeoptPolicy'):
        p = policy_fields(task['case'])
        extra = ['--resource-mode', p['resource_mode'], '--split-resource', p['split_resource'],
                 '--branching', p['branching'], '--branch-testing', 'bkf']
    return [str(exe), str(fixture), '--profile', 'aligned', '--stage-seconds', str(internal_seconds(cfg)),
            *VARIANTS[task['variant']], *extra]


def internal_seconds(cfg):
    # Reserve output/audit-friendly shutdown time without extending the external limit.
    return cfg['seconds'] - min(5., cfg['seconds'] / 3.)


def expected_echo(variant):
    enhanced = variant != 'core'
    return dict(solver='"CPLEX"', profile_revision='11', rank1_search='adaptive', branching='arc', pricing='plain' if variant == 'plain' else 'bucket',
                pricing_direction='bidirectional', ng='true', ng_initial_size='8',
                max_labels_per_start='4000000', cut_mode='3', root_cuts='false', search_cutoff='NA',
                cut_schedule='routeopt', domain_updates='true',
                routeopt_schedule='true', softbox='true', resource_mode='single', column_lifecycle='true',
                routeopt_supply='true', frontier_joins='true', batch_size='30' if enhanced else '16',
                effective_exact_batch='1000' if enhanced else '16',
                bidirectional_heuristics=str(enhanced).lower(), ng_adaptive=str(enhanced).lower(),
                enumeration=str(enhanced).lower(), enumeration_ng_completion=str(enhanced).lower(), pool_mip='false')


def check_echo(row, variant, cfg, case=None, *, phase1_side=None):
    expected = expected_echo(variant)
    if cfg.get('routeoptPolicy'):
        expected.update(policy_fields(case))
    # The historical A/B driver freezes both LP policies, not the overnight preset.
    if phase1_side is not None:
        expected.update(profile_revision={'A': '10', 'B': '11'}[phase1_side], lp_reuse='0')
    expected['stage_seconds'] = str(internal_seconds(cfg))
    profile = row.get('profile') or {}
    for k, value in expected.items():
        actual = profile.get(k)
        equal = (a.numeric(actual) == float(value)) if k == 'stage_seconds' else actual == value
        if not equal:
            row['errors'].append(f'Configuration echo differs: {k}: {actual!r} != {value!r}')


def candidate_directory(attempt):
    # MSBuild FileTracker still has short-path limits in CMake's TryCompile.
    # Keep artifacts under workspace build/, but NOT below the long batch name.
    folder = Path(tempfile.mkdtemp(prefix='nb-', dir=ROOT/'build'))
    b.dump(attempt/'build-location.json', dict(buildRoot=str(folder)))
    return folder


def prepare(out, cfg, args):
    attempt = gap.next_attempt(out, 'prepare')
    print('Preparing frozen program and inputs: ' + str(attempt), flush=True)
    if args.exe:
        exe = Path(args.exe).resolve()
        provenance = h.verify_candidate(exe)
        if provenance['solver'] != 'CPLEX':
            raise ValueError('This no-u experiment uses CPLEX')
        # Test-only script edits do not change a BUILD_TESTING=OFF executable.
        production = {p: sha for p, sha in provenance['sourceHashes'].items()
                      if '/test/' not in p and '/tools/' not in p and '/instance/' not in p}
        current = {p for p in h.inventory('packages_dvrp')
                   if '/test/' not in p and '/tools/' not in p and '/instance/' not in p}
        if current != set(production) or b.changed(ROOT, production):
            raise ValueError('Provided executable does not match current production source')
    else:
        build = candidate_directory(attempt)
        h.build_candidate(build, 'CPLEX', gap.cplex_root(args.cplex_root))
        exe = build / 'runtime/dvrp_solve.exe'
        provenance = h.verify_candidate(exe)
    if cfg['validation']=='rmp':
        validate_rmp(attempt,provenance,gap.cplex_root(args.cplex_root))
    runtime = attempt / 'runtime'
    runtime.mkdir()
    for src in [exe, *exe.parent.glob('*.dll')]:
        shutil.copy2(src, runtime / src.name)
    tools = a.freeze_audit_tools(attempt, TOOLS)
    inputs, _ = a.freeze_inputs(attempt, cfg['cases'])
    shutil.copy2(ROOT/'reference/benchmark-reference/benchmark-reference.csv', attempt/'reference.csv')
    print('Recording original/input hashes (no original solver will run)...', flush=True)
    protected = {p: b.digest(ROOT/p) for p in h.inventory(*b.PROTECTED)}
    frozen = {}
    for folder in (runtime, attempt/'audit-tools', attempt/'original-inputs'):
        frozen.update({p.relative_to(out).as_posix(): b.digest(p) for p in folder.rglob('*') if p.is_file()})
    for name in [*(r['dvrp'] for r in inputs.values()), 'reference.csv']:
        p = attempt / name
        frozen[p.relative_to(out).as_posix()] = b.digest(p)
    for p in attempt.glob('validation*'):
        if p.is_file():frozen[p.relative_to(out).as_posix()]=b.digest(p)
    manifest = dict(schema=SCHEMA, created=h.now(), head=b.git('rev-parse', 'HEAD').strip(),
                    config=cfg, tasks=tasks(cfg), variants=VARIANTS, provenance=provenance,
                    preparation=attempt.relative_to(out).as_posix(), tools=tools, inputs=inputs,
                    executable=(runtime/exe.name).relative_to(out).as_posix(), frozen=frozen,
                    protected=protected, host=host_info(),
                    note='Current dirty source frozen; no known UB; controls are same-code configurations, not historical binaries.')
    b.dump(out/'manifest.json', manifest)
    b.dump(out/'ready.json', dict(manifestHash=b.digest(out/'manifest.json')))
    return manifest


def validate_rmp(attempt,provenance,cplex):
    """User-run gate only: separate test tree, SAME frozen source as the solver."""
    build=Path(provenance['buildRoot'])
    source=build/'source'
    tests=build/'rmp-tests'
    configure=['cmake','-S',str(source/'packages_dvrp/application/dvrp'),'-B',str(tests),
        '-A','x64','-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=ON',
        '-DROUTEOPT_SOLVER=CPLEX','-DCPLEX_ROOT='+str(cplex),
        '-DDVRP_BUILD_REFERENCE_SOLVER=ON','-DDVRP_BUILD_RMP_TESTS=ON',
        '-DDVRP_BUILD_PRICING_TESTS=ON','-DDVRP_BUILD_ROOT_CG_TESTS=ON']
    compile_command=['cmake','--build',str(tests),'--config','Release','--target',
        'dvrp_rmp_test','dvrp_cut_cg_test','--parallel','4']
    python_test=[sys.executable,'-B','-m','unittest','discover','-s',
        str(source/'packages_dvrp/application/dvrp/test/benchmark'),'-p','test_run_dvrp_overnight.py']
    ctest=['ctest','--test-dir',str(tests),'-C','Release','--output-on-failure','--no-tests=error','-j','1',
        '-R',r'^dvrp_(rmp_(matrix|phases|initial|resources|validation|identity|duplicate|empty|infeasible|full_lp|fractional|pricing|size|lifecycle|status|time_limit|per_call_limit|rc_verification|lp_refinement)|cut_cg_(numeric|phase_one|lm_matrix))$']
    commands=[python_test,configure,compile_command,ctest]
    b.dump(attempt/'validation-request.json',dict(mode='rmp',commands=commands))
    print('User-run gate: Python audit tests, RMP regression and numerical refinement checks...',flush=True)
    b.logged_command(python_test,attempt/'validation-python.log',source)
    b.logged_command(configure,attempt/'validation-configure.log',build)
    b.logged_command(compile_command,attempt/'validation-build.log',build)
    # CPLEX runtime from the verified production build, not a guessed DLL.
    for dll in (build/'runtime').glob('*.dll'):
        shutil.copy2(dll,tests/'Release'/dll.name)
    b.logged_command(ctest,attempt/'validation-ctest.log',build)
    if b.changed(source,provenance['sourceHashes']):
        raise ValueError('Frozen source changed during RMP validation')
    b.dump(attempt/'validation.json',dict(mode='rmp',status='passed',commands=commands,
        note='User-run checks passed before case execution; not the full correctness suite.'))


def power_id(text):
    match=re.search(r'[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}',text)
    return match[0].lower() if match else text


def host_info():
    host=b.host_info();host['powerPlan']=power_id(host['powerPlan']);return host


def verify(out, manifest, full=False):
    if b.read_json(out/'ready.json')['manifestHash'] != b.digest(out/'manifest.json'):
        raise ValueError('Manifest changed; cannot mix batches')
    if manifest.get('schema')!=SCHEMA or manifest.get('variants')!=VARIANTS:
        raise ValueError('Overnight protocol/configuration changed; use a NEW batch for rev11')
    if b.changed(out, manifest['frozen']):
        raise ValueError('Frozen runtime/input/evidence changed')
    a.verify_audit_tools(out/manifest['preparation'], manifest['tools'])
    host = host_info();saved=dict(manifest['host']);saved['powerPlan']=power_id(saved['powerPlan'])
    if any(host[k] != saved[k] for k in ('platform', 'cpu', 'logicalCpus', 'powerPlan')):
        raise ValueError('Machine or power plan changed; use a separate batch')
    if full and any(not (ROOT/p).is_file() or b.digest(ROOT/p) != sha
                    for p, sha in manifest['protected'].items()):
        raise ValueError('Protected originals/reference/instances changed')


def load_rows(out):
    if not (out/'checkpoint.json').is_file():
        return []
    record = b.read_json(out/'checkpoint.json')
    rows = record['rows']
    payload = json.dumps(rows, ensure_ascii=False, sort_keys=True, allow_nan=False)
    if hashlib.sha256(payload.encode()).hexdigest() != record['sha256']:
        raise ValueError('Checkpoint digest mismatch')
    for row in rows:
        if b.changed(out, row['evidence']):
            raise ValueError('Past attempt evidence changed: ' + row['attempt'])
    return rows


def number(row, k):
    return a.numeric((row.get('metrics') or {}).get(k))


def diagnosis(row):
    m = row.get('metrics') or {}
    if row.get('reportedStatus') in ('Error','NumericalUnresolved'):
        return 'RMP/求解校验报错，非超时；'+('已保留METRICS，先查SOLVE message和stderr' if m else '缺少最终指标，先查stderr')
    if not m:
        return '缺少最终指标，需查stdout/stderr，不能判断算法瓶颈'
    elapsed = number(row, 'elapsed_seconds') or row['execution']['wallSeconds']
    root = ('根整数gap已闭合；' if m.get('root_status')=='IntegerGapClosed' else
            '根未闭合；' if m.get('root_lp_closed') == 'false' else '')
    values = {name: number(row, field) or 0 for name, field in
              [('EXACT定价', 'exact_seconds'), ('LIGHT/HEAVY', 'light_seconds'), ('LP', 'lp_total_seconds'),
               ('割分离', 'cut_seconds'), ('枚举', 'enumeration_seconds'), ('列池MIP', 'pool_seconds')]}
    values['LIGHT/HEAVY'] += number(row, 'heavy_seconds') or 0
    dominant = max(values, key=values.get)
    hint = f'{dominant}计时较高' if values[dominant] >= .4 * elapsed else '耗时分散，需看分项'
    if (number(row, 'join_seconds') or 0) >= .25 * elapsed:
        hint += '；拼接开销突出'
    if m.get('root_lp_closed') == 'true' and (number(row, 'nodes') or 0) > 100:
        hint += '；搜索树较大'
    if row.get('ub') is None:
        hint += '；无整数见证'
    if row['status']=='ResourceLimit':hint+='；资源上限，需查root_action/终止原因'
    return root + hint


def priority(row):
    # A screening queue, not a causal explanation or a cross-solver speed ratio.
    if row.get('fatal') or row['status'] in ('AuditFailure','ProcessError'):rank=0
    elif not row.get('optimal') and row['status']=='ResourceLimit':rank=1
    elif not row.get('optimal'):rank=2
    else:rank=3
    return rank,-row['execution']['wallSeconds'],key(row)


def compare(row, rows):
    for old in rows:
        if old['case'] != row['case']:
            continue
        for lower, upper in ((row, old), (old, row)):
            if (lower.get('lb') is not None and upper.get('validated') and upper.get('ub') is not None
                    and lower['lb'] > upper['ub'] + 1e-5):
                row['errors'].append('Cross-configuration lower bound exceeds verified incumbent')
        if row.get('optimal') and old.get('optimal') and abs(row['ub'] - old['ub']) > 1e-5:
            row['errors'].append('Cross-configuration optimum mismatch')


def evaluate(log, execution, stage, reference, task, cfg, rows, *, phase1_side=None):
    row = a.assess(log, execution, stage, reference, 'aligned')
    row.update(task, execution=execution, reference=reference)
    # A crash without a SOLVE claim is an isolated process failure, not a wrong optimum.
    crash = not execution['stopReason'] and execution['exit'] != 0 and not row.get('reportedStatus')
    if crash:
        row.update(status='ProcessError', optimal=False)
    old_errors = len(row['errors'])
    if row.get('reportedStatus') or row.get('profile'):
        check_echo(row, task['variant'], cfg, task['case'], phase1_side=phase1_side)
        if row.get('reportedStatus') and not row.get('metrics'):
            row['errors'].append('Missing final METRICS record')
    compare(row, rows)
    row['fatal'] = bool(row['errors']) and (not crash or len(row['errors']) > old_errors)
    if execution['stopReason'] in ('MonitorError', 'CleanupError'):
        row['fatal'] = True
    if row['errors']:
        row['optimal'] = False
        if row['fatal'] and not execution['stopReason']:
            row['status'] = 'AuditFailure'
    row['rootCutStops'] = [a.solomon.fields(x) for x in re.findall(r'^ROOT_CUT_STOP (.*)$', log, re.M)]
    row['diagnosis'] = diagnosis(row)
    return row


def done_keys(rows):
    return {key(r) for r in rows if r['execution']['stopReason'] != 'Interrupted'}


def validate_queue(rows, queue):
    allowed, completed = {key(t) for t in queue}, set()
    for r in rows:
        k = key(r)
        if k not in allowed or k in completed:
            raise ValueError('Checkpoint has unknown/duplicate completed task: ' + k)
        if r['execution']['stopReason'] != 'Interrupted':
            completed.add(k)


def report(out, manifest, rows):
    latest = {key(r): r for r in rows if r['execution']['stopReason'] != 'Interrupted'}
    ordered = [latest[key(t)] for t in manifest['tasks'] if key(t) in latest]
    counts = dict(Counter(r['status'] for r in ordered))
    complete = len(ordered) == len(manifest['tasks'])
    summary = dict(complete=complete, needsReview=any(r['errors'] for r in rows),
                   completed=len(ordered), planned=len(manifest['tasks']), statuses=counts,
                   config=manifest['config'], results=ordered, attempts=len(rows),
                   diagnosticQueue=[key(r) for r in sorted(ordered,key=priority)
                                    if not r.get('optimal') or r['execution']['wallSeconds']>=60])
    b.dump(out/'summary.json', summary)
    lines = ['# 当前DVRP夜间静态瓶颈测试', '',
             f"完成 {len(ordered)}/{len(manifest['tasks'])}；状态：{counts}。原始尝试共{len(rows)}次。", '',
             '完整100客户、时间0公开、无外部起点、CPLEX/单线程/no-u。每项单次筛查，不是稳定中位数。',
             ('RouteOpt 对照策略：aligned rev11，聚合无向弧、BKF 与父模型复用，C1/R1/RC1 使用 full + 容量分界与容量桶，其余使用 single + 时间分界与服务开始时刻桶。'
              if manifest['config'].get('routeoptPolicy') else
              'current=aligned rev11+EXACT1000+双向启发式+根ng自适应+枚举，桶图/单资源/软盒/K5、N1—N5及Rank-1候选对齐；不额外强制池MIP。core=显式16列/前向启发式并关闭自适应ng/枚举；plain=current的普通标签。'),
             'current/core改变多个组件，只判断组合效果；plain还会改变供列顺序，不能直接当作固定dual内核消融。',
             '不重跑RouteOpt；论文口径Gurobi/带上界时间不能与本批直接计算算法倍率。', '',
             '| 实例 | 配置 | 状态 | 秒 | UB | LB | 核查 | 初步瓶颈提示 |',
             '| --- | --- | --- | ---: | ---: | ---: | --- | --- |']
    for r in ordered:
        lines.append(f"| {r['case']} | {r['variant']} | {r['status']} | {r['execution']['wallSeconds']:.3f} | {r['ub']} | {r['lb']} | {r['validated']} | {r['diagnosis']} |")
    lines += ['', '## 明日优先诊断', '',
              '先检查异常/资源上限，再查未完成实例，最后看完成但超过60秒的实例。单次筛查不自动归因；原版不同solver/带上界历史时间不计算倍率。', '']
    for r in sorted(ordered,key=priority):
        if not r.get('optimal') or r['execution']['wallSeconds']>=60:
            lines.append(f"- {key(r)}：{r['status']}，{r['execution']['wallSeconds']:.2f}秒；{r['diagnosis']}（{r['attempt']}）")
    lines += ['', '## 分项指标', '',
              '下列计时有嵌套，不可直接相加或解释成独占比例；完整字段与配置保存在summary.json。外部强杀可能无最终指标，记NA而非0。', '',
              '| 实例/配置 | 根闭合 | 节点 | CG轮 | LP秒 | LIGHT秒 | HEAVY秒 | EXACT秒 | 拼接秒 | 枚举秒 | 首个整数解秒 | 峰值MiB |',
              '| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |']
    for r in ordered:
        m = r.get('metrics') or {}
        fields = [m.get(k, 'NA') for k in ('root_lp_closed','nodes','cg_iterations','lp_total_seconds',
                  'light_seconds','heavy_seconds','exact_seconds','join_seconds','enumeration_seconds','first_incumbent_seconds')]
        lines.append('| ' + '/'.join((r['case'], r['variant'])) + ' | ' + ' | '.join(map(str, [*fields, r['execution'].get('peakMiB')])) + ' |')
    lines += ['', '## 根节点与整树进度', '',
              'L/H/E 为 LIGHT、HEAVY、EXACT 正式定价次数，不含分支试探。访问含直接剪枝，求解只计进入列生成的节点。',
              '根定价界是完整精确定价所得连续下界的历史最大值；不以受限 LP 目标代替。'
              '根整数提案不表示全树最后上界；全树 UB 只记录核验后的严格改善。'
              '来源、阶段观测时间、节点入口的全局上下界及割过程见 summary.json。缺失不记零。', '',
              '| 实例/配置 | 访问/求解节点 | 根 L/H/E | 全树 L/H/E | 根定价界 | 根整数提案变化 | 全树 UB 改善 |',
              '| --- | ---: | ---: | ---: | ---: | --- | --- |']
    for r in ordered:
        nodes = r.get('nodeProgress') or []
        roots = r.get('rootProgress') or []
        m = r.get('metrics') or {}
        calls = '/'.join(str(m.get(k + '_calls', 'NA')) for k in ('light', 'heavy', 'exact'))
        root_calls = '/'.join(nodes[0][k] for k in ('light', 'heavy', 'exact')) if nodes else 'NA'
        lbs = [v for step in roots if (v := a.numeric(step.get('priced_lb'))) is not None]
        proposals = [step['integer_proposal'] for step in roots if step.get('integer_proposal') not in ('NA', None)]
        visits = str(len(nodes)) if nodes else 'NA'
        improvements = [step['route_ub'] + ' (' + step['source'] + ')' for step in r.get('upperProgress', [])]
        lines.append('| ' + key(r) + ' | ' + visits + '/' + str(m.get('nodes', 'NA')) + ' | ' +
                     root_calls + ' | ' + calls + ' | ' + str(max(lbs, default='NA')) +
                     ' | ' + (' → '.join(proposals) or 'NA') + ' | ' + (' → '.join(improvements) or 'NA') + ' |')
    if any(r.get('rootWork') for r in ordered):
        lines += ['', '## 根节点：各阶段正式定价次数', '',
                  '按触发本轮定价的操作分组。数字是 LIGHT/HEAVY/EXACT，不含强分支试探。', '',
                  '| 实例/配置 | 触发原因及调用次数 |', '| --- | --- |']
        for r in ordered:
            items = [step['work'] + ' ' + '/'.join(step[k] for k in ('light', 'heavy', 'exact'))
                     for step in r.get('rootWork', [])]
            lines.append('| ' + key(r) + ' | ' + ('；'.join(items) or 'NA') + ' |')
    lines += ['', '## K5列生命周期', '',
              '| 实例/配置 | 根终结状态 | 清列次数 | 删除列 | 目录存活 | 目录峰值 | 目录回收 |',
              '| --- | --- | ---: | ---: | ---: | ---: | ---: |']
    for r in ordered:
        m=r.get('metrics') or {}
        fields=[m.get(k,'NA') for k in ('root_status','lp_cleanup_calls','lp_columns_removed',
                'catalog_routes','catalog_peak_routes','catalog_retired_routes')]
        lines.append('| '+key(r)+' | '+' | '.join(map(str,fields))+' |')
    lines += ['', '## 需检查的记录', '']
    for r in rows:
        if r['errors']:
            lines.append(f"- {key(r)} ({r['attempt']}): " + '; '.join(r['errors']))
    lines += ['', '原始命令/进程记录、stdout.log、stderr.log和execution.json见runs/；manifest.json固定版本、配置及哈希。',
              '本表只能提示瓶颈；未证最优、无见证、资源限制与错误均保留，不只展示成功例。', '']
    b.atomic_text(out/'summary.md', '\n'.join(lines))


def execute(out, manifest, rows):
    cfg = manifest['config']
    preparation = out / manifest['preparation']
    refs = b.references(preparation/'reference.csv')
    pending = [t for t in manifest['tasks'] if key(t) not in done_keys(rows)]
    print(f'Output: {out}\nPending: {len(pending)}; worst-case solving {len(pending)*cfg["seconds"]/3600:.2f} hours.', flush=True)
    print('Keep AC power, current power plan, and avoid other compute. Ctrl+C is resumable.', flush=True)
    for task in pending:
        verify(out, manifest)
        record = manifest['inputs'][task['case']]
        a.verify_input(preparation, record)
        stage = b.load_input(preparation/record['original'])
        case_dir = out/'runs'/key(task)
        case_dir.mkdir(parents=True, exist_ok=True)
        work = gap.next_attempt(case_dir, 'attempt')
        command = command_for(out/manifest['executable'], preparation/record['dvrp'], task, cfg)
        print(f'[{len(done_keys(rows))+1}/{len(manifest["tasks"])}] {key(task)} ...', flush=True)
        pinned = False
        def monitor(process):
            nonlocal pinned
            if not pinned:
                if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(process._handle), ctypes.c_size_t(cfg['cpuMask'])):
                    if process.poll() is not None:
                        return None
                    raise OSError('CPU affinity failed')
                pinned = True
            return b.peak_memory(process)
        execution = b.run_process(command, work, cfg['seconds'], cfg['memoryMiB'], memory_reader=monitor)
        execution.update(affinityApplied=pinned, cpuAffinityMask=cfg['cpuMask'])
        b.dump(work/'execution.json', execution)
        log = (work/'stdout.log').read_text(encoding='utf-8', errors='replace')
        row = evaluate(log, execution, stage, refs[task['case']], task, cfg, rows)
        if not pinned and execution['stopReason'] != 'Interrupted':
            row['errors'].append('CPU affinity was not applied')
            row['fatal'] = True
        row['attempt'] = work.relative_to(out).as_posix()
        row['evidence'] = {p.relative_to(out).as_posix(): b.digest(p) for p in work.iterdir() if p.is_file()}
        rows.append(row)
        b.save_records(out, rows)
        report(out, manifest, rows)
        print(f"  {row['status']} {execution['wallSeconds']:.2f}s UB={row['ub']} LB={row['lb']} audit={row['validated']} | {row['diagnosis']}", flush=True)
        verify(out, manifest)
        if row['fatal']:
            raise ValueError('Correctness/infrastructure review required: ' + '; '.join(row['errors']))
        if execution['stopReason'] == 'Interrupted':
            return 130
    return 0


def main(argv=None):
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', help='New build/ directory; default timestamped')
    p.add_argument('--resume', action='store_true')
    p.add_argument('--prepare-only', action='store_true', help='Freeze/build/check only; do not start solving')
    p.add_argument('--cases', help='all56 includes R208; all/all55/default exclude R208; or comma-separated names')
    p.add_argument('--seconds', type=float, help='Per-case external limit: 3..1800 seconds; default 300')
    p.add_argument('--memory-mib', type=float)
    p.add_argument('--cpu-affinity-mask', type=int)
    p.add_argument('--no-controls', action='store_true', default=None)
    p.add_argument('--routeopt-policy', action='store_true', default=None,
                   help='Static paired profile: type1 full/capacity, type2 single/time, aggregated undirected branching and BKF. Requires --no-controls.')
    p.add_argument('--validation',choices=('none','rmp'),default=None,
                   help='Optional user-run Python/RMP correctness gate before solving')
    p.add_argument('--cplex-root')
    p.add_argument('--exe', help='Optional already frozen, verified CURRENT production executable; normally build once')
    args = p.parse_args(argv)
    if sys.flags.optimize:
        p.error('Do not use python -O: independent audits require assertions')
    if os.name != 'nt':
        p.error('Runtime/build requires Windows; unit tests are portable')
    if args.resume and not args.output:
        p.error('--resume requires the previously printed --output directory')
    if b.git('branch', '--show-current').strip() != 'dvrp':
        raise ValueError('Run on dvrp')
    name = args.output or ('build/dvrp-overnight-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
    out = b.child_path(ROOT/'build', Path(name).resolve())
    if args.resume and not out.is_dir():
        raise ValueError('Resume directory not found')
    if not args.resume and out.exists():
        raise ValueError('Use a NEW output directory, or --resume; omitting --output generates a unique directory')
    out.mkdir(parents=True, exist_ok=True)
    lock_root = ROOT/'build/alignment-performance-lock'
    lock_root.mkdir(parents=True, exist_ok=True)
    with b.run_lock(lock_root), b.run_lock(out):
        # Prevent idle system sleep only during this process; never change the power plan.
        awake = bool(ctypes.windll.kernel32.SetThreadExecutionState(0x80000001))
        if not awake:
            print('WARNING: Could not prevent idle sleep; check Windows sleep settings.', flush=True)
        try:
            saved = b.read_json(out/'request.json')['config'] if args.resume else None
            cfg = configuration(args, saved)
            if not args.resume:
                b.dump(out/'request.json', dict(config=cfg, created=h.now()))
            if (out/'ready.json').is_file():
                manifest = b.read_json(out/'manifest.json')
                if manifest['config'] != cfg:
                    raise ValueError('Saved request/manifest configuration differs')
                verify(out, manifest, full=True)
            else:
                manifest = prepare(out, cfg, args)
                verify(out, manifest, full=True)
            rows = load_rows(out)
            validate_queue(rows, manifest['tasks'])
            if any(r.get('fatal') for r in rows):
                raise ValueError('Previous correctness/infrastructure failure needs review; not bypassed by resume')
            report(out, manifest, rows)
            if args.prepare_only:
                print('Prepared; no solver cases started. Run again with --output ' + str(out) + ' --resume', flush=True)
                return 0
            try:
                return execute(out, manifest, rows)
            finally:
                verify(out, manifest, full=True)
                print('Send back: ' + str(out/'summary.md') + ' and ' + str(out/'summary.json'), flush=True)
        finally:
            if awake:
                ctypes.windll.kernel32.SetThreadExecutionState(0x80000000)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print('Interrupted; evidence retained. Resume using the same output directory.', flush=True)
        sys.exit(130)
    except (OSError, ValueError, KeyError) as exc:
        sys.exit('ERROR: ' + str(exc))
