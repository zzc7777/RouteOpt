"""Read-only attribution of archived cold 100-customer development days.

From the repository root, using only the Python standard library:
  python -B reference/benchmark-reference/dvrp-history-v8/stagecost25.py
  python -B reference/benchmark-reference/dvrp-history-v8/stagecost25.py --all
  python -B reference/benchmark-reference/dvrp-history-v8/stagecost25.py legacy800 --json

The exact denominator is all REACHED, positive-time cold stages. Score45
charges min(BP+copy,45) for a proof, 45 otherwise. An unproved stage gets
one separate bucket in each view, with its observed clocks shown separately.
The complete-day subset is descriptive and may be easier than the full set.
Neither panel is a head-to-head measurement or a test of an AI treatment.

Clock semantics in the frozen build:
  x/logic.hpp save/complete: root = first node's CG wall time. pack (save
  prior columns) is AFTER that CG and INSIDE BP. copy (stage handoff) is
  OUTSIDE BP. Logging, training and process startup are outside score45.
  root_cg_controller.cpp: first_exact = elapsed at start of the first EXACT
  pricing call in any phase. From there to CG return may also include LP,
  more heuristics, cuts etc. It is not the exact-pricing timer.
  bp_controller.cpp: lp, light_s, heavy_s, exact_s sum recorded iterations
  over all nodes. branch_s measures branch testing only. No clock isolates
  the entire child subtree. On multi-node stages we bound its cost by the
  child LP+pricing subtotal and all non-root BP time excluding pack. This
  upper bound also contains setup, root postprocessing and BP overhead.
  Individual pricing-level times per root/child are not recorded. The
  phase and work partitions overlap each other. Never add ACROSS views.
"""
import argparse
import collections
import csv
import hashlib
import json
import math
from pathlib import Path
import re

BASE = Path(__file__).resolve().parents[3] / 'build/hp25'
LOCATIONS = {
    'new18': 'cohorts/new18',
    'nds-valid': 'nds/valid/cold_recheck',
    'legacy200': 'cohorts/legacy200',
    'legacy800': 'cohorts/legacy800',
    'layout-valid': 'layout/valid/cold_recheck',
}
LIMIT = 45.
COLD = {'HP_ARM10': 'A', 'HP_METHOD': 'record'}
PHASE = ('stop', 'preX', 'fromX', 'noX', 'multiOutside', 'oneOutside', 'handoff')
WORK = ('stop', 'lp', 'heur', 'exact', 'handoff', 'other')
CLOCKS = ('seconds', 'bp', 'copy', 'pack', 'root', 'first_exact', 'root_lp', 'root_price',
          'lp', 'light_s', 'heavy_s', 'exact_s', 'branch_s')


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def read(path):
    return json.loads(path.read_bytes())


def sha(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def rows(path):
    with path.open(encoding='utf-8-sig', newline='') as file:
        return list(csv.DictReader(file))


def declared(name, home):
    """Only local validation manifests. No paths from external locks are followed."""
    synthetic = name.endswith('-valid')
    anchor = home / ('lock.json' if synthetic else 'capture.json')
    spec, fingerprint = read(anchor), sha(anchor)
    require(spec['record' if synthetic else 'environment'] == COLD, 'not a cold recording')
    if synthetic:
        source = home.parent / 'inputs.json'
        require(spec['inputs'] == sha(source) and spec['cases'] == read(source)['cases']
                and (home/'lock.sha256').read_text('ascii').strip() == fingerprint,
                'changed validation source')
        expected = ([f'nds100_valid_{j:05d}' for j in range(62, 1000, 125)] if name == 'nds-valid'
                    else [f'layout100_valid_{k}{s}_0' for s in (10, 30) for k in ('r', 'c', 'rc')])
        cases = spec['cases']
        require([c['parent'] for c in cases] == expected and
                all(c['split'] == 'valid' and c['case'] == f'd{i:02d}' for i, c in enumerate(cases)),
                'wrong synthetic validation parents')
    else:
        if name == 'new18':
            expected = {'r109', 'rc107', 'c107', 'r209', 'rc207', 'c207', 'r107', 'r207'}
            require(spec['rep'] == 18, 'wrong Solomon replicate')
        else:
            size = int(name.removeprefix('legacy'))
            expected = {f'hg_{v}_{size//100}_1' for v in ('c1', 'c2', 'r1', 'r2', 'rc1', 'rc2')}
            require(spec['size'] == size and spec['limit'] == LIMIT and spec['rep'] == 1,
                    'wrong legacy cohort')
        cases = list(spec['cases'].values())
        require({c['case'] for c in cases} == expected and len(cases) == len(expected)
                and all(c['parent'] == c['case'] for c in cases), 'wrong validation parents')
    return cases, fingerprint, 'record' if synthetic else 'source'


def verified(home, store, c, tag, day):
    key = c['case']
    receipt = home / store / key / 'receipt.json'
    rc = read(receipt)
    require(rc['hash'] == tag and rc['key'] == [('record/' if store == 'record' else '') + key, c['sha']]
            and re.fullmatch('[0-9a-f]{8}', rc['folder']), 'unmatched receipt '+key)
    folder = receipt.parent / rc['folder']
    require(folder.resolve() == folder and set(rc['raw']) == {'stages.csv', 'log.txt', 'states.dat'}
            and all(sha(folder/p) == rc['raw'][p] for p in ('stages.csv', 'log.txt')),
            'modified cold timing logs '+key)
    with (folder/'log.txt').open(encoding='utf-8', errors='replace') as file:
        meta = [line for line in file if line.startswith(('CONFIG ', 'INPUT ', 'SUMMARY '))]
    def fields(name):
        row, = (r for r in meta if r.startswith(name+' '))
        return dict(re.findall(r'\b(\w+)=(\S+)', row))
    stages = rows(folder/'stages.csv')
    planned, reached = int(day['planned']), int(day['reached'])
    require(int(fields('INPUT')['customers']) == 100 and float(fields('CONFIG')['stage_seconds']) == LIMIT,
            'wrong size or stage limit')
    require(c['parent'] == day['parent'] and planned == c['planned']
            and reached + int(day['not_reached']) == planned
            and int(fields('SUMMARY')['solve_calls']) == len(stages) == reached+1
            and stages[0]['status'] == day['initial'] and day['end'] == stages[-1]['status']
            and (day['complete'] == '1') == (day['end'] == 'Optimal')
            and (day['complete'] != '1' or reached == planned)
            and (rc['code'] == 0 or day['end'] != 'Optimal'), 'inconsistent day '+key)
    require(all(int(z['stage']) == j and z['method'] == 'record' and z['chosen'] == 'cold'
                and not any(int(z[p]) for p in ('addH', 'd6_on', 'touched'))
                and (not j or (float(z['t']) > 0 and int(z['fresh']) == 1))
                and (z['status'] == 'Optimal' or j == reached)
                for j, z in enumerate(stages)), 'non-cold stage or missing event '+key)
    return stages[1:]


def clocks(stage):
    a = {k: float(stage[k]) for k in CLOCKS}
    require(all(v >= 0 and math.isfinite(v) for v in a.values())
            and abs(a['bp'] + a['copy'] - a['seconds']) < 1e-7, 'invalid clock')
    return a


def breakdown(stage):
    a = clocks(stage)
    if stage['status'] != 'Optimal':
        return {'score': LIMIT, 'stop': LIMIT}
    t = a['seconds']
    require(t > 0, 'no time recorded')
    # If BP finishes just inside the deadline but BP+copy exceeds 45,
    # distribute the cap pro rata. Report the number of such cases.
    scale = min(t, LIMIT) / t
    root, first = a['root'], a['first_exact']
    require(0 <= first <= root and (first > 0) == (int(stage['root_exact']) > 0),
            'unknown first EXACT clock')
    multi = int(stage['nodes']) > 1
    outside = a['bp'] - root - a['pack']
    lp, heur, exact = a['lp'], a['light_s'] + a['heavy_s'], a['exact_s']
    child_lp = lp - a['root_lp']
    child_price = heur + exact - a['root_price']
    floor = child_lp + child_price
    other = a['bp'] - a['pack'] - lp - heur - exact
    require(min(child_lp, child_price, outside-floor, root-a['root_lp']-a['root_price'], other) >= -1e-6
            and (multi or abs(floor) <= 1e-6), 'inconsistent nested timing')
    v = dict(score=t, preX=first, fromX=root-first if first else 0, noX=0 if first else root,
             multiOutside=outside if multi else 0, oneOutside=0 if multi else outside,
             handoff=a['copy']+a['pack'], lp=lp, heur=heur, exact=exact, other=other,
             root=root, childLP=child_lp, childPrice=child_price, childMin=floor,
             rootExactMin=max(0., exact-child_price), rootExactMax=min(exact, a['root_price']),
             childExactMin=max(0., exact-a['root_price']), childExactMax=min(exact, child_price),
             multiScore=t if multi else 0)
    for k in ('root_lp', 'root_price', 'light_s', 'heavy_s', 'copy', 'pack', 'branch_s'):
        v[k] = a[k]
    return {k: x*scale for k, x in v.items()}


def group(items, target):
    events = [s for d, zs in items for s in zs]
    measures = [breakdown(s) for s in events]
    keys = set(PHASE + WORK + ('score', 'childMin', 'root')).union(*(v.keys() for v in measures))
    seconds = collections.Counter({k: math.fsum(v.get(k, 0.) for v in measures) for k in sorted(keys)})
    total = seconds['score']
    for lens in (PHASE, WORK):
        require(abs(total-math.fsum(seconds[k] for k in lens)) < 1e-6, 'overlapping attribution')
    aimed = target * total
    # Each row is a separate thought experiment with other costs held fixed.
    needed = {k: aimed/seconds[k] if seconds[k] > 0 else None
              for k in ('preX', 'root', 'heur', 'lp', 'exact', 'multiOutside')}
    return dict(days=len(items), complete=sum(d['complete'] == '1' for d, _ in items),
                initial_stops=sum(d['initial'] != 'Optimal' for d, _ in items),
                planned=sum(int(d['planned']) for d, _ in items), reached=len(events),
                unproved=sum(s['status'] != 'Optimal' for s in events),
                capped_proofs=sum(s['status'] == 'Optimal' and float(s['seconds']) > LIMIT for s in events),
                proved_multi=sum(s['status'] == 'Optimal' and int(s['nodes']) > 1 for s in events),
                proved_no_exact=sum(s['status'] == 'Optimal' and not int(s['root_exact']) for s in events),
                seconds=dict(seconds),
                shares={k: v/total for k, v in seconds.items()} if total else {},
                target_seconds=aimed, required_fraction=needed,
                still_needed_if_free_heur=max(0., aimed-seconds['heur']),
                still_needed_if_free_root=max(0., aimed-seconds['root']))

def panel(name, target):
    home = BASE / LOCATIONS[name]
    require(home.resolve() == home, 'redirected panel '+name)
    if not (home/'days.csv').is_file():
        return {'skipped': 'no final days.csv'}
    cases, tag, store = declared(name, home)
    days = rows(home/'days.csv')
    require([c['case'] for c in cases] == [d['case'] for d in days], 'incomplete day index')
    samples = [(d, verified(home, store, c, tag, d)) for c, d in zip(cases, days, strict=True)]
    stops = [dict(case=d['case'], stage=int(z['stage']), status=z['status'],
                  nodes=int(z['nodes']), observed=clocks(z))
             for d, records in samples for z in records if z['status'] != 'Optimal']
    parents = {d['case']: dict(parent=d['parent'], **group([(d, records)], target))
               for d, records in samples}
    all_days = group(samples, target)
    if all_days['reached']:
        two = sorted(parents, key=lambda k: -parents[k]['seconds']['score'])[:2]
        all_days['largest_two'] = two
        all_days['largest_two_share'] = sum(parents[k]['seconds']['score'] for k in two) / all_days['seconds']['score']
    return dict(capture_sha256=tag, parents=parents, reached=all_days, stops=stops,
                complete_only=group([p for p in samples if p[0]['complete'] == '1'], target))


def display(name, info, target, summary):
    if 'skipped' in info:
        print(name, info['skipped'], '(skipped)')
        return
    print('\n', name, info['capture_sha256'], sep=' ')
    print('case reached/planned unproved initialStops provedMulti score45 |',
          *PHASE, '| lp heur exact other | childMin | parent')
    for key, result in [*(() if summary else info['parents'].items()),
                        ('ALL', info['reached']), ('COMPLETE', info['complete_only'])]:
        counts = f"{result['reached']}/{result['planned']}"
        shares = result['shares']
        def percent(k):
            return f'{shares.get(k, 0):.2%}' if shares else '-'
        print(key, counts, result['unproved'], result['initial_stops'], result['proved_multi'],
              f"{result['seconds']['score']:.4f}", '|', *(percent(k) for k in PHASE),
              '|', *(percent(k) for k in ('lp', 'heur', 'exact', 'other')), '|',
              percent('childMin'), '|', result.get('parent', ''))
    r = info['reached']
    if not r['reached']:
        return
    print('ALL', r['complete'], 'of', r['days'], 'days complete. Capped proofs', r['capped_proofs'],
          'proved roots without EXACT', r['proved_no_exact'])
    print('Largest two parent share', *r['largest_two'], f"{r['largest_two_share']:.2%}")
    print('ALL components in seconds, each clock in its own context')
    if 'rootExactMin' in r['shares']:
        print(f"Root EXACT share bounded by {r['shares']['rootExactMin']:.2%} to {r['shares']['rootExactMax']:.2%}.",
              f"Root LP {r['shares']['root_lp']:.2%}, child LP {r['shares']['childLP']:.2%},",
              f"child pricing {r['shares']['childPrice']:.2%}.")
    print(' '.join(f"{k}={v:.4f}" for k, v in r['seconds'].items()))
    print(f"Target {target:.1%} requires {r['target_seconds']:.3f}s saved.",
          'Required cut if a single clock alone changed (>100% impossible)')
    print(' '.join(k+'='+(f'{v:.2%}' if v is not None else 'NA') for k, v in r['required_fraction'].items()))
    print(f"Still needed even if all proved heuristics were free {r['still_needed_if_free_heur']:.3f}s.",
          f"Separate scenario with free proved root CG {r['still_needed_if_free_root']:.3f}s.")
    for z in info['stops']:
        a = z['observed']
        print('Stop, observed only', z['case'], z['stage'], z['status'], z['nodes'], 'nodes',
              f"wall={a['seconds']:.3f} root={a['root']:.3f} lp={a['lp']:.3f}",
              f"heur={a['light_s']+a['heavy_s']:.3f} exact={a['exact_s']:.3f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('panels', nargs='*', metavar='PANEL',
                        help='one or more of '+', '.join(LOCATIONS)+' (default new18 nds-valid)')
    parser.add_argument('--all', action='store_true', help='scan only the five listed validation panels')
    parser.add_argument('--summary', action='store_true', help='omit parent lines in text output')
    parser.add_argument('--target', type=float, default=.2, help='fraction of score45 to save, default 0.20')
    parser.add_argument('--json', action='store_true', help='print all figures as JSON on stdout')
    a = parser.parse_args()
    if not 0 < a.target < 1 or (a.panels and a.all) or not set(a.panels) <= set(LOCATIONS):
        parser.error('require 0 < target < 1 and either listed validation panels or --all')
    selected = list(LOCATIONS) if a.all else a.panels or ['new18', 'nds-valid']
    reports = {name: panel(name, a.target) for name in selected}
    if a.json:
        print(json.dumps(dict(score_limit=LIMIT, target=a.target, phase=PHASE, work=WORK, panels=reports),
                         indent=2, allow_nan=False))
    else:
        print('Positive reached stages only. No t0 or unreached seconds. COMPLETE is the complete-day subset.')
        print('Phase and work views overlap. Both include stop and handoff ONCE. Denominator = score45.')
        print('preX / fromX separate root CG at first EXACT start. noX = root CG without EXACT.')
        print('Child subtree lies between childMin (child LP+pricing) and multiOutside (non-root BP).')
        print('Handoff = pack inside BP + copy outside BP. Use --help for full definitions.')
        for name, info in reports.items():
            display(name, info, a.target, a.summary)


if __name__ == '__main__':
    main()
