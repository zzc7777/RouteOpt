"""Paired DVRP trajectory timings. Run with --dry-run or --smoke before a batch."""
import argparse
import csv
import hashlib
import itertools
import json
import math
import statistics
import subprocess
import time
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP = HERE.parents[1]
ROOT = APP.parents[2]
DATA = APP / 'instance/chen_xu_2006_event_v1'
DEFAULT_SOLVER = ROOT / 'build/mixed-r1c/Release/dvrp_solve.exe'
# One fixed trajectory per Solomon family. Never substitute based on runtime.
BASES = ('rc103', 'r102', 'c201', 'rc202', 'r201', 'c104')
MODES = ('off', 'lm', 'mixed_only')
COMBINED_MODES = ('off', 'lm', 'mixed')
ORDERS = tuple(itertools.permutations(MODES))


@dataclass(frozen=True)
class Sample:
    path: Path
    events: int
    customers: int
    initial: int


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def samples(smoke):
    if smoke:
        return [Sample(HERE / f'mixed_r1c_{name}.txt', 2, 3, 1) for name in ('window', 'triangle')]
    with (DATA / 'manifest.csv').open(encoding='utf-8-sig', newline='') as src:
        rows = {r['base']: r for r in csv.DictReader(src) if int(r['replicate']) == 1}
    selected = []
    for base in BASES:
        row = rows[base]
        path = DATA / f'{base}_r01.txt'
        if row['file'] != path.name or sha(path) != row['file_sha256']:
            raise ValueError(f'Input does not match event_v1 manifest: {path}')
        initial = int(row['initial'])
        selected.append(Sample(path, int(row['events_including_zero']), initial + int(row['dynamic']), initial))
    return selected


def time_limit(seconds, batch_seconds, count):
    if batch_seconds is None:
        return seconds
    # Use an equal budget fixed BEFORE observing any results. Never give
    # later configurations more time just because earlier ones finished fast.
    # Reserve time for process cleanup, input checks and incremental reports.
    return (batch_seconds - max(1, math.ceil(count * 0.1))) // count


def command(exe, sample, mode, seconds, combined=False, *, mixed_selection=None, mixed_updates=None):
    if mode not in (COMBINED_MODES if combined else MODES):
        raise ValueError(f'Unsupported arm: {mode}')
    mixed = {'mixed_only': 'only', 'mixed': 'on'}.get(mode, 'off')
    cmd = [str(exe), str(sample.path), '--profile', 'aligned', '--resource-mode', 'full',
           '--lm-scope', 'per-start', '--cuts', 'off' if mode == 'off' else 'lm',
           '--mixed-r1c', mixed, '--stage-seconds', str(seconds)]
    if not combined:
        cmd.extend(['--initial-cuts', 'lm'])
    if mode == 'mixed_only':
        if mixed_selection is not None:
            cmd.extend(['--mixed-selection', mixed_selection])
        if mixed_updates is not None:
            cmd.extend(['--mixed-updates', str(mixed_updates)])
    return cmd


def execute(cmd, log, seconds):
    # The CLI limits one stage only. Bound the whole native process, launch
    # included. Keep stdout/stderr separate and retain the last flushed stage.
    with log.open('xb') as out, log.with_suffix('.err').open('xb') as err:
        start = time.perf_counter()
        with subprocess.Popen(cmd, cwd=ROOT, stdout=out, stderr=err) as proc:
            try:
                proc.wait(timeout=max(0, seconds - (time.perf_counter() - start)))
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                return proc.returncode, True, time.perf_counter() - start
            except BaseException:
                proc.kill()
                proc.wait()
                raise
        return proc.returncode, False, time.perf_counter() - start


def fields(line):
    # The numeric fields and identifiers used here never contain spaces.
    return {k: v.strip('"') for k, v in (item.split('=', 1) for item in line.split() if '=' in item)}


def stage_matches(s, mode, combined, interrupted):
    if s['phase'] == 'invalid' or (s['stage'] == '0') != (s['phase'] == 'static'):
        return False
    policy = mode
    if not combined:
        if s['phase'] == 'static':
            policy = 'lm'
        elif mode == 'mixed_only' and not s['external']:
            policy = 'off'
        # The process may be killed just after STAGE but before STAGE_CUTS.
        if not (interrupted and s['status'] == 'Pending' and not s['policy']):
            if s['policy'] != policy or not s['stage_options_id']:
                return False
    if s['cut_rcc'] or s['priced_rcc_peak'] or not s['pricing_ok']:
        return False
    if policy in ('lm', 'off') and (s['mixed_selected'] or s['mixed_evaluations'] or s['priced_mixed_peak']):
        return False
    if policy in ('off', 'mixed_only') and s['priced_customer_peak']:
        return False
    return policy != 'off' or not s['cut_lm']


def read_run(log, sample, mode, seconds, code, timeout, elapsed, combined=False, initial_id=None,
             *, mixed_selection=None, mixed_updates=None):
    case = sample.path.stem
    config, summary, wall, stages = {}, {}, {}, {}
    with log.open(encoding='utf-8', errors='replace') as stream:
        for line in stream:
            if not line.endswith('\n'):  # possibly interrupted mid-write
                continue
            tag = line.partition(' ')[0]
            if tag == 'CONFIG':
                config = fields(line)
            elif tag == 'SUMMARY':
                summary = fields(line)
            elif tag == 'WALL':
                wall = fields(line)
            elif tag == 'STAGE':
                f = fields(line)
                stages[f['id']] = dict(case=case, mode=mode, stage=f['id'], time=f['time'],
                    external=int(f['external_starts']), state=[line], accepted=False, status='Pending',
                    objective='', root_lower_bound='', nodes=0, elapsed_seconds='', cut_lm=0, cut_rcc=0,
                    cut_seconds=0, pricing_seconds=0, mixed_selected=0, mixed_evaluations=0,
                    mixed_search_seconds=0, priced_mixed_peak=0, priced_customer_peak=0, priced_rcc_peak=0,
                    labels=0, cg_iterations=0, light_calls=0, heavy_calls=0, exact_calls=0,
                    dominance_checks=0, join_checks=0, cut_round_rollbacks=0, root_batches=0,
                    root_updates=0, root_memory_calls=0, root_memory_seconds=0, lp_total_seconds=0,
                    root_cut_rank1_calls=0,
                    pricing_ok=True, policy='', stage_options_id='')
            elif tag in ('START', 'SOLVE', 'METRICS', 'ROOT_PROGRESS', 'ROOT_CUT', 'ROOT_WORK', 'STAGE_CUTS'):
                f = fields(line)
                s = stages[f['stage']]
                if tag == 'START':
                    s['state'].append(line)
                elif tag == 'STAGE_CUTS':
                    s.update(policy=f['policy'], stage_options_id=f['options_id'])
                elif tag == 'SOLVE':
                    s.update(status=f['status'], objective=f['ub'],
                             accepted=f['executed'] == 'true' and f['status'] == 'Optimal')
                elif tag == 'ROOT_WORK':
                    if f.get('work') == 'cut_rank1':
                        s['root_cut_rank1_calls'] += sum(int(f[level]) for level in ('light', 'heavy', 'exact'))
                elif tag == 'ROOT_CUT':
                    updates = int(f.get('updates', 0))
                    s['root_batches'] += int(updates > 0)
                    s['root_updates'] += updates
                    s['root_memory_calls'] += int(f.get('memory_calls', 0))
                    s['root_memory_seconds'] += float(f.get('memory_seconds', 0))
                elif tag == 'ROOT_PROGRESS':
                    # priced_lm includes mixed rows. Subtract on each observation,
                    # since two separate maxima can hide ordinary rows.
                    mixed = int(f.get('priced_mixed_r1c', 0))
                    lm = int(f['priced_lm']) if f.get('priced_lm', 'NA') != 'NA' else 0
                    rcc = int(f['priced_rcc']) if f.get('priced_rcc', 'NA') != 'NA' else 0
                    s['pricing_ok'] &= 0 <= mixed <= lm
                    s['priced_customer_peak'] = max(s['priced_customer_peak'], lm - mixed)
                    s['priced_mixed_peak'] = max(s['priced_mixed_peak'], mixed)
                    s['priced_rcc_peak'] = max(s['priced_rcc_peak'], rcc)
                else:
                    s['elapsed_seconds'] = float(f['elapsed_seconds'])
                    s['root_lower_bound'] = f.get('root_lower_bound', '')
                    for key in ('nodes', 'cut_lm', 'cut_rcc', 'mixed_selected', 'mixed_evaluations',
                                'labels', 'cg_iterations', 'light_calls', 'heavy_calls', 'exact_calls',
                                'dominance_checks', 'join_checks', 'cut_round_rollbacks'):
                        s[key] = int(f.get(key, 0))
                    for key in ('lp_total_seconds', 'cut_seconds', 'mixed_search_seconds'):
                        s[key] = float(f.get(key, 0))
                    s['pricing_seconds'] = sum(float(f.get(k, 0)) for k in ('light_seconds', 'heavy_seconds', 'exact_seconds'))
    records = list(stages.values())
    for s in records:
        # Same trajectory, same customers, time, fixed cost, origins and resources.
        s['state'] = hashlib.sha256(''.join(sorted(s['state'])).encode()).hexdigest()
        # Simulation time classifies the stage. Only METRICS measures solve time.
        t = float(s['time'])
        s['phase'] = 'static' if t == 0 else 'dynamic' if math.isfinite(t) and t > 0 else 'invalid'
    timed = [s for s in records if s['accepted'] and s['elapsed_seconds'] != ''
             and math.isfinite(s['elapsed_seconds']) and s['elapsed_seconds'] >= 0]
    initial = [s for s in timed if s['phase'] == 'static' and s['stage'] == '0']
    dynamic = [s for s in timed if s['phase'] == 'dynamic']
    static_s = initial[0]['elapsed_seconds'] if initial else ''
    completed_dynamic_s = math.fsum(s['elapsed_seconds'] for s in dynamic)
    done = sum(s['accepted'] for s in records)
    totals = {k: sum(s[k] for s in records) for k in ('nodes', 'cut_lm', 'cut_rcc', 'cut_seconds',
              'pricing_seconds', 'mixed_selected', 'mixed_evaluations', 'mixed_search_seconds')}
    # Stage work and timing use the same accepted, positive-time stages as dynamic_s.
    for k in ('labels', 'cg_iterations',
              'light_calls', 'heavy_calls', 'exact_calls', 'nodes', 'dominance_checks', 'join_checks', 'cut_round_rollbacks',
              'root_cut_rank1_calls', 'root_batches', 'root_updates', 'root_memory_calls', 'mixed_selected', 'mixed_evaluations'):
        totals['dynamic_'+k] = sum(s[k] for s in dynamic)
    for k in ('cut_seconds', 'lp_total_seconds', 'pricing_seconds', 'mixed_search_seconds', 'root_memory_seconds'):
        totals['dynamic_'+k] = math.fsum(s[k] for s in dynamic)
    expected = dict(profile='aligned', resource_mode='full', lm_scope='per-start', search_cutoff='NA',
                    stage_seconds=str(seconds), cut_mode='0' if mode == 'off' else '2')
    if mode == 'mixed_only':
        if mixed_selection is not None:
            expected['mixed_selection'] = mixed_selection
        if mixed_updates is not None:
            expected['mixed_updates'] = str(mixed_updates)
    observed_id = stages.get('0', {}).get('stage_options_id', '')
    matches = (all(config.get(k) == v for k, v in expected.items())
               and config.get('mixed_search', 'beam') == 'beam'
               and config.get('initial_cuts') == (None if combined else 'lm')
               and config.get('mixed_r1c', 'false') == ('true' if mode in ('mixed', 'mixed_only') else 'false')
               and config.get('mixed_only', 'false') == ('true' if mode == 'mixed_only' else 'false')
               and (combined or not initial_id or not observed_id or observed_id == initial_id)
               and all(stage_matches(s, mode, combined, timeout and s is records[-1]) for s in records))
    if timeout and not config:
        status = 'Timeout'
    elif not matches:
        status = 'ConfigError'
    elif timeout or code == 4:
        status = 'Timeout'
    elif code == 0 and summary.get('complete') == 'true' and summary.get('status') == 'Completed' and (
            done == len(records) == sample.events and summary.get('solve_calls') == str(sample.events)
            and summary.get('served') == str(sample.customers) and 'actual_distance' in summary and 'seconds' in wall
            and len(initial) == 1 and len(dynamic) == sample.events - 1):
        status = 'Completed'
    else:
        status = {3: 'Infeasible', 5: 'ResourceLimit'}.get(code, 'Error')
    run = dict(case=case, mode=mode, status=status, initial_customers=sample.initial, static_s=static_s,
               dynamic_s=completed_dynamic_s if status == 'Completed' else '',
               solve_s=static_s + completed_dynamic_s if status == 'Completed' else '',
               wall_s=round(elapsed, 6), solver_wall_s=wall.get('seconds', ''),
               completed_dynamic_stages=len(dynamic), completed_dynamic_s=completed_dynamic_s,
               completed_stages=done, expected_stages=sample.events, external_stages=sum(s['external'] > 0 for s in records),
               priced_mixed_stages=sum(s['priced_mixed_peak'] > 0 for s in records),
               actual_distance=summary.get('actual_distance', '') if status == 'Completed' else '',
               **totals, exit_code=code, killed=timeout, config_ok=matches, solver=config.get('solver', ''),
               options_id=config.get('options_id', ''), initial_options_id=observed_id, log=log.name)
    return run, records


def ratios(runs, base, candidate, metric='dynamic_s'):
    times = {(r['case'], r['mode']): r[metric] for r in runs if r['status'] == 'Completed'
             and r[metric] != '' and r[metric] > 0 and (metric != 'static_s' or r['initial_customers'] > 0)}
    return [t / times[case, candidate] for (case, mode), t in times.items() if mode == base and (case, candidate) in times]


def show_time(value):
    return f'{value:.6f}' if value != '' else '—'


def speedup(values):
    return f'{statistics.geometric_mean(values):.3f}×' if values else '—'


def write_csv(path, rows):
    if rows:
        with path.open('w', newline='', encoding='utf-8-sig') as stream:
            writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
            writer.writeheader()
            writer.writerows(rows)


def report(out, runs, stages, planned, seconds, smoke, combined=False, *, mixed_selection=None, mixed_updates=None):
    write_csv(out / 'runs.csv', runs)
    write_csv(out / 'stages.csv', stages)
    modes = COMBINED_MODES if combined else MODES
    third = modes[-1]
    design = ('历史联合对照。off 全程无割，lm 使用客户加权 lm-SRC，mixed 在 lm 上增加混合 R1C。' if combined else
              '三组时刻 0 均用普通 lm-SRC。之后 off 无割，lm 仅用普通 lm-SRC，mixed_only 仅用混合 R1C，'
              '没有外部车时 mixed_only 无割。')
    if mixed_selection is not None or mixed_updates is not None:
        design += (f' mixed_only 的混合割选择方式为 `mixed_selection={mixed_selection or "求解器默认"}`，'
                   f'每轮更新上限为 `mixed_updates={mixed_updates or "求解器默认"}`。')
    lines = ['# DVRP 三组速度对照' + ('（仅冒烟）' if smoke else ''),
             '', f'已运行 {len(runs)}/{planned}，每次最多 {seconds} 秒。full 资源，关闭 RCC。{design}',
             '', '## 动态求解时间对比', '',
             '只累加时刻大于 0 的阶段，包括没有外部车的阶段。加速比为前组耗时除以后组耗时，超过 1 表示后组更快。',
             '', f'| 轨迹 | off 秒 | lm 秒 | {third} 秒 | lm / {third} | off / lm | off / {third} |',
             '|---|---:|---:|---:|---:|---:|---:|']
    comparisons = [('lm', third), ('off', 'lm'), ('off', third)]
    for case in dict.fromkeys(r['case'] for r in runs):
        group = [r for r in runs if r['case'] == case]
        times = {r['mode']: show_time(r['dynamic_s']) if r['status'] == 'Completed' else r['status'] for r in group}
        cells = [case] + [times.get(mode, '—') for mode in modes]
        cells.extend(speedup(ratios(group, a, b)) for a, b in comparisons)
        lines.append('| ' + ' | '.join(cells) + ' |')
    lines += ['', '## 配对加速比', '',
              '只对两组都完成且对应耗时为正的轨迹取几何平均，括号为配对数。静态加速比排除初始客户数为零的轨迹。',
              '', '| 对照 | **动态** | 静态 | 求解合计 | 进程总耗时 |', '|---|---:|---:|---:|---:|']
    for a, b in comparisons:
        cells = [f'{a} / {b}']
        for metric in ('dynamic_s', 'static_s', 'solve_s', 'wall_s'):
            values = ratios(runs, a, b, metric)
            cells.append(f'{speedup(values)} ({len(values)})' if values else '无完整配对')
        lines.append('| ' + ' | '.join(cells) + ' |')
    lines += ['', '## 分阶段耗时（秒）', '',
              '静态为时刻 0 的初始规划。求解合计为静态加动态。进程总耗时还包括启动、事件推进、输出和退出。'
              '未完成轨迹仅列已完成阶段的累计值，完整动态时间和求解合计留空。',
              '', '| 轨迹 | 组别 | 状态 | 初始客户 | 静态 | **动态** | 求解合计 | 进程总耗时 | 动态完成数 | 已完成动态秒 |',
              '|---|---|---|---:|---:|---:|---:|---:|---:|---:|']
    for r in runs:
        cells = [r['case'], r['mode'], r['status'], str(r['initial_customers'])]
        cells.extend(show_time(r[k]) for k in ('static_s', 'dynamic_s', 'solve_s', 'wall_s'))
        cells += [f"{r['completed_dynamic_stages']}/{r['expected_stages'] - 1}", show_time(r['completed_dynamic_s'])]
        lines.append('| ' + ' | '.join(cells) + ' |')
    lines += ['', '## 已完成动态阶段的工作量', '',
              '按正时刻且已接受的阶段累计。未完成轨迹只显示进度，不能直接按合计比较。'
              '根记忆调用和根 Rank-1 重定价按根节点统计，其余计数覆盖整树。', '',
              '| 轨迹 | 组别 | 动态完成数 | 节点 | 列生成迭代 | 标签 | 支配检查 | 根记忆调用 | 根 Rank-1 重定价 | 割秒 | 定价秒 |',
              '|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    for r in runs:
        lines.append('| {case} | {mode} | {completed_dynamic_stages} | {dynamic_nodes} | {dynamic_cg_iterations} | '
                     '{dynamic_labels} | {dynamic_dominance_checks} | {dynamic_root_memory_calls} | '
                     '{dynamic_root_cut_rank1_calls} | '
                     '{dynamic_cut_seconds:.4f} | {dynamic_pricing_seconds:.4f} |'.format(**r))
    lines += ['', '## 全程工作量', '', '未完成组的工作量只含已写入日志的数据。', '',
              '| 轨迹 | 组别 | 状态 | 完成阶段 | 节点 | 割秒 | 定价秒 | 根有混合定价的阶段 | 行驶距离 |',
              '|---|---|---|---:|---:|---:|---:|---:|---:|']
    for r in runs:
        lines.append('| {case} | {mode} | {status} | {completed_stages}/{expected_stages} | '
                     '{nodes} | {cut_seconds:.3f} | {pricing_seconds:.3f} | {priced_mixed_stages} | {actual_distance} |'.format(**r))
    lines.append('')
    for mode in modes:
        group = [r['status'] for r in runs if r['mode'] == mode]
        lines.append(f"- {mode} 共运行 {len(group)} 次，完成 {group.count('Completed')} 次，超时 {group.count('Timeout')} 次")
    # Even if a later stage times out, identical completed subproblems remain
    # useful for diagnosis. Do not mix those times into full-trajectory ratios.
    valid = {(r['case'], r['mode']) for r in runs if r['config_ok'] and r['status'] in ('Completed', 'Timeout')}
    by_state = {(s['case'], s['state'], s['mode']): s for s in stages
                if s['phase'] == 'dynamic' and s['external'] and s['accepted'] and s['elapsed_seconds'] != ''
                and math.isfinite(s['elapsed_seconds']) and s['elapsed_seconds'] >= 0 and (s['case'], s['mode']) in valid}
    pairs = [(s, by_state[c, k, third]) for (c, k, m), s in by_state.items()
             if m == 'lm' and (c, k, third) in by_state]
    mismatches = [f"{x['case']}#{x['stage']}" for x, y in pairs if not math.isclose(
        float(x['objective']), float(y['objective']), rel_tol=1e-7, abs_tol=1e-6)]
    lines += ['', '## 相同起点和客户的阶段核对', '',
              f'lm 和 {third} 共同完成且有外部起点的相同阶段共 {len(pairs)} 个，'
              f'其中 {sum(y["priced_mixed_peak"] > 0 for _, y in pairs)} 个观察到混合割参与根定价。'
              f'阶段求解时间合计为 lm {sum(x["elapsed_seconds"] for x, _ in pairs):.3f} 秒，'
              f'{third} {sum(y["elapsed_seconds"] for _, y in pairs):.3f} 秒。'
              '这里包括超时前已完成的阶段，不能替代完整轨迹比较。']
    if mismatches:
        lines.append('\n**需核查相同阶段的目标差异** ' + ', '.join(mismatches))
    for case in dict.fromkeys(r['case'] for r in runs):
        distances = [float(r['actual_distance']) for r in runs if r['case'] == case and r['status'] == 'Completed']
        if distances and max(distances) - min(distances) > 1e-5:
            lines.append(f'\n{case} 各组实际距离不同，请核对动态轨迹是否分化。')
    (out / 'summary.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--solver', type=Path, default=DEFAULT_SOLVER)
    parser.add_argument('--combined', action='store_true', help='Reproduce the historical design without a common initial policy: off, lm, lm plus mixed')
    parser.add_argument('--mixed-selection', choices=['compact'], help='Selection policy for the mixed_only arm')
    parser.add_argument('--mixed-updates', type=int, help='Positive per-round update limit for the mixed_only arm')
    budget = parser.add_mutually_exclusive_group()
    budget.add_argument('--seconds', type=int, default=600, help='Wall limit per trajectory per mode (default 600)')
    budget.add_argument('--batch-seconds', type=int, help='Total wall budget, divided equally over all runs')
    parser.add_argument('--dry-run', action='store_true', help='Check inputs and print plan without running the solver')
    parser.add_argument('--smoke', action='store_true', help='Only test the two tiny synthetic fixtures')
    args = parser.parse_args(argv)
    if args.mixed_updates is not None and args.mixed_updates < 1:
        parser.error('--mixed-updates must be a positive integer')
    overrides = {key: value for key, value in (('mixed_selection', args.mixed_selection),
                                              ('mixed_updates', args.mixed_updates)) if value is not None}
    if args.combined and overrides:
        parser.error('--combined cannot be used with --mixed-selection or --mixed-updates')
    start = time.perf_counter()
    cases = samples(args.smoke)
    exe = args.solver.resolve()
    modes = COMBINED_MODES if args.combined else MODES
    orders = tuple(itertools.permutations(modes)) if args.combined else ORDERS
    count = len(cases) * len(modes)
    seconds = time_limit(args.seconds, args.batch_seconds, count)
    if seconds < 1:
        parser.error('Allow at least one second per run plus batch overhead')
    deadline = start + args.batch_seconds if args.batch_seconds is not None else math.inf
    jobs = [(s, m, command(exe, s, m, seconds, args.combined, **overrides))
            for s, order in zip(cases, orders) for m in order]
    print('Historical combined design.' if args.combined else 'Initial LM for all arms. Dynamic off / lm / mixed_only.')
    if overrides:
        print('mixed_only', *(f'{key}={value}' for key, value in overrides.items()))
    print(f'{count} serial runs, {seconds}s each, up to {count * seconds / 60:g} min solving.')
    for s, order in zip(cases, orders):
        print(f'{s.path.stem:22} initial={s.initial:2} stages={s.events:3}   {" -> ".join(order)}')
    if args.dry_run:
        return 0
    if not exe.is_file():
        parser.error(f'Solver missing: {exe}')
    design = 'combined' if args.combined else 'only'
    tag = ('smoke-' if args.smoke else 'sample-') + design + '-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f')
    out = ROOT / 'build/mixed-r1c-bench' / tag
    out.mkdir(parents=True, exist_ok=False)
    print(f'Output: {out}', flush=True)
    digest = sha(exe)
    hashes = {s.path.name: sha(s.path) for s in cases}
    info = dict(smoke=args.smoke, design=design, solver_sha256=digest, inputs=hashes, batch_seconds=args.batch_seconds,
                seconds=seconds, commands=[cmd for _, _, cmd in jobs])
    (out / 'plan.json').write_text(json.dumps(info, indent=2, ensure_ascii=False), encoding='utf-8')
    runs, stages = [], []
    initial_id = None
    for i, (sample, mode, cmd) in enumerate(jobs, 1):
        if sha(exe) != digest or sha(sample.path) != hashes[sample.path.name]:
            raise RuntimeError('Solver or input changed during the batch. Previous results retained.')
        log = out / f'{sample.path.stem}-{mode}.log'
        if deadline - time.perf_counter() < seconds:
            print('Batch budget reached. Remaining runs have not been started.')
            break
        print(f'[{i:02}/{count}] {sample.path.stem} {mode} ...', flush=True)
        code, killed, elapsed = execute(cmd, log, seconds)
        row, records = read_run(log, sample, mode, seconds, code, killed, elapsed, args.combined, initial_id, **overrides)
        initial_id = initial_id or row['initial_options_id']
        runs.append(row)
        stages.extend(records)
        report(out, runs, stages, count, seconds, args.smoke, args.combined, **overrides)
        print(f"  {row['status']}  static_s={show_time(row['static_s'])}  dynamic_s={show_time(row['dynamic_s'])}"
              f"  solve_s={show_time(row['solve_s'])}  wall_s={row['wall_s']:.3f}"
              f"  dynamic_stages={row['completed_dynamic_stages']}/{sample.events-1}"
              f"  priced_mixed_stages={row['priced_mixed_stages']}", flush=True)
        if row['status'] == 'ConfigError':
            print(f'Check solver options and {log.with_suffix(".err")}. Stopping.')
            break
    if runs:
        print(f'Report: {out / "summary.md"}')
    return int(len(runs) != count or any(r['status'] not in ('Completed', 'Timeout') for r in runs))


if __name__ == '__main__':
    raise SystemExit(main())
