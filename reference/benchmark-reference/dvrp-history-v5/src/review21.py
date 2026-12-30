"""Recompute case-level day contrasts from checked CSVs. No solver or training dependencies."""
from pathlib import Path
from statistics import mean, median
from collections import defaultdict, Counter
import argparse
import csv
import json
import math

METHODS = ('A', 'FH', 'FU', 'FG')
CLOCKS = {'dynamic':'dyn_s', 'initial':'t0_s', 'wall':'outer_s', 'distance':'distance'}
VIEWS = {'first':(1,), 'second':(2,), 'paired':(1, 2)}

def require(ok, why):
    if not ok:
        raise ValueError(why)

def gain(reference, current):
    return 100 * (reference - current) / reference if reference else None

def tally(entries, reps, planned):
    """Use the same four-way intersection for every clock and every method."""
    block = defaultdict(dict)
    for row in entries:
        parent, rep, arm = row['parent'], int(row['repeat']), row['arm']
        require(arm in METHODS and rep in (1, 2), 'unknown trial')
        if rep not in reps:
            continue
        require((rep, arm) not in block[parent], 'duplicate day')
        block[parent][rep, arm] = row
    tried = {k:v for k,v in block.items() if len(v) == len(METHODS) * len(reps)}
    eligible = {k:v for k,v in tried.items() if all(int(x['complete']) for x in v.values())}
    require(len(block) <= planned, 'too many parents')
    def status(rs, m):
        stops = [z for (j,a),z in rs.items() if a == m and not int(z['complete'])]
        if any(int(z['reached']) == 0 for z in stops):
            return 'initial_stop'
        return 'dynamic_stop' if stops else 'complete'
    def avg(k, m, col):
        return mean(float(eligible[k][j, m][col]) for j in reps)
    def series(m, col):
        return [avg(k, m, col) for k in sorted(eligible)]
    total = {m:{q:sum(series(m, col)) for q,col in CLOCKS.items()} for m in METHODS}
    coverage = {m:Counter(status(rs, m) for rs in tried.values()) for m in METHODS}
    details = []
    for k in sorted(tried):
        item = dict(parent=k, common=int(k in eligible))
        for m in METHODS:
            item[m+'_status'] = status(tried[k], m)
            for name,col in CLOCKS.items():
                item[m+'_'+name] = avg(k, m, col) if k in eligible else None
        for m in ('A', 'FH', 'FG'):
            item['FU_vs_'+m+'_pct'] = gain(item[m+'_dynamic'], item['FU_dynamic'])
        details.append(item)
    a, h, u, g = (total[m]['dynamic'] for m in METHODS)
    common = [z for z in details if z['common']]
    impacts = [gain(a-z['A_dynamic'], u-z['FU_dynamic']) for z in common] if len(common) > 1 else []
    result = dict(planned=planned, tried=len(tried), incomplete_groups=len(block)-len(tried), common=len(eligible))
    for m in METHODS:
        for name in ('complete', 'initial_stop', 'dynamic_stop'):
            result[m+'_'+name] = coverage[m][name]
        for name in CLOCKS:
            result[m+'_'+name] = total[m][name] if eligible else None
    for m in ('A','FH','FG'):
        result['FU_vs_'+m+'_pct'] = gain(total[m]['dynamic'], u)
        result['FU_wins_vs_'+m] = sum(z['FU_dynamic'] < z[m+'_dynamic'] for z in common)
    result.update(FU_wall_vs_A_pct=gain(total['A']['wall'], total['FU']['wall']),
            FU_median_wall_s=median(series('FU','outer_s')) if common else None,
            FU_vs_A_ge20=sum(z['FU_vs_A_pct'] >= 20 for z in common),
            FH_vs_A_pct=gain(a,h), FG_vs_A_pct=gain(a,g),
            increment_share_pct=100*(h-u)/(a-u) if a > u else None,
            omit_one_min_pct=min(impacts, default=None), omit_one_max_pct=max(impacts, default=None))
    return details, result

def review(folder):
    summary = json.loads((folder/'summary.json').read_text(encoding='utf-8-sig'))
    require(summary['protocol']==21 and not summary['errors'], 'verify exceptions before aggregating')
    with (folder/'days.csv').open(encoding='utf-8-sig', newline='') as stream:
        rows = list(csv.DictReader(stream))
    require(len(rows)==summary['trajectories'], 'stale day table')
    require({r['panel'] for r in rows}==set(summary['panels']), 'unknown panel')
    totals, pairs = [], []
    for panel, unit in summary['panels'].items():
        z = [r for r in rows if r['panel']==panel]
        require(len(z)==unit['attempts'], 'unexpected trial count')
        for name, reps in VIEWS.items():
            if name not in unit:
                continue
            ref = unit[name]
            cases, s = tally(z, reps, unit['planned'])
            require([r['parent'] for r in cases if r['common']]==ref['common'], 'different sample')
            require(s['tried']==ref['paired'], 'inconsistent attempts')
            for m in METHODS:
                require(s[m+'_complete']==ref['completion'][m], 'inconsistent coverage')
                for key in CLOCKS:
                    require(math.isclose(s[m+'_'+key] or 0, ref['seconds'][m][key],abs_tol=1e-7), 'clock mismatch')
            totals.append(dict(panel=panel, view=name, **s))
            pairs.extend(dict(panel=panel, view=name, **r) for r in cases)
    return totals, pairs

def write(path, data):
    if not data:
        return
    with path.open('w',encoding='utf-8-sig', newline='') as handle:
        csv_out = csv.DictWriter(handle, fieldnames=list(data[0]))
        csv_out.writeheader()
        csv_out.writerows(data)

if __name__=='__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('checked',type=Path,help='directory containing verified days.csv and summary.json')
    args = p.parse_args()
    totals, pairs = review(args.checked)
    write(args.checked/'coverage.csv', totals)
    write(args.checked/'paired_days.csv', pairs)
    print('Verified panels and views', len(totals), 'case rows', len(pairs))
