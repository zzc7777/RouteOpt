"""Freeze, build and diagnose six static100 cases; Python 3.10+, Windows, stdlib.

No production edits, no known UB, no algorithm tuning. Independent physical
audits reuse the established test-only checker, never production validators.
"""
import argparse
from collections import Counter
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'cuts'))
import run_routeopt_baseline as b
import run_solomon56 as d
from static_gap_baseline import verify_and_copy_routeopt

CASES = ('c101', 'c201', 'r101', 'r201', 'rc101', 'rc201')
SCHEMA = 1
TOOLS = (Path(__file__), HERE/'static_gap_baseline.py', HERE/'run_routeopt_baseline.py',
         HERE.parent/'cuts/run_solomon56.py', HERE.parent/'branching/run_arc_performance.py')
LOADED_TOOL_HASHES = {str(p): b.digest(p) for p in TOOLS}
PROFILE = dict(branch='start-directed-arc', backend='bucket', direction='bidirectional',
    ngInitialSize=8, layered=True, columnsPerStart=16, cuts='both', scope='tree',
    maxLabels=4000000, rank1MaxBase=5, activeLmQuota=16, activeCutManagement=True,
    earlySupply=True, earlySupplySoftLimit=32, earlyBatch=False, cutMemory='node',
    cutShrink=False, dualSmoothing=False, poolMip=False, safeArcs=False,
    branchTesting=False, lpReuse=False, threads=1, knownUpperBound=False)
ECHO = dict(max_labels=4000000, pricing_direction=1, cut_management=1, cut_lm_quota=16,
    early_supply=1, soft_retry_limit=32, early_batch=0, stabilization=0, pool_mip=0,
    safe_arc_enabled=0, cut_arc_memory_mode=0, cut_memory_shrink=0, branch_enabled=0,
    lp_reuse_enabled=0, rank1_max_base=5)


def config(args, saved=None):
    result = dict(cases=list(CASES), repeats=3, seconds=300., memoryMiB=6144.)
    if saved is not None:
        result.update(saved)
    for attr, key in [('cases', 'cases'), ('repeats', 'repeats'),
                      ('seconds', 'seconds'), ('memory_mib', 'memoryMiB')]:
        value = getattr(args, attr, None)
        if value is None:
            continue
        if key == 'cases':
            value = [x.strip().lower() for x in value.split(',')]
        if saved is not None and saved[key] != value:
            raise ValueError('Resume configuration differs: ' + key + '; start a new batch')
        result[key] = value
    if (not result['cases'] or len(set(result['cases'])) != len(result['cases']) or
            not set(result['cases']) <= set(CASES)):
        raise ValueError('--cases must be unique members of ' + ','.join(CASES))
    if not 1 <= result['repeats'] <= 10:
        raise ValueError('--repeats must be 1..10')
    if not math.isfinite(result['seconds']) or not 2 <= result['seconds'] <= 300:
        raise ValueError('--seconds must be finite and 2..300')
    if not math.isfinite(result['memoryMiB']) or not 128 <= result['memoryMiB'] <= 6144:
        raise ValueError('--memory-mib must be finite and 128..6144')
    return result


def inventory():
    names = b.git('ls-files', '-z', '--cached', '--others', '--exclude-standard',
                  '--', 'packages_dvrp').split('\0')
    return sorted(set(n for n in names if n and (ROOT/n).is_file() and not
        set(Path(n).parts).intersection(('build', 'bin', 'instance', '__pycache__'))))


def cplex_root(explicit):
    if explicit:
        path = Path(explicit).resolve()
    else:
        path = None
        for name in ('build/a01-incumbent-20261129/compile/CMakeCache.txt',
                     'packages/application/cvrp/build/CMakeCache.txt'):
            hint = b.read_cache(ROOT/name).get('CPLEX_ROOT')
            if hint:
                path = Path(hint).resolve()
                break
        if path is None:
            hint = os.environ.get('CPLEX_STUDIO_DIR221')
            path = Path(hint).resolve() if hint else None
    if path and (path/'cplex/include/ilcplex/cplex.h').is_file():
        path /= 'cplex'
    if not path or not (path/'include/ilcplex/cplex.h').is_file():
        raise ValueError('Set --cplex-root to the installed CPLEX directory')
    return path


def file_hashes(folder):
    return {p.relative_to(folder).as_posix(): b.digest(p) for p in folder.rglob('*') if p.is_file()}


def next_attempt(folder, prefix):
    for i in range(1, 10000):
        target = folder / f'{prefix}-{i:03d}'
        if not target.exists():
            target.mkdir(parents=True)
            return target
    raise ValueError('Too many interrupted attempts')


def prepare(out, configuration, cplex, baseline):
    """Each failed preparation is preserved; no results exist until ready.json."""
    attempt = next_attempt(out, 'prepare')
    if any(b.digest(p) != sha for p, sha in LOADED_TOOL_HASHES.items()):
        raise ValueError('Benchmark scripts changed after this process started; restart preparation')
    print('Preparing frozen batch:', attempt, flush=True)
    original = verify_and_copy_routeopt(ROOT, attempt, baseline)
    source_names = inventory()
    source_hashes = b.hashes(ROOT, source_names)
    protected = b.hashes(ROOT, b.tracked(*b.PROTECTED))
    source = attempt/'source'
    for name in source_names:
        target = source/name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT/name, target)
    if b.changed(ROOT, source_hashes) or b.changed(source, source_hashes):
        raise ValueError('Source changed while freezing; resume preparation after edits finish')
    tools_dir = attempt/'tools'
    tools_dir.mkdir()
    for tool in TOOLS:
        shutil.copy2(tool, tools_dir/tool.name)
    inputs = attempt/'inputs'
    inputs.mkdir()
    for case in configuration['cases']:
        src = ROOT/f'reference/instance/solomon-100/In/{case}.txt'
        stage = b.load_input(src)
        text, converted = d.input_data(src)
        if converted != stage:
            raise ValueError('Input conversion changed physical data: ' + case)
        shutil.copy2(src, inputs/f'{case}.txt')
        b.atomic_text(inputs/f'{case}-dvrp.txt', text)
    shutil.copy2(ROOT/'reference/benchmark-reference/benchmark-reference.csv', inputs/'reference.csv')
    cplex = cplex_root(cplex)
    # Pin SDK/runtime during the build. The running batch uses its copied DLL.
    dependencies = {str(p): b.digest(p) for pattern in ('include/ilcplex/*.h',
        'lib/x64_windows_msvc14/stat_mda/cplex*.lib', 'bin/x64_win64/cplex*.dll') for p in cplex.glob(pattern)}
    compile_dir = attempt/'compile'
    configure = ['cmake', '-S', str(source/'packages_dvrp/application/dvrp'), '-B', str(compile_dir),
        '-G', 'Visual Studio 17 2022', '-A', 'x64', '-DCMAKE_BUILD_TYPE=Release',
        '-DBUILD_TESTING=ON', '-DDVRP_BUILD_BP_SOLVER_TESTS=ON', '-DROUTEOPT_SOLVER=CPLEX',
        '-DCPLEX_ROOT=' + str(cplex)]
    build = ['cmake', '--build', str(compile_dir), '--config', 'Release',
             '--target', 'dvrp_refactor_test', '--parallel', '2']
    b.dump(attempt/'build-commands.json', [configure, build])
    b.logged_command(configure, attempt/'configure.log', attempt)
    b.logged_command(build, attempt/'build.log', attempt)
    runtime = attempt/'dvrp-runtime'
    runtime.mkdir()
    for file in [compile_dir/'Release/dvrp_refactor_test.exe', *sorted((compile_dir/'Release').glob('*.dll'))]:
        shutil.copy2(file, runtime/file.name)
    dlls = list(runtime.glob('cplex*.dll'))
    if len(dlls) != 1:
        raise ValueError('Expected exactly one frozen CPLEX runtime')
    for engine in original['engines'].values():
        old_dlls = list((attempt/engine['runtime']).glob('cplex*.dll'))
        if len(old_dlls) != 1 or b.digest(dlls[0]) != b.digest(old_dlls[0]):
            raise ValueError('RouteOpt and DVRP CPLEX DLLs differ; not a matched solver comparison')
    if b.changed(source, source_hashes) or b.changed(ROOT, protected):
        raise ValueError('Frozen or protected sources changed during preparation')
    if any(not Path(p).is_file() or b.digest(p) != sha for p, sha in dependencies.items()):
        raise ValueError('CPLEX SDK changed during build')
    if any(b.digest(p) != sha or b.digest(tools_dir/Path(p).name) != sha for p, sha in LOADED_TOOL_HASHES.items()):
        raise ValueError('Benchmark scripts changed during preparation; restart with --resume')
    frozen = {}
    for folder in (source, tools_dir, inputs, runtime):
        frozen.update({p.relative_to(out).as_posix(): b.digest(p) for p in folder.rglob('*') if p.is_file()})
    frozen.update({(attempt.relative_to(out)/p).as_posix(): sha for p, sha in original['frozen'].items()})
    for name in ('build-commands.json', 'configure.log', 'build.log', 'compile/CMakeCache.txt'):
        frozen[(attempt.relative_to(out)/name).as_posix()] = b.digest(attempt/name)
    manifest = dict(schema=SCHEMA, created=datetime.now().astimezone().isoformat(),
        head=b.git('rev-parse', 'HEAD').strip(), dirtyStatus=b.git('status', '--short'),
        config=configuration, profile=PROFILE, host=b.host_info(), original=original,
        attempt=attempt.relative_to(out).as_posix(), source=source_hashes, frozen=frozen,
        toolHashes=dict(LOADED_TOOL_HASHES), protected=protected,
        dependencies=dependencies, cplexRoot=str(cplex), role='CPLEX/no-u paired diagnostic, not the Gurobi/+UB main baseline')
    b.dump(out/'manifest.json', manifest)
    b.atomic_text(out/'manifest.sha256', b.digest(out/'manifest.json')+'\n')
    b.dump(out/'ready.json', dict(manifestSha256=b.digest(out/'manifest.json')))
    return manifest


def verify(out, manifest):
    if manifest.get('schema') != SCHEMA or b.digest(out/'manifest.json') != (out/'manifest.sha256').read_text().strip():
        raise ValueError('Manifest checksum/schema mismatch')
    if b.read_json(out/'ready.json').get('manifestSha256') != b.digest(out/'manifest.json'):
        raise ValueError('Preparation completion marker mismatch')
    bad = b.changed(out, manifest['frozen'])
    bad += [p for p, sha in manifest['toolHashes'].items() if not Path(p).is_file() or b.digest(p) != sha]
    if bad:
        raise ValueError('Frozen source/runtime/input/audit changed: ' + repr(bad[:5]))
    host = b.host_info()
    for key in ('platform', 'cpu', 'logicalCpus', 'powerPlan', 'python'):
        if host[key] != manifest['host'][key]:
            raise ValueError('Host setting changed: ' + key + '; use a new batch')


def dvrp_command(exe, fixture, seconds):
    return [str(exe), 'performance-bidirectional', str(fixture), str(seconds-1),
        'arc', 'bucket', 'both', 'tree', '4000000', 'bidirectional', 'on', '0.5',
        'on', '16', 'on', '32', 'off', 'staboff', 'pooloff', 'safeoff', 'node',
        'shrinkoff', 'branch-off', 'lp-off']


def assess_dvrp(log, metrics, stage, reference):
    row = d.assess(d.parse_result(log, metrics['exit'], metrics['stopReason']), log, stage, reference)
    if row.get('reportedStatus'):
        for name, expected in ECHO.items():
            if row.get(name) != expected:
                row['errors'].append('Profile echo mismatch: ' + name)
        stages = re.findall(r'^STAGE (.*)$', log, re.M)
        if len(stages) != 1:
            row['errors'].append('Missing/ambiguous static stage')
        else:
            fields = d.fields(stages[0])
            if fields.get('time') != '0' or fields.get('external_starts') != '0':
                row['errors'].append('Not the full 100-customer static stage')
        profiles = re.findall(r'^PROFILE (.*)$', log, re.M)
        if len(profiles) != 1 or d.fields(profiles[0]).get('customers') != '100':
            row['errors'].append('Missing/ambiguous 100-customer profile')
        else:
            actual = d.fields(profiles[0])
            row['actualProfile'] = actual
            for name, expected in dict(strategy='2', backend='1', cuts='3', cut_scope='1',
                ng='1', ng_initial_size='8', layered='1', batch_size='16',
                backward_sharing='1', bucket_cache='1', inherit_routes='1', external_starts='0', meeting_fraction='0.5').items():
                if actual.get(name) != expected:
                    row['errors'].append('Actual profile differs: ' + name)
        summaries = re.findall(r'^SUMMARY (.*)$', log, re.M)
        if not metrics['stopReason'] and (len(summaries) != 1 or d.fields(summaries[0]).get('solve_calls') != '1'):
            row['errors'].append('Missing/ambiguous single-solve summary')
        nodes = re.findall(r'^DIAG_NODE (.*)$', log, re.M)
        row['rootDiagnostic'] = d.fields(nodes[0]) if nodes else None
        traces = re.findall(r'^DIAG_TRACE (.*)$', log, re.M)
        row['traceDiagnostic'] = d.fields(traces[-1]) if traces else None
    if metrics['stopReason'] == 'MonitorError':
        row['errors'].append('Memory monitor failed')
    row['review'] = bool(row['errors'] or row['referenceReview'])
    row['optimal'] = row['provenOptimal'] and not row['review']
    row['provenOptimal'] = row['optimal']
    row['referenceMatch'] = row['benchmarkMatch'] if row['validated'] else None
    row['nodes'] = row.get('nodes_solved')
    return row


def cross_errors(rows):
    errors = []
    for case in sorted({r['case'] for r in rows}):
        group = [r for r in rows if r['case'] == case]
        feasible = [r['ub'] for r in group if r.get('validated') and r.get('ub') is not None]
        if not feasible:
            continue
        best = min(feasible)
        for row in group:
            if row.get('lb') is not None and row['lb'] > best + 1e-5:
                errors.append(row['key'] + ': lower bound exceeds a verified feasible objective')
            if row.get('optimal') and abs(row['ub'] - best) > 1e-5:
                errors.append(row['key'] + ': claimed optimum differs from a verified solution')
    return errors


def load_rows(out):
    path = out/'checkpoint.json'
    if not path.exists():
        return []
    checkpoint = b.read_json(path)
    rows = checkpoint['rows']
    payload = json.dumps(rows, ensure_ascii=False, sort_keys=True, allow_nan=False)
    if hashlib.sha256(payload.encode()).hexdigest() != checkpoint['sha256']:
        raise ValueError('Checkpoint checksum mismatch')
    keys = [r['key'] for r in rows]
    if len(keys) != len(set(keys)):
        raise ValueError('Duplicate completed run in checkpoint')
    for row in rows:
        bad = b.changed(b.child_path(out, row['work']), row['evidence'])
        if bad:
            raise ValueError('Recorded raw evidence changed: ' + repr(bad))
    return rows


def validate_rows(rows, manifest):
    expected = {key: (case, engine, repeat) for case, engine, repeat, key in schedule(manifest['config'])}
    for row in rows:
        if expected.get(row.get('key')) != (row.get('case'), row.get('engine'), row.get('repeat')):
            raise ValueError('Checkpoint run does not belong to this batch: ' + str(row.get('key')))


def number(value):
    if value is None:
        return '—'
    if isinstance(value, float):
        return f'{value:.4f}'.rstrip('0').rstrip('.')
    return str(value)


def diagnose(row):
    if row.get('engine') != 'dvrp' or not row.get('reportedStatus'):
        return '原版细项未暴露' if row.get('engine') == 'routeopt' else '未返回统计，查原始日志'
    times = {k: row.get(k) for k in ('exact_seconds', 'light_seconds', 'heavy_seconds', 'lp_seconds', 'cut_seconds')}
    valid = {k: v for k, v in times.items() if v is not None}
    if not valid:
        return '无细项统计'
    largest = max(valid, key=valid.get)
    names = dict(exact_seconds='精确定价', light_seconds='LIGHT供列', heavy_seconds='HEAVY供列',
                 lp_seconds='LP相关处理', cut_seconds='割处理')
    label = '最大已测耗时项：' + names[largest]
    if row.get('first_incumbent_seconds') is None:
        label += '；无整数见证'
    if (row.get('nodes') or 0) > 1:
        label += '；已进入搜索树'
    return label + '（定位线索，不是因果证明）'


def summary(out, rows, manifest, state):
    cfg = manifest['config']
    expected = len(cfg['cases'])*cfg['repeats']*2
    pairs = []
    for case in cfg['cases']:
        groups = {e: [r for r in rows if r['case'] == case and r['engine'] == e] for e in ('routeopt', 'dvrp')}
        medians = {e: statistics.median(r['wallSeconds'] for r in g) if len(g) == cfg['repeats'] and all(r.get('optimal') for r in g) else None for e, g in groups.items()}
        pairs.append(dict(case=case, routeoptMedian=medians['routeopt'], dvrpMedian=medians['dvrp'],
            ratio=(medians['dvrp']/medians['routeopt'] if all(medians.values()) else None),
            completed={e: sum(bool(r.get('optimal')) for r in g) for e, g in groups.items()}))
    checks = cross_errors(rows)
    stats = dict(expected=expected, recorded=len(rows), pending=expected-len(rows),
        statuses=dict(Counter(r['status'] for r in rows)), verified=sum(bool(r.get('validated')) for r in rows),
        optimal=sum(bool(r.get('optimal')) for r in rows))
    b.dump(out/'summary.json', dict(state=state, totals=stats, pairs=pairs, results=rows,
        errors=checks, config=cfg, profile=manifest['profile'], manifestSha256=b.digest(out/'manifest.json')))
    text = ['# 当前 DVRP 与固定 RouteOpt 静态瓶颈对照', '',
        f'批次状态：{state}；已记录 {len(rows)}/{expected} 次。', '',
        f"完整100客户；CPLEX/单线程/no-u；每次外部 {cfg['seconds']:g} 秒，DVRP内部 {cfg['seconds']-1:g} 秒；{cfg['memoryMiB']:g} MiB；每组 {cfg['repeats']} 次串行重复。",
        '原版：固定标签的家族资源配置、64万初始标签（不是硬上限）。DVRP：专属有向弧、桶图、双向EXACT、ng8、分层定价、全树RCC/加权Rank-1、400万标签硬限制。',
        'A01—A03保留；A04/05/06/09/10关闭，Node割记忆且不缩减。不把所有可选组件同时启用。',
        '这是CPLEX/no-u配对诊断，不替换Gurobi/参考上界/700秒主基准。原版车辆数下界与DVRP无车辆数行等模型表示差异保留。', '',
        '## 完成情况与速度', '',
        '仅两边全部重复都已证最优时计算中位数倍率；超时不当作300秒完成。路线可行与参考匹配不单独证明全局最优。', '',
        '| 实例 | 原版完成 | DVRP完成 | 原版中位秒 | DVRP中位秒 | DVRP/原版 |',
        '| --- | --- | --- | --- | --- | --- |']
    for pair in pairs:
        text.append('| ' + ' | '.join([pair['case'], str(pair['completed']['routeopt']), str(pair['completed']['dvrp']), number(pair['routeoptMedian']), number(pair['dvrpMedian']), number(pair['ratio'])])+' |')
    text += ['', '## 每次结果', '', '| 实例/轮次 | 程序 | 状态 | 墙钟秒 | UB | LB | 路线核查 | 参考匹配 | 节点 | 峰值MiB |', '| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |']
    for row in rows:
        text.append('| ' + ' | '.join(number(x) for x in (row['case']+'/'+str(row['repeat']), row['engine'], row['status'], row['wallSeconds'], row.get('ub'), row.get('lb'), row.get('validated'), row.get('referenceMatch'), row.get('nodes'), row.get('peakMiB')))+' |')
    text += ['', '## DVRP开销与进度', '',
        '不同计时可能嵌套，不能把表内所有时间相加当总时间。root_seconds是根节点调用耗时；root_lp是根节点返回的LP值，须结合根节点状态判断是否完成精确定价。首次见证时间不是最终最优方案首次发现时间。', '',
        '| 实例/轮次 | 根秒 | 根LP | 首个整数秒 | LP相关秒 | LIGHT秒 | HEAVY秒 | EXACT秒 | 割秒 | CG轮 | 节点 |',
        '| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |']
    for row in rows:
        if row['engine'] == 'dvrp':
            text.append('| '+ ' | '.join(number(x) for x in [row['case']+'/'+str(row['repeat']), *[row.get(k) for k in ('root_seconds','root_lp','first_incumbent_seconds','lp_seconds','light_seconds','heavy_seconds','exact_seconds','cut_seconds','cg_iterations','nodes')]])+' |')
    text += ['', '## 进一步定位', '', '| 实例/轮次 | 前向标签 | 后向标签 | 支配检查 | 拼接检查 | 拼接秒 | RCC提交 | lm提交 | 记忆峰值 | 线索 |', '| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |']
    for row in rows:
        if row['engine'] == 'dvrp':
            text.append('| '+ ' | '.join(number(x) for x in [row['case']+'/'+str(row['repeat']), *[row.get(k) for k in ('forward_labels','backward_labels','dominance_checks','join_checks','join_seconds','cut_rcc','cut_lm','cut_memory_peak')], diagnose(row)])+' |')
    text += ['', '原版细分时间/首个整数见证/消弧枚举触发次数没有统一结构化统计，本报告不猜测；原始日志保留。DVRP详细DIAG_NODE/DIAG_ITER轨迹（若进程正常返回）在各次stdout.log。',
        '外部强制终止可能没有最终方案和统计；缺失记为空，不填零。割计数是提交统计，不等同最终活动割数量。',
        '跨运行目标/有效界冲突：'+repr(checks), '',
        '机器可读数据：summary.json、results.jsonl；固定版本/配置/哈希：manifest.json；每次命令/输出/退出/核查：runs/。']
    b.atomic_text(out/'summary.md', '\n'.join(text)+'\n')


def schedule(cfg):
    for repeat in range(1, cfg['repeats']+1):
        for case in cfg['cases']:
            # Alternate order across repeats to reduce fixed warm-up/order bias.
            for engine in (('routeopt', 'dvrp') if repeat % 2 else ('dvrp', 'routeopt')):
                yield case, engine, repeat, f'{case}-{engine}-r{repeat}'


def execute(out, manifest, case, engine, repeat, key):
    attempt = b.child_path(out, manifest['attempt'])
    work = next_attempt(out/'runs', key)
    cfg = manifest['config']
    stage = b.load_input(attempt/'inputs'/f'{case}.txt')
    reference = b.references(attempt/'inputs/reference.csv')[case]
    if engine == 'dvrp':
        runtime = attempt/'dvrp-runtime'
        command = dvrp_command(runtime/'dvrp_refactor_test.exe', attempt/'inputs'/f'{case}-dvrp.txt', cfg['seconds'])
    else:
        family = 'type1' if case in ('c101', 'r101', 'rc101') else 'type2'
        runtime = attempt/manifest['original']['engines'][family]['runtime']
        shutil.copytree(runtime/'model', work/'model')
        command = [str(runtime/'cvrp.exe'), str(attempt/'inputs'/f'{case}.txt')]
    b.dump(work/'command.json', command)
    b.dump(out/'active.json', dict(key=key, work=work.relative_to(out).as_posix(), command=command))
    old_path = os.environ.get('PATH', '')
    try:
        os.environ['PATH'] = str(runtime)+os.pathsep+old_path
        metrics = b.run_process(command, work, cfg['seconds'], cfg['memoryMiB'])
    finally:
        os.environ['PATH'] = old_path
    b.dump(work/'metrics.json', metrics)
    (out/'active.json').unlink(missing_ok=True)
    if metrics['stopReason'] == 'Interrupted':
        return None
    log = (work/'stdout.log').read_text(encoding='utf-8', errors='replace')
    row = (assess_dvrp(log, metrics, stage, reference) if engine == 'dvrp' else
           b.assess(log, metrics['exit'], metrics['stopReason'], stage, reference, case))
    if engine == 'dvrp' and row.get('actualProfile'):
        if row['actualProfile'].get('internal_seconds') != format(cfg['seconds']-1, '.16g'):
            row['errors'].append('Actual internal time budget differs from manifest')
            row['review'] = True
            row['optimal'] = row['provenOptimal'] = False
    row.update(metrics, key=key, case=case, engine=engine, repeat=repeat, command=command,
        work=work.relative_to(out).as_posix(), finished=datetime.now().astimezone().isoformat())
    row['evidence'] = b.hashes(work, ['stdout.log', 'stderr.log', 'process.json', 'command.json', 'metrics.json'])
    b.dump(work/'assessment.json', row)
    return row


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', help='New build/ subdirectory; default timestamped')
    parser.add_argument('--resume', action='store_true', help='Continue saved batch/config; no rebuild once ready')
    parser.add_argument('--prepare-only', action='store_true', help='Freeze/build only, no solver runs')
    parser.add_argument('--report-only', action='store_true', help='Verify saved evidence and regenerate report')
    parser.add_argument('--cases', help='Subset of c101,c201,r101,r201,rc101,rc201')
    parser.add_argument('--repeats', type=int, help='Default 3 (36 runs, at most 3 solving hours)')
    parser.add_argument('--seconds', type=float, help='External seconds per run, default/max 300')
    parser.add_argument('--memory-mib', type=float, help='Default/max 6144')
    parser.add_argument('--cplex-root', help='CPLEX install hint; otherwise read local CMake cache')
    parser.add_argument('--routeopt-baseline', default='build/dvrp-gap-20261129', help='Verified frozen CPLEX paired archive')
    args = parser.parse_args(argv)
    if (args.resume or args.report_only) and not args.output:
        parser.error('--resume/--report-only require --output')
    if args.report_only and args.prepare_only:
        parser.error('--report-only and --prepare-only are mutually exclusive')
    out = (ROOT/(args.output or ('build/static-gap-'+datetime.now().strftime('%Y%m%d-%H%M%S')))).resolve()
    if out == ROOT/'build' or not out.is_relative_to((ROOT/'build').resolve()):
        parser.error('Output must be a child of repository build/')
    cfg = config(args)
    if out.exists() and any(out.iterdir()) and not (args.resume or args.report_only):
        parser.error(f'Existing batch. Continue with --output "{out}" --resume, or omit --output for a new timestamped batch')
    if not out.exists() and (args.resume or args.report_only):
        parser.error('No batch to resume/report')
    out.mkdir(parents=True, exist_ok=True)
    with b.run_lock(out):
        request = out/'preparation.json'
        if request.exists():
            old = b.read_json(request)
            cfg = config(args, old['config'])
        else:
            if args.resume or args.report_only:
                raise ValueError('Not a recognized batch; use a new directory, preserve existing files')
            b.dump(request, dict(config=cfg, created=datetime.now().astimezone().isoformat()))
        if (out/'ready.json').exists():
            manifest = b.read_json(out/'manifest.json')
            cfg = config(args, manifest['config'])
        else:
            if args.report_only:
                raise ValueError('Preparation never completed; use --resume to freeze/build a fresh attempt')
            if (out/'checkpoint.json').exists():
                raise ValueError('Completed-run checkpoint without preparation marker; review, do not rebuild')
            # Preserve the narrow interrupted manifest publication window.
            if (out/'manifest.json').exists():
                saved = next_attempt(out, 'unready-evidence')
                for name in ('manifest.json', 'manifest.sha256'):
                    if (out/name).is_file():
                        shutil.copy2(out/name, saved/name)
            manifest = prepare(out, cfg, args.cplex_root, (ROOT/args.routeopt_baseline).resolve())
        verify(out, manifest)
        rows = load_rows(out)
        validate_rows(rows, manifest)
        summary(out, rows, manifest, 'prepared' if args.prepare_only else 'pending')
        if args.prepare_only or args.report_only:
            finished = len(rows) == len(list(schedule(cfg)))
            state = 'review-required' if any(r.get('review') for r in rows) or cross_errors(rows) else ('complete' if finished else 'prepared')
            summary(out, rows, manifest, state)
            print('Report:', out/'summary.md')
            return 0
        if any(r.get('review') for r in rows) or cross_errors(rows):
            summary(out, rows, manifest, 'review-required')
            raise ValueError('Existing audit/process/reference conflict requires review; not silently skipped')
        done = {r['key'] for r in rows}
        pending = [job for job in schedule(cfg) if job[3] not in done]
        print(f'Output: {out}\nPending: {len(pending)}; maximum solving {len(pending)*cfg["seconds"]/3600:.2f} hours.', flush=True)
        print('Keep AC power and power plan unchanged. Serial runs; avoid concurrent compute. Ctrl+C is resumable.', flush=True)
        if os.name == 'nt':
            import ctypes
            ctypes.windll.kernel32.SetErrorMode(0x8003)
        for case, engine, repeat, key in pending:
            verify(out, manifest)
            print(f'[{len(rows)+1}/{len(done)+len(pending)}] {case} {engine} repeat {repeat} ...', flush=True)
            row = execute(out, manifest, case, engine, repeat, key)
            if row is None:
                summary(out, rows, manifest, 'interrupted-resumable')
                print('Interrupted; completed runs saved. Resume with --output', out, '--resume', flush=True)
                return 130
            rows.append(row)
            b.save_records(out, rows)
            errors = cross_errors(rows)
            review = bool(row.get('review') or errors)
            summary(out, rows, manifest, 'review-required' if review else 'running')
            print(f"  {row['status']} {row['wallSeconds']:.3f}s UB={row.get('ub')} LB={row.get('lb')} audit={row.get('validated')} match={row.get('referenceMatch')}", flush=True)
            if review:
                print('REVIEW:', row.get('errors'), errors, flush=True)
                return 2
        verify(out, manifest)
        summary(out, rows, manifest, 'complete')
        b.dump(out/'workspace-integrity.json', dict(changedProtected=b.changed(ROOT, manifest['protected']),
            note='Running frozen programs; concurrent workspace edits do not alter this batch'))
        print('Send back:', out/'summary.md', 'and', out/'summary.json', flush=True)
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print('Interrupted during preparation/report. Preserve output; use --resume.', file=sys.stderr)
        sys.exit(130)
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as exc:
        print('ERROR:', exc, file=sys.stderr)
        sys.exit(2)
