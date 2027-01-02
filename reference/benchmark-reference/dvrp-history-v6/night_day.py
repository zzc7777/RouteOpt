"""Verified chronological runs for the isolated overnight development panel."""
from collections import defaultdict
import json
import math
from pathlib import Path
import sys
import time

import followup09 as job
import day

pr, f, check = job.pr, job.f, job.check
STOP = 'NumericalUnresolved'
MESSAGE = 'complete pricing, but numerical bound does not certify termination'
CLOCK = 'day wrapper incl. numerical exit'
EXITS = {0: {'Optimal'}, 3: {'Infeasible'}, 4: {'TimeLimit'},
         5: {'ResourceLimit', 'NodeLimit', 'IterationLimit'}, 1: {STOP}}


def _numerical_log(folder, rows, outer):
    """A nonzero process exit alone is never evidence of a numerical stop."""
    data = day.audit20.parse(folder/'log.txt')
    end, = data['SUMMARY']
    config, = data['CONFIG']
    run, = data['RUN']
    wall, = data['WALL']
    last = len(rows)-1
    check(config['solver'] == '"CPLEX"' and config['profile'] == '"aligned"' and
          run['search_cutoff'] == 'NA' and float(run['stage_seconds']) == 45, 'day profile')
    check(last >= 0 and rows[-1]['status'] == STOP and
          end['complete'] == 'false' and end['status'] == 'StoppedError' and end['bp_status'] == STOP and
          int(end['stage']) == last and int(end['solve_calls']) == len(rows) ==
          len(data['STAGE']) == len(data['SOLVE']) and len(data['ADVANCE']) == last,
          'inconsistent numerical terminal record')
    check(0 <= sum(float(z['seconds']) for z in rows) <= float(end['seconds'])+1e-4
          <= float(wall['seconds'])+2e-4 <= outer+.005, 'numerical day clock')
    lines = (folder/'log.txt').read_text(encoding='utf-8').splitlines()
    tail = [line for line in lines if line.startswith(f'SOLVE stage={last} ')]
    summary = [line for line in lines if line.startswith('SUMMARY ')]
    check(len(tail) == 1 and tail[0].endswith(f' message="{MESSAGE}"') and
          len(summary) == 1 and summary[0].endswith(f' message="BP {STOP}: {MESSAGE}"'),
          'unknown numerical failure')
    for i, (row, stage, solve) in enumerate(zip(rows, data['STAGE'], data['SOLVE'], strict=True)):
        check(int(row['stage']) == i == int(stage['id']) == int(solve['stage']) and
              solve['status'] == row['status'] == ('Optimal' if i < last else STOP) and
              solve['executed'] == ('true' if i < last else 'false'), 'bad day prefix or terminal')
    for i, advance in enumerate(data['ADVANCE']):
        check(int(advance['stage']) == i and advance['operation'] == 'event', 'bad advance')
    for route in data['ROUTE']:
        i = int(route['stage'])
        check(0 <= i <= last and route['executed'] == ('true' if i < last else 'false'),
              'route executed after stop')
    return data


def _trial(place, key, sig, case, flags, kind, verify):
    check(place.resolve() == place and key[:2] == [case['replicate'], case['parent']],
          'wrong trajectory or redirected output')
    src = Path(case['file'])
    receipt = place/'receipt.json'
    fresh = not verify and not receipt.exists()
    before = set(place.iterdir()) if fresh and place.exists() else set()
    started = time.perf_counter()
    try:
        folder, rows, info = pr.trial(place, key, sig, src, flags, kind, verify)
    except ValueError as exc:
        elapsed = time.perf_counter()-started
        if not fresh or receipt.exists() or exc.args != (([str(pr.EXE), str(src), *pr.PARAMS], 1),):
            raise
        folder, = set(place.iterdir()) - before
        check(folder.is_dir() and folder.resolve() == folder, 'redirected day attempt')
        rows = f.rows(folder/'stages.csv')
        _numerical_log(folder, rows, elapsed)
        pr.actions(folder, flags, rows)
        raw = {p.name: f.sha(p) for p in folder.iterdir() if p.is_file()}
        f.publish(receipt, f.encoded(dict(folder=folder.name, key=key, hash=sig, raw=raw,
                                         code=1, outer=elapsed, clock=CLOCK)))
        folder, rows, info = pr.trial(place, key, sig, src, flags, kind, True)
    check(rows and rows[-1]['status'] in EXITS.get(info['code'], set()), 'day exit/status mismatch')
    if info['code'] == 1:
        check(info.get('clock') == CLOCK, 'unidentified numerical exit')
        log = _numerical_log(folder, rows, info['outer'])
    else:
        log = None
    return folder, rows, info, log


def _prefix(case, arm, flags, rows, outer, log):
    """Audit an uncompleted prefix only. No fabricated successful final event."""
    cap, points, times = f.instance(Path(case['file']))
    depot = (*points[0][:2], points[0][4])
    check(len(rows) <= len(times) and len(times)-1 == case['planned'], 'invalid coverage')
    origins, routes = defaultdict(dict), defaultdict(list)
    for row in log['START']:
        i, k = int(row['stage']), int(row['key'])
        check(0 <= i < len(rows) and k not in origins[i], 'duplicate start')
        origins[i][k] = row
    for row in log['ROUTE']:
        if row['executed'] == 'true':
            routes[int(row['stage'])].append((int(row['start']), tuple(json.loads(row['customers']))))
    events, plans, seen = [], {}, set()
    total = 0.
    cold = flags['HP_METHOD'] == 'cold'
    for i, z in enumerate(rows):
        t, stage = times[i], log['STAGE'][i]
        f.close(stage['time'], t)
        starts, loc, prefixes, locked = {0: (*depot[:2], t, cap)}, {0: 0}, {}, set()
        fixed = 0.
        for k, path in plans.items():
            for length, (j, arrival, finish, left) in enumerate(path, 1):
                if not j:
                    fixed += max(0., arrival-t)
                    break
                locked.add(j)
                same = abs(finish-t) <= 8*sys.float_info.epsilon*max(finish, t, 1.)
                if finish < t and not same:
                    continue
                prefixes[k], loc[k] = length, j
                starts[k] = (*points[j][:2], t if same else finish, left)
                fixed += max(0., arrival-t)
                break
        cust = {j:v[:6] for j,v in points.items() if j and v[-1] <= t and j not in locked}
        check(sorted(cust) == sorted(json.loads(stage['customers'])) and
              int(stage['external_starts']) == len(starts)-1 and starts.keys() == origins[i].keys()
              and int(z['fresh']) == (len(cust.keys()-seen) if i else 0)
              and z['chosen'] == (flags['HP_METHOD'] if i else 'cold'), 'bad disclosed state')
        f.close(stage['fixed_cost'], fixed)
        for k, start in starts.items():
            check(int(origins[i][k]['customer']) == loc[k], 'changed vehicle commitment')
            for field, value in zip(('x', 'y', 'time', 'remaining_capacity'), start):
                f.close(origins[i][k][field], value)
        if i:
            prev = rows[i-1]
            f.close(z['prior_t20'], prev['t'])
            check(z['prior_n20'] == prev['n'] and z['oldpool'] == prev['newpool'] and
                  int(z['prior_routes20']) == (0 if cold else len(f.routes(prev))), 'bad day handoff')
        f.inspect(z, (i, t, fixed, cust, starts, depot), flags['HP_METHOD'], {})
        signature = f.digest(f.encoded([i, sorted(cust), [(k, loc[k], *[round(x, 7) for x in starts[k]])
                                                        for k in sorted(starts)]]))
        events.append((signature, z))
        seen = set(cust)
        if z['status'] == 'Optimal':
            check(sorted(routes[i]) == f.routes(z), 'unverified dispatch')
            for k, seq in routes[i]:
                path = f.visit(starts[k], seq, cust, depot)[1]
                if k:
                    plans[k] = plans[k][:prefixes[k]] + path
                else:
                    plans[len(plans)+1] = path
            advance = log['ADVANCE'][i]
            f.close(advance['from'], t)
            f.close(advance['to'], times[i+1])
            total += float(advance['distance'])
            f.close(total, advance['cumulative'])
    end, = log['SUMMARY']
    f.close(total, end['actual_distance'])
    pos = rows[1:]
    def summed(field):
        return math.fsum(float(z[field]) for z in pos)
    t0 = float(rows[0]['seconds'])
    dyn = summed('seconds')
    result = dict(parent=case['parent'], arm=arm, initial_n=int(rows[0]['n']), positive_planned=len(times)-1,
                  reached=len(pos), positive_optimal=max(0,len(pos)-1), status=STOP, complete=0,
                  served=int(end['served']), distance='', vehicles='', t0_s=t0, dyn_s=dyn, total_s=t0+dyn,
                  sim_s=float(end['seconds']), outer_s=outer, largest_positive_s=max(
                  (float(z['seconds']) for z in pos), default=0.),
                  largest_at=max(range(1,len(rows)),key=lambda i:float(rows[i]['seconds']),default=''),
                  max_n=max(int(z['n']) for z in rows), nodes=int(summed('nodes')), cg_iterations=int(summed('it')),
                  lp_s=summed('lp'), heuristic_s=summed('light_s')+summed('heavy_s'), exact_s=summed('exact_s'),
                  exact_calls=int(summed('exact')), history_cols=int(summed('addH')+summed('addD')),
                  old_pools=sum(int(z['oldpool']) > 0 for z in pos), net_calls=int(summed('inference_count')),
                  graphs=int(summed('graph_count')), net_s=summed('network20'), parsed_terminal_message=0)
    return result, events


def day_run(place, key, sig, case, flags, verify):
    check(flags.get('HP_DAY20') == '1', 'continuous mode required')
    folder, rows, info, log = _trial(place, key, sig, case, flags, 'day', verify)
    if log is None:
        result, events = day.verify(folder, case, key[2], flags, info['outer'], info['code'], rows)
    else:
        result, events = _prefix(case, key[2], flags, rows, info['outer'], log)
    result.update(rep=key[0], audit='day.verify' if log is None else 'numerical-prefix')
    return result, events


def capture_run(place, key, sig, case, flags, verify):
    check(key[2] == 'record' and flags == dict(f.CONTROL, HP_METHOD='record'), 'cold recording required')
    folder, rows, info, log = _trial(place, key, sig, case, flags, 'record', verify)
    check('states.dat' in info['raw'], 'missing signed capture')
    result, blocks, baseline = f.recorded(case, folder)
    check(len(blocks) == len(rows)-1 and all(n == 1 for _, _, n in blocks), 'unexpected recorded requests')
    result.update(rep=key[0])
    return result, blocks, baseline
