"""User-run, paired Phase 1 comparison (Windows/CPLEX). No checkout or known UB."""
import argparse
import ctypes
from datetime import datetime
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile

sys.dont_write_bytecode = True
import run_dvrp_overnight as night

a, b, ROOT = night.a, night.b, night.ROOT
BASE = '1e6e9ce9a4b4b140f8de5ac17d9d211c66ac9ecd'
APP = Path('packages_dvrp/application/dvrp')
DYNAMIC = 'rc103_r01'
COUNTERS = ('nodes cg_iterations added_columns light_calls heavy_calls exact_calls '
            'labels dominance_checks join_checks backward_groups backward_labels '
            'backward_reuse_starts backward_index_reuses graph_builds cache_hits '
            'backward_cache_hits backward_cache_skipped_arcs backward_cache_fallbacks '
            'lp_cold_builds lp_domain_updates lp_domain_fallbacks lp_simplex_iterations '
            'nodes_split pricing_calls cut_calls cut_lm cut_rcc cut_work cut_retired_lm '
            'ng_rollbacks cut_round_rollbacks enumeration_calls').split()
TIMINGS = ('elapsed_seconds lp_total_seconds lp_optimize_seconds lp_read_seconds '
           'lp_verify_seconds lp_add_seconds lp_model_seconds registration_seconds '
           'snapshot_seconds light_seconds heavy_seconds exact_seconds forward_seconds '
           'backward_seconds join_seconds graph_seconds branch_probe_seconds '
           'cut_seconds enumeration_seconds').split()


def freeze(out):
    archive = out / 'A.zip'
    subprocess.run(['git', '-c', f'safe.directory={ROOT.as_posix()}', 'archive',
                    '--format=zip', '-o', str(archive), BASE, 'packages_dvrp'], cwd=ROOT, check=True)
    with zipfile.ZipFile(archive) as z:
        z.extractall(out / 'A/src')
    snap = out / 'B/src'
    hashes = b.hashes(ROOT, night.h.inventory('packages_dvrp'))
    for name in hashes:
        dest = b.child_path(snap, name)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, dest)
    if b.changed(ROOT, hashes) or b.changed(snap, hashes):
        raise ValueError('Working tree changed while freezing; please retry')
    b.dump(out / 'B-source.json', hashes)
    return dict(A=BASE, archive=b.digest(archive), B=b.git('rev-parse', 'HEAD').strip(),
                workingTree=b.digest(out / 'B-source.json'))


def build(folder, cplex, check):
    tree = folder / 'b'
    configure = ['cmake', '-S', str(folder / 'src' / APP), '-B', str(tree),
                 '-A', 'x64', '-DCMAKE_BUILD_TYPE=Release', '-DDVRP_BUILD_SOLVER=ON',
                 '-DROUTEOPT_SOLVER=CPLEX', '-DCPLEX_ROOT=' + str(cplex),
                 '-DBUILD_TESTING=ON', '-DDVRP_BUILD_BP_SOLVER_TESTS=ON']
    if check:
        configure += ['-DDVRP_BUILD_' + group + '_TESTS=ON'
                      for group in ('ROOT_CG', 'BRANCHING', 'PRICING', 'BP')]
    b.logged_command(configure, folder / 'configure.log', folder)
    compile_cmd = ['cmake', '--build', str(tree), '--config', 'Release', '--parallel', '4', '--target']
    b.logged_command(compile_cmd + ['dvrp_solve'], folder / 'build.log', folder)
    if check:
        targets = ['dvrp_layered_cg_test', 'dvrp_cg_data_test', 'dvrp_root_cg_test', 'dvrp_cut_cg_test',
                   'dvrp_branching_test', 'dvrp_bidirectional_test', 'dvrp_bp_tree_test']
        b.logged_command(compile_cmd + targets, folder / 'check-build.log', folder)
        pattern = (r'^dvrp_(layered_cg_(proof|dynamic|exact_batch|bidirectional_domains|bidirectional_flow)'
                   r'|cg_data_(registration|snapshots|incremental|rebuild|dynamic)'
                   r'|root_cg_context|cut_cg_(automatic|lm_automatic|lm_reserve)|branching_candidates'
                   r'|bidirectional_(routeopt|boundaries|capacity_split)|bp_tree_stale)$')
        b.logged_command(['ctest', '--test-dir', str(tree), '-C', 'Release', '-j', '1',
                          '--no-tests=error', '--output-on-failure', '-R', pattern],
                         folder / 'check.log', folder)
    return tree / 'Release/dvrp_solve.exe'


def execute(command, work, limit):
    work.mkdir()
    pinned = False

    def monitor(proc):
        nonlocal pinned
        if not pinned:
            if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(proc._handle), ctypes.c_size_t(1)):
                if proc.poll() is not None:
                    return None
                raise OSError('CPU affinity failed')
            pinned = True
        return b.peak_memory(proc)

    result = b.run_process(command, work, limit, 6144, memory_reader=monitor)
    result.update(affinityApplied=pinned, cpuAffinityMask=1, externalSeconds=limit)
    b.dump(work / 'execution.json', result)
    return result, (work / 'stdout.log').read_text(encoding='utf-8', errors='replace')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def records(log, key):
    return [a.solomon.fields(line) for line in re.findall('^' + key + r' (.*)$', log, re.M)]


def read_stage(block):
    st, solve, metrics = (a.one_fields(block, key) for key in ('STAGE', 'SOLVE', 'METRICS'))
    idx = int(st['id'])
    routes = records(block, 'ROUTE')
    starts = records(block, 'START')
    require(all(int(f['stage']) == idx for f in [solve, metrics, *routes, *starts]), 'Stage id mismatch')
    require(all(f['executed'] == solve['executed'] for f in routes), 'Route execution flag mismatch')
    raw = {**solve, **metrics}
    work = {key: a.numeric(raw[key]) for key in COUNTERS + TIMINGS if raw.get(key) not in (None, 'NA', 'null')}
    return dict(stage=idx, status=solve['status'], dispatched=solve['executed'] == 'true',
                ub=a.numeric(solve['ub']), lb=a.numeric(solve['lb']),
                rootLb=a.numeric(raw.get('root_lower_bound')), rootLp=a.numeric(raw.get('root_lp_objective')),
                firstIncumbentSeconds=a.numeric(raw.get('first_incumbent_seconds')),
                input=dict(stage=st, starts=sorted(starts, key=lambda f: int(f['key']))),
                routes=sorted([[int(f['start']), f['customers']] for f in routes]), work=work)


def read_dynamic(row, log, fixture, scope, seconds):
    cfg = a.one_fields(log, 'CONFIG')
    require(cfg['profile'] == '"aligned"' and cfg['profile_revision'] == {'A': '10', 'B': '11'}[row['side']] and cfg['solver'] == '"CPLEX"'
            and cfg['lm_scope'] == scope and cfg['lm_retirement'] == 'dual'
            and a.numeric(cfg['stage_seconds']) == seconds and cfg['search_cutoff'] == 'NA',
            'Unexpected dynamic configuration')
    row['options'] = cfg['options_id']
    customers = {}
    releases = {0.0}
    for line in fixture.read_text(encoding='utf-8-sig').splitlines():
        f = line.split()
        if len(f) == 8 and f[0].isdigit() and int(f[0]) > 0:
            customers[int(f[0])] = list(map(float, f[1:7]))
            releases.add(float(f[7]))
    events = sorted(releases)
    cumulative = 0.
    # Audit each witness at the reported starts. This does not independently replay vehicle motion.
    blocks = re.split(r'(?m)(?=^STAGE )', log)[1:]
    for idx, block in enumerate(blocks):
        if row['execution']['stopReason'] and idx == len(blocks)-1 and not records(block, 'ADVANCE'):
            break  # A killed process may be part-way through its last log record.
        stage = read_stage(block)
        st = stage['input']['stage']
        require(idx < len(events) and stage['stage'] == idx and abs(float(st['time']) - events[idx]) < 1e-6,
                f'Stage {idx}: disclosure schedule mismatch')
        starts = {int(f['key']): [float(f[k]) for k in ('x', 'y', 'time', 'remaining_capacity')]
                  for f in stage['input']['starts']}
        require(0 in starts and len(starts) == len(stage['input']['starts']) == 1 + int(st['external_starts']),
                f'Stage {idx}: invalid starts')
        problem = dict(customers={int(i): customers[int(i)] for i in st['customers'].strip('[]').split(',') if i},
                       starts=starts, depot=[float(st[k]) for k in ('return_x', 'return_y', 'return_deadline')])
        ub, lb = stage['ub'], stage['lb']
        if ub is not None or stage['routes']:
            empty = not problem['customers'] and len(starts) == 1 and ub == 0 and not stage['routes']
            require(empty or b.check_witness(block, problem, ub), f'Stage {idx}: missing witness')
        require(lb is None or ub is None or lb <= ub + 1e-5, f'Stage {idx}: inconsistent bounds')
        if stage['status'] == 'Optimal':
            tol = float(cfg['abs_gap_tolerance']) + float(cfg['rel_gap_tolerance']) * max(1., abs(ub or 0.))
            require(stage['dispatched'] and lb is not None and ub is not None and abs(ub-lb) <= tol <= 1e-3,
                    f'Stage {idx}: invalid optimum')
            advance = a.one_fields(block, 'ADVANCE')
            cumulative += float(advance['distance'])
            require(int(advance['stage']) == idx and abs(cumulative-float(advance['cumulative'])) <= 1e-5
                    and advance['operation'] == ('finish' if idx+1 == len(events) else 'event'),
                    f'Stage {idx}: invalid advance')
        else:
            require(idx == len(blocks)-1 and not stage['dispatched'] and not records(block, 'ADVANCE'),
                    f'Stage {idx}: nonoptimal dispatch')
        row['stages'].append(stage)
    if row['execution']['stopReason']:
        return
    require(row['stages'], 'No complete dynamic stage record')
    summary = a.one_fields(log, 'SUMMARY')
    require(int(summary['solve_calls']) == len(row['stages']) and abs(cumulative-float(summary['actual_distance'])) < 1e-5,
            'Bad solve count or cumulative distance')
    status = row['stages'][-1]['status']
    if status == 'Optimal':
        require(row['execution']['exit'] == 0 and summary['complete'] == 'true' and len(blocks) == len(events)
                and int(summary['served']) == len(customers) == 100, 'Incomplete dynamic run')
        row.update(status='Completed', complete=True, value=float(summary['actual_distance']))
    else:
        expected = {'TimeLimit': 4, 'NodeLimit': 5, 'ResourceLimit': 5, 'IterationLimit': 5, 'Infeasible': 3}
        require(summary['complete'] == 'false' and expected.get(status) == row['execution']['exit'],
                'Dynamic failure: ' + status)
        row['status'] = status

def run(out, side, exe, case, scope, fixture, stage, ref, args):
    task = dict(case=case, variant='current')
    cfg = dict(seconds=args.seconds, routeoptPolicy=True)
    command = ([str(exe), str(fixture), '--profile', 'aligned', '--stage-seconds', str(args.seconds),
                '--lm-scope', scope, '--lm-retirement', 'dual'] if scope else night.command_for(exe, fixture, task, cfg))
    if not scope:
        command.extend(['--lp-reuse', 'off'])  # Preserve the phase-1 option identity on both sides.
    name = case + ('-' + scope if scope else '')
    print(f'{name} {side} ...', flush=True)
    execution, log = execute(command, out / f'{name}-{side}', args.dynamic_seconds if scope else args.seconds)
    stop = execution['stopReason']
    row = dict(name=name, side=side, status=stop or 'AuditFailure', execution=execution, stages=[],
               complete=False, value=None, errors=[])
    if stop == 'Interrupted':
        raise KeyboardInterrupt()
    try:
        require(execution['affinityApplied'] and stop not in ('MonitorError', 'CleanupError'), 'Process monitor failed')
        if scope:
            read_dynamic(row, log, fixture, scope, args.seconds)
        elif not stop:
            result = night.evaluate(log, execution, stage, ref, task, cfg, [], phase1_side=side)
            row.update(status=result['status'], complete=result['optimal'], value=result['ub'],
                       reference=ref, validated=result['validated'], errors=result['errors'])
            row['options'] = result['profile']['options_id']
            row['stages'].append(read_stage(log))
    except (AssertionError, ValueError, TypeError, KeyError, IndexError) as exc:
        row['errors'].append(str(exc) or type(exc).__name__)
        row.update(status=stop or 'AuditFailure', complete=False)
    row['total'] = {k: sum(s['work'][k] for s in row['stages']) for k in COUNTERS + TIMINGS
                    if row['stages'] and all(k in s['work'] for s in row['stages'])}
    print(f"  {row['status']} {execution['wallSeconds']:.2f}s stages={len(row['stages'])} {row['errors']}", flush=True)
    return row


def compare(x, y):
    pair = dict(name=x['name'], differentInputs=[], differentRoutes=[], conflicts=[], workDelta={}, speedup=None)
    for u, v in zip(x['stages'], y['stages']):
        i = u['stage']
        if u['input'] != v['input']:
            pair['differentInputs'].append(i)
        elif any(l['lb'] is not None and r['ub'] is not None and l['lb'] > r['ub'] + 1e-5
                 for l, r in [(u, v), (v, u)]):
            pair['conflicts'].append(i)
        if u['routes'] != v['routes']:
            pair['differentRoutes'].append(i)
    if x['complete'] and y['complete']:
        pair['sameOptions'] = x['options'] == y['options']
        pair['sameValue'] = abs(x['value'] - y['value']) < 1e-5
        pair['changedCounts'] = {k: [x['total'][k], y['total'][k]] for k in COUNTERS
                                 if k in x['total'] and k in y['total'] and x['total'][k] != y['total'][k]}
        if (pair['sameOptions'] and pair['sameValue'] and not pair['differentInputs'] and not pair['conflicts']
                and not pair['differentRoutes'] and len(x['stages']) == len(y['stages'])):
            pair['speedup'] = x['execution']['wallSeconds'] / y['execution']['wallSeconds']
            pair['workDelta'] = {k: y['total'][k] - v for k, v in x['total'].items()
                                 if k in y['total'] and v != y['total'][k]}
    return pair


def report(out, rows):
    pairs = []
    lines = ['# Phase 1 · DVRP A/B', '', 'A = 1e6e9ce，B = 当前工作区。静态值为 UB；动态值为整程实际距离（非全局最优声明）。',
             '阶段见证按日志起点核查，未独立重放行驶。只对完成且配置、状态、目标和路线一致的配对计算 A/B（>1 为加速）。',
             '工作量变化单列；若轮数、标签或分支节点不同，耗时比也包含搜索轨迹变化。',
             '超时与错误不计速；分项秒数有重叠。JSON 保留各阶段指标及同轨迹 B−A 差值。', '',
             '|实例|版本|状态|墙秒/阶段秒|值|阶段数|CG|EXACT 次|EXACT 秒|后向秒|拼接秒|LP 秒|',
             '|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    def line(title, side, status, seconds, value, count, work):
        stats = [work.get(k) for k in ('cg_iterations', 'exact_calls', 'exact_seconds',
                                       'backward_seconds', 'join_seconds', 'lp_total_seconds')]
        cells = [title, side, status, seconds, value, count, *stats]
        return '|' + '|'.join('—' if n is None else f'{n:.3f}' if isinstance(n, float)
                              else str(n) for n in cells) + '|'

    for r in rows:
        lines.append(line(r['name'], r['side'], r['status'], r['execution']['wallSeconds'],
                          r['value'], len(r['stages']), r['total']))
        for s in r['stages']:
            if s['stage'] in (8, 9):
                lines.append(line(f"↳ stage {s['stage']}", r['side'], s['status'],
                                  s['work'].get('elapsed_seconds'), s['ub'], None, s['work']))
    lines.append('')
    for i in range(0, len(rows)-1, 2):
        x, y = sorted(rows[i:i+2], key=lambda r: r['side'])
        p = compare(x, y)
        pairs.append(p)
        speed = f"{p['speedup']:.3f}×" if p['speedup'] is not None else '—'
        lines.append(f"- {p['name']}：A/B {speed}；状态输入分叉 {p['differentInputs']}；"
                     f"路线不同 {p['differentRoutes']}；同状态界冲突 {p['conflicts']}。")
        if p.get('changedCounts'):
            lines.append('  - 工作量 A→B：' + '，'.join(f'{k} {u:g}→{v:g}' for k, (u, v) in p['changedCounts'].items()))
    lines.extend(f"- {r['name']} {r['side']}：{e}" for r in rows for e in r['errors'])
    b.dump(out / 'summary.json', dict(rows=rows, pairs=pairs))
    b.atomic_text(out / 'summary.md', '\n'.join(lines) + '\n')
    return any(p['conflicts'] or p.get('sameOptions') is False or
               (p.get('sameValue') is False and not p['differentRoutes']) for p in pairs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cases', default='c201,c203,rc201,rc103_r01', help='CSV; rc103_r01 runs both lm scopes')
    parser.add_argument('--seconds', type=int, default=300, help='Static process limit / dynamic per-stage limit')
    parser.add_argument('--dynamic-seconds', type=int, default=900, help='External limit per dynamic process')
    parser.add_argument('--cplex-root')
    parser.add_argument('--skip-checks', action='store_true', help='Skip candidate CTest smoke checks')
    args = parser.parse_args()
    names = [s.strip().lower() for s in args.cases.split(',')]
    require(os.name == 'nt' and __debug__, 'Use Windows Python without -O')
    require(3 <= args.seconds <= 1800 and args.dynamic_seconds >= 3, 'Invalid time limit')
    require(len(set(names)) == len(names) and set(names) <= set(b.CASES) | {DYNAMIC}, 'Invalid or duplicate cases')
    if not shutil.which('cmake'):
        os.environ['PATH'] = r'C:\Program Files\CMake\bin;' + os.environ.get('PATH', '')
    try:
        cplex = night.gap.cplex_root(args.cplex_root)
    except ValueError:
        if args.cplex_root:
            raise
        cplex = night.gap.cplex_root('D:/Applications/Development Tools/CPLEX_Studio221')
    out = ROOT / 'build' / datetime.now().strftime('p1-%y%m%d-%H%M%S-%f')
    out.mkdir(parents=True)
    print('Output:', out, flush=True)
    sources = freeze(out)
    records_, stages = a.freeze_inputs(out, [n for n in names if n != DYNAMIC])
    refs = b.references(ROOT / 'reference/benchmark-reference/benchmark-reference.csv')
    if DYNAMIC in names:
        name = DYNAMIC + '.txt'
        shutil.copy2(out / 'B/src' / APP / 'instance/chen_xu_2006_event_v1' / name, out / name)
        records_[DYNAMIC] = dict(dvrp=name, dvrpHash=b.digest(out / name))
    print('Building baseline and candidate. Checks:', 'skipped' if args.skip_checks else 'candidate only', flush=True)
    exes = {s: build(out / s, cplex, s == 'B' and not args.skip_checks) for s in 'AB'}
    runtime = {s: {p.name: b.digest(p) for p in exe.parent.glob('*.dll')} for s, exe in exes.items()}
    require(runtime['A'] and runtime['A'] == runtime['B'], 'Missing or mismatched CPLEX DLLs')
    b.dump(out / 'manifest.json', dict(args=vars(args), host=b.host_info(), cplex=str(cplex), sources=sources,
                                     runtime=runtime, exe={s: b.digest(p) for s, p in exes.items()}, inputs=records_))
    rows = []
    tasks = [(n, scope) for n in names for scope in (('shared', 'per-start') if n == DYNAMIC else (None,))]
    for i, (case, scope) in enumerate(tasks):
        for side in ('AB' if i % 2 == 0 else 'BA'):
            rec = records_[case]
            fixture = out / rec['dvrp']
            require(b.digest(fixture) == rec['dvrpHash'], 'Frozen fixture changed')
            rows.append(run(out, side, exes[side], case, scope, fixture, stages.get(case), refs.get(case), args))
            if report(out, rows) or rows[-1]['errors']:
                raise ValueError('Review required; inspect ' + str(out / 'summary.md'))
    print('Send back:', out / 'summary.md', 'and', out / 'summary.json')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        sys.exit('ERROR: ' + str(error))
