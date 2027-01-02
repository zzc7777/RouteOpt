"""Optional autonomous audit after a completed fixed-state comparison.

  python -B rollout25.py design
  python -B rollout25.py run gh --open-holdout
  python -B rollout25.py verify gh

Panels: gh, nds, layout, windows. Design prints code hashes only. Both run
and verify require an already finished fixed panel whose original external
lock pins sources(). Neither fetches a dataset nor changes the fixed report.
Only run can start a process. Each process starts at t0 with no snapshot and
advances its own decisions. The four original arms run twice in reverse order.

Output: build/hp25/rollouts/<panel>. STOP in build/hp25 or PAUSE in the
output directory pauses before the next day. Resume with the same command.
Lost/gained days and partial times cover all attempts. Comparative times
and distance use only parents completed by all four arms on both passes.
dyn_s = sum of actual positive-stage BP + copy, without score45 penalties.
total_s adds t0. outer_s includes process start, model loading and logging.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
from build25 import HERE, OUT, EXE, f, pr, guard
import flow25 as flow
import run25

req = pr.req
PANELS = ('gh', 'nds', 'layout', 'windows')


def sources():
    """Include in both external files maps before opening any holdout."""
    paths = (HERE/'rollout25.py', HERE/'flow25.py', HERE/'legacy25.py',
             HERE/'cmd25.py', HERE/'evidence25.py', HERE/'attribution25.py',
             pr.BENCH/'dvrp-history-v5/src/recheck21.py', Path(pr.run20.__file__))
    return {str(p):flow.digest(p) for p in paths}


def controls(plan):
    names = ['A', 'R0b4p4P', plan['rule'], plan['candidate']]
    req(plan['mode'] == 'external' and plan['passes'] == 2 and plan.get('count', 0) == 0
        and plan['limit'] == f.LIMIT == 45 and plan['args'] == pr.PARAMS
        and list(plan['arms']) == names and len(set(names)) == 4
        and names[3].startswith('N') and names[2] == 'R'+names[3][1:],
        'expected a census with the original four methods and two passes')
    req(all(plan['files'].get(k) == v for k, v in sources().items()),
        'autonomous audit was not pinned before the fixed test')
    arms = {a:run25.flags(a, trace=False, day=True) for a in names}
    for a in names:
        req(arms[a] == dict(plan['arms'][a], HP_DAY20='1'), 'day intervention changed')
    return arms


def fixed(panel):
    """Verify the original panel from its receipts. No test creation or fitting."""
    import holdout25 as gh
    import nds25 as nd
    primary = panel == 'gh'
    home = gh.HOME if primary else OUT/panel/'test'
    names = (['summary.json', 'days.csv', 'paired.csv'] if primary
             else ['report.json', 'coverage.csv', 'observations.csv', 'inputs.json'])
    req(home.resolve() == home and all((home/k).is_file() for k in names),
        'finish fixed-state evaluation before any autonomous audit')
    names.extend(['lock.json', 'lock.sha256', 'schedule.json'])
    fixed_files = {str(home/k):flow.digest(home/k) for k in names}
    # Check the rollout permission before opening any case.
    controls(f.read(home/'lock.json'))
    if primary:
        tag, plan = gh.verify_lock()
        trials = gh.Trials(tag, plan, True, None)
        days, states, refs = gh.capture(plan, trials)
        results = gh.replay(plan, trials, states, refs)
        report, mothers, groups = gh.report(plan, results, days)
        report['lock'] = tag
        for key, rows in [('paired', results), ('parents', mothers), ('coordinates', groups)]:
            f.publish(home/(key+'.csv'), f.table(rows), True)
        f.publish(home/'summary.json', f.encoded(report), True)
        rows = plan['cases']
    else:
        plan, tag = nd.frozen(home)
        req(nd.identify(plan['source']) == panel and plan['source']['split'] == 'test',
            'wrong fixed dataset')
        if panel == 'nds':
            data = nd.read_inputs('test')
            # Validate cached bytes only. Never invoke a fetch or materializer.
            tensors = nd.data.tensors('test')
            for i, c in enumerate(data['cases']):
                raw, spec = nd.convert(tensors, c['index'], 'test')
                path = home/'inputs'/(spec['parent']+'_r01.txt')
                req(c == dict(spec, case=f'd{i:02d}', file=str(path), known_layout=False)
                    and flow.digest(path) == f.digest(raw), 'different NDS conversion')
        elif panel == 'layout':
            # Reconstruct these cases only. Do not open unrelated Solomon files.
            import layout25 as layout
            cases = []
            for i in range(plan['source']['repeats']):
                for service in layout.SERVICES:
                    for family in layout.FAMILIES:
                        raw, spec = layout._case('test', family, service, i, len(cases))
                        path = home/'inputs'/(spec['parent']+'_r01.txt')
                        req(flow.digest(path) == f.digest(raw), 'different generated layout')
                        cases.append(dict(spec, file=str(path)))
            data = dict(design=plan['source'], cases=cases)
            f.publish(home/'inputs.json', f.encoded(data), True)
        else:
            import windows25 as generated
            data = generated.check_test(tag)
        old = gh.HOME
        try:
            nd.run(home, tag, plan, data, check=True)
        finally:
            gh.HOME = old
        rows = data['cases']
    arms = controls(plan)
    cases = {}
    for c in rows:
        key = c['parent']
        path = Path(c['file'])
        req(re.fullmatch('[a-zA-Z0-9_-]+', key) and key not in cases and key not in pr.SPLIT
            and flow.digest(path) == c['sha']
            and f.identity(path) == (c['static_id'], c['layout_id'], c['planned']),
            'unexpected parent or event file')
        _, points, times = f.instance(path)
        req(len(points) == 101 and len(times)-1 == sum(v[-1] > 0 for v in points.values()),
            'expected a hundred customers with individual arrivals')
        cases[key] = c
    req(cases and fixed_files[str(home/'lock.json')] == tag, 'no verified fixed study')
    return dict(schema=1, role='secondary autonomous days', panel=panel, fixed_lock=tag,
                fixed_files=fixed_files, hashes=plan['files'], args=plan['args'], limit=45,
                cases=cases, arms=arms, passes=2, schedule=flow.schedule(cases, list(arms), 2))


def check_files(spec, case=None):
    for path, sha in spec['hashes'].items():
        req(flow.digest(Path(path)) == sha, 'changed artifact '+path)
    if case is None:
        for path, sha in spec['fixed_files'].items():
            req(flow.digest(Path(path)) == sha, 'changed report '+path)
    for c in (spec['cases'].values() if case is None else [case]):
        req(flow.digest(Path(c['file'])) == c['sha'], 'changed event stream')


def audit(folder, case, arm, flags, receipt, rows):
    edits = run25.method_check(folder, flags, rows)
    day, states = run25.days.verify(folder, case, arm, flags, receipt['outer'], receipt['code'], rows)
    log = run25.days.audit20.parse(folder/'log.txt')
    ordered = defaultdict(list)
    for route in log['ROUTE']:
        if route['executed'] == 'true':
            ordered[int(route['stage'])].append([route['start'], route['customers']])
    events = []
    for i, ((key, z), e) in enumerate(zip(states, edits, strict=True)):
        sec = float(e['infer']) if e else 0.
        calls = int(e['net']) if e else 0
        req(0 <= sec <= float(z['bp'])+1.e-6 and calls >= 0
            and ((i and arm.startswith('N')) or calls == sec == 0)
            and (i or (not int(z['addH']) and (not e or not int(e['calls'])))),
            'unexpected intervention or inference clock')
        events.append(dict(state_signature=key, dispatch=f.digest(f.encoded(ordered[i])),
                           net_calls=calls, infer_s=sec, **z))
    req(day['positive_planned'] == case['planned'], 'event count')
    day.update(initial_status=rows[0]['status'], initial_ub=rows[0]['ub'],
               unreached=case['planned']-day['reached'],
               observed_distance=float(log['SUMMARY'][0]['actual_distance']),
               net_s=sum(z['infer_s'] for z in events), net_calls=sum(z['net_calls'] for z in events))
    return day, events


def paired(left, right):
    """Compare two autonomous paths at common event indices, not by elapsed time."""
    x, a = left
    y, b = right
    req(x['parent'] == y['parent'] and a[0]['state_signature'] == b[0]['state_signature'],
        'different initial problem')
    aligned, changed, dispatched, same_plan_diff_order = [], [], [], []
    for i, (u, v) in enumerate(zip(a, b)):
        req(int(u['stage']) == int(v['stage']) == i, 'skipped event')
        f.close(u['t'], v['t'])
        if u['state_signature'] == v['state_signature']:
            aligned.append(i)
        else:
            changed.append(i)
        if u['status'] == v['status'] == 'Optimal' and u['dispatch'] != v['dispatch']:
            dispatched.append(i)
            if f.routes(u) == f.routes(v):
                same_plan_diff_order.append(i)
    def first(values):
        return values[0] if values else ''
    same_initial_plan = ''
    if x['initial_status'] == y['initial_status'] == 'Optimal':
        same_initial_plan = int(f.routes(a[0]) == f.routes(b[0]))
    both = bool(x['complete'] and y['complete'])
    return dict(parent=x['parent'], left_pass=x['pass_id'], left=x['arm'],
                right_pass=y['pass_id'], right=y['arm'], left_t0=x['initial_status'],
                right_t0=y['initial_status'], same_t0_plan=same_initial_plan,
                left_t0_s=x['t0_s'], right_t0_s=y['t0_s'],
                left_reached=x['reached'], right_reached=y['reached'],
                left_status=x['status'], right_status=y['status'],
                same_positive_states=len(aligned)-1, different_states=len(changed),
                first_state_difference=first(changed), first_dispatch_difference=first(dispatched),
                dispatch_differences=len(dispatched), order_only_differences=len(same_plan_diff_order),
                unmatched_events=abs(len(a)-len(b)), both_complete=int(both),
                delta_dyn_s=y['dyn_s']-x['dyn_s'] if both else '',
                delta_distance=y['distance']-x['distance'] if both else '')


def summarize(spec, traces):
    days = [d for d, _ in traces.values()]
    arms = list(spec['arms'])
    pairs = []
    for k in spec['cases']:
        optimal = {}
        for p in (1, 2):
            for arm in arms:
                ref = traces[p, k, 'A']
                other = traces[p, k, arm]
                if arm != 'A':
                    pairs.append(paired(ref, other))
                if arm == arms[-1]:
                    pairs.append(paired(traces[p, k, arms[-2]], other))
                if p == 2:
                    pairs.append(paired(traces[1, k, arm], other))
                for z in other[1]:
                    if z['status'] == 'Optimal':
                        f.close(z['ub'], optimal.setdefault(z['state_signature'], z['ub']))
        for p in (1, 2):
            for arm in arms:
                for z in traces[p, k, arm][1]:
                    best = optimal.get(z['state_signature'])
                    if best is not None:
                        req(z['status'] != 'Infeasible' and
                            (float(z['ub']) < 0 or float(z['ub'])+f.EPS >= float(best)),
                            'conflicting incumbent on identical state')
    results = run25.days.summarize_days(days, spec)
    for name in arms:
        attempt = [d for d in days if d['arm'] == name]
        results[name]['observed_attempts'] = dict(
            total=len(attempt), statuses=dict(Counter(d['status'] for d in attempt)),
            t0_stops=sum(d['initial_status'] != 'Optimal' for d in attempt),
            reached=sum(d['reached'] for d in attempt), unreached=sum(d['unreached'] for d in attempt),
            completed=sum(d['complete'] for d in attempt),
            elapsed_dyn_s=sum(d['dyn_s'] for d in attempt), elapsed_outer_s=sum(d['outer_s'] for d in attempt))
    summary = dict(role=spec['role'], panel=spec['panel'], fixed_lock=spec['fixed_lock'],
                   scope='Means over two passes, summed only on all-arm complete parents. '
                         'Observed attempts include partial days and both repetitions without averaging.',
                   all_complete=len(results['A']['common']) == len(spec['cases']), arms=results)
    return days, pairs, summary


def execute(home, spec, verify, cap=None):
    check_files(spec)
    raw = f.encoded(spec)
    f.publish(home/'plan.json', raw, verify)
    tag = f.digest(raw)
    traces, events = {}, []
    launched = 0
    for p, k, order in spec['schedule']:
        case = spec['cases'][k]
        path = Path(case['file'])
        for rank, arm in enumerate(order):
            env = spec['arms'][arm]
            dest = home/f'p{p}'/k/arm
            req(dest.resolve() == dest and (p, k, arm) not in traces, 'bad day destination')
            new = not (dest/'receipt.json').is_file()
            if new:
                req(not verify, 'missing receipt')
                req(not dest.exists() or not any(dest.iterdir()), 'orphan job, inspect before resuming')
                if (home/'PAUSE').exists() or (cap is not None and launched >= cap):
                    raise f.Paused('Stopped before another day. No partial comparison.')
                pr.available()
                if (home/'PAUSE').exists():
                    raise f.Paused('Paused before another day.')
                check_files(spec, case)
                launched += 1
            folder, rows, receipt = pr.trial(dest, [p, k, arm], tag, path, env, 'day', verify)
            expected = {'log.txt', 'stages.csv'} | ({'edits25.csv'} if arm != 'A' else set())
            req(set(receipt['raw']) == expected and rows, 'unexpected day outputs')
            day, stages = audit(folder, case, arm, env, receipt, rows)
            if new:
                check_files(spec, case)
            day.update(pass_id=p, rank=rank, receipt_sha=flow.digest(dest/'receipt.json'))
            traces[p, k, arm] = day, stages
            events.extend(dict(parent=k, arm=arm, pass_id=p, rank=rank, **z) for z in stages)
            if new:
                print('Audited day', len(traces), 'of', len(spec['schedule'])*4, flush=True)
    check_files(spec)
    days, pairs, report = summarize(spec, traces)
    report['plan'] = tag
    for name, records in [('days', days), ('events', events), ('pairs', pairs)]:
        f.publish(home/(name+'.csv'), f.table(records), verify)
    f.publish(home/'summary.json', f.encoded(report), verify)
    print('Secondary autonomous audit. All complete:', report['all_complete'], home)
    for arm, z in report['arms'].items():
        print(arm, 'complete', z['complete'], '/', z['attempted'], 'common', len(z['common']),
              'dynamic s', z['dyn_s'], 'including t0 s', z['total_s'], 'distance', z['distance'])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('design', 'run', 'verify'))
    parser.add_argument('panel', nargs='?', choices=PANELS)
    parser.add_argument('--open-holdout', action='store_true')
    parser.add_argument('--max-jobs', type=int)
    a = parser.parse_args()
    if (a.action == 'run') != a.open_holdout:
        parser.error('--open-holdout is required for run only')
    if a.max_jobs is not None and (a.action != 'run' or a.max_jobs <= 0):
        parser.error('--max-jobs requires run and a positive number')
    if a.action == 'design':
        if a.panel:
            parser.error('design requires no panel')
        print(f.encoded(sources()).decode())
        return
    if not a.panel:
        parser.error('select one previously completed fixed panel')
    home = OUT/'rollouts'/a.panel
    req(home.resolve() == home and OUT.is_dir(), 'unexpected results folder')
    if a.action == 'verify':
        req((home/'summary.json').is_file(), 'no finalized autonomous study')
        guard()
        execute(home, fixed(a.panel), True)
        return
    guard()
    with f.exclusive(OUT):
        spec = fixed(a.panel)
        home.mkdir(parents=True, exist_ok=True)
        with f.exclusive(home):
            execute(home, spec, False, a.max_jobs)


if __name__ == '__main__':
    try:
        main()
    except f.Paused as e:
        print(e)
        sys.exit(2)
