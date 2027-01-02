"""Read-only sensitivity of development replay, no solver or training imports.

python -B sensitivity25.py
python -B sensitivity25.py --projection --ai N0b4p4TV_miss1 cross36 cross37 cross38
python -B sensitivity25.py --ai N0b2p4TMR_support1 select13 windows:firstwindows select200+select800
python -B sensitivity25.py --ai N0b2p4TMR_miss1 wide200 wide800

Use bare run names under build/hp25/runs, or windows:NAME and nds:NAME
under build/hp25/<dataset>/valid/runs. '+' joins disjoint shards of one batch.
Only fixed dynamic states in the recorded schedule count, never stage zero.
Average repeated passes per input before summing. Score is min(BP + copy, 45)
on proof and 45 otherwise. Savings use ratios of sums, not mean percentages.
Length = mean number of distinct still-live customers per old pool column
(including empty projections, zero for an empty pool). Exploratory strata only.
"""
import argparse
import csv
import hashlib
import json
import math
import re
from collections import defaultdict, namedtuple
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parents[3] / 'build/hp25'
DEFAULT = ['select13', 'plan14', 'windows:firstwindows', 'pilothalf200+pilothalf800']
State = namedtuple('State', 'sha parent n length times failed')


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def name(s):
    require(re.fullmatch(r'[A-Za-z0-9_-]+', s), f'invalid local name {s!r}')
    return s


def read(path):
    return json.loads(path.read_text('utf-8-sig'))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def projection(path, sha, stage, n):
    require(path.resolve() == path, 'redirected state file')
    raw = path.read_bytes()
    require(digest(raw) == sha, f'input changed {path}')
    lines = raw.splitlines()
    header = lines[0].split()
    m, p, k = map(int, header[7:10])
    require(int(header[0]) == stage > 0 and int(header[6]) == n and header[-1] == b'-1', path)
    live = {r.split()[0] for r in lines[1:n+1]}
    start = 2+n+m+p
    pool = lines[start:start+k]
    require(len(pool) == k and len(live) == n, path)
    return sum(len(live.intersection(r.split()[4:])) for r in pool) / max(k, 1)


def load(label, ai, rule, include_projection=False):
    family, sep, run = label.rpartition(':')
    require(not sep or family in ('windows', 'nds', 'layout'), label)
    base = ROOT/family/'valid' if sep else ROOT
    folder = base/'runs'/name(run)
    require(folder.resolve() == folder and base.resolve() == base, 'redirected paths')
    if sep:
        require(digest((folder/'lock.json').read_bytes()) == (folder/'lock.sha256').read_text().strip(),
                'changed validation lock')
        plan = read(folder/'lock.json')
        require(plan['mode'] == 'development' and plan['source']['split'] == 'valid'
                and plan['limit'] == 45, 'expected a validation run')
        schedule = read(folder/'schedule.json')
        inputs, file, rep, score = base/'cold_recheck/states', 'observations.csv', 'rep', 'score45'
        hashes = plan['files']
        with (folder/'coverage.csv').open(encoding='utf-8-sig', newline='') as src:
            cov = list(csv.DictReader(src))
        sampled, declared = (sum(int(d[k]) for d in cov) for k in ('sampled', 'declared'))
        print(f'{label}  reached sample={sampled}/{declared} scheduled states')
    else:
        plan = read(folder/'plan.json')
        require(plan['kind'] in ('fixed', 'diagnostic', 'validation') and
                all(z['split'] == 'val' for z in plan['states'].values()), 'validation only')
        require((folder/'summary.json').is_file(), 'incomplete batch')
        schedule = plan['schedule']
        inputs, file, rep, score = ROOT/'inputs', 'trials.csv', 'pass_id', 'score'
        hashes = plan['hashes']
    arms, passes = plan['arms'], int(plan['passes'])
    require(arms.get('A', {}).get('HP_METHOD') == 'cold' and
            arms.get(ai, {}).get('HP_EDIT25') == 'net', f'{label} lacks A or {ai}')
    # Legacy rule suffixes name a model but the hand rule loads no model.
    target = {k: v for k, v in arms[ai].items() if k not in ('HP_MODEL25', 'HP_EVENT25')}
    target['HP_EDIT25'] = 'rule'
    options = [m for m, flags in arms.items() if flags == target and (not rule or m == rule)]
    require(len(options) == 1, f'{label} needs one matching rule, found {options}')
    control, = options
    methods = ('A', control, ai)
    if include_projection:
        require(arms.get('R0b4p4P', {}).get('HP_INHERIT25') == '1', 'missing projection benchmark')
        methods += ('R0b4p4P',)
    exe, = [v for k, v in hashes.items() if Path(k).name == 'dvrp_solve.exe']
    weights = hashes[arms[ai]['HP_MODEL25']]
    print(f'{folder}  passes={passes}  R={control}  exe={exe[:12]}  model={weights[:12]}')
    expected = {(int(p), key) for p, keys, _ in schedule for key in keys}
    require(len(expected) == sum(len(keys) for _, keys, _ in schedule), 'duplicate schedule')
    blocks = {k for _, k in expected}
    require(blocks and len(expected) == len(blocks)*passes and
            (len(blocks) == sampled if sep else blocks == set(plan['states'])), 'incomplete schedule')
    runs = defaultdict(dict)
    with (folder/file).open(encoding='utf-8-sig', newline='') as src:
        for row in csv.DictReader(src):
            method = row['arm']
            if method not in methods:
                continue
            slot = (int(row[rep]), row['block'])
            require(slot in expected and method not in runs[slot], f'unpaired or duplicated {slot}')
            ok = row['status'] == 'Optimal'
            bp, copy = float(row['bp']), float(row['copy'])
            elapsed = float(row[score])
            require(min(bp, copy) >= 0 and math.isfinite(bp+copy) and
                    abs(elapsed - (min(bp+copy, 45) if ok else 45)) < 1e-7, 'invalid score45')
            runs[slot][method] = (row['input_sha'], row['parent'], int(row['stage']),
                                  int(row['n']), elapsed, int(not ok))
    out = []
    for key in sorted(blocks):
        pairs = [runs[p, key] for p in range(1, passes+1)]
        require(all(set(v) == set(methods) for v in pairs), f'incomplete {label}/{key}')
        sha, parent, stage, n = pairs[0]['A'][:4]
        require(all(x[:4] == (sha, parent, stage, n) for v in pairs for x in v.values()), key)
        if not sep:
            ref = plan['states'][key]
            require((sha, parent, stage) == (ref['sha'], ref['parent'], ref['stage']), key)
        length = projection(inputs/(name(key)+'.dat'), sha, stage, n)
        times = [math.fsum(v[m][4] for v in pairs)/passes for m in methods]
        failed = [sum(v[m][5] for v in pairs) for m in methods]
        out.append(State(sha, parent, n, length, times, failed))
    return out, (exe, weights)


def sums(rows):
    return [math.fsum(col) for col in zip(*(v.times for v in rows))]


def pct(ref, value):
    return 100*(1-value/ref) if ref else math.nan


def report(label, data, parents=False, brief=False):
    if not data:
        return
    a, r, net, *projection_times = sums(data)
    groups = defaultdict(list)
    for v in data:
        groups[v.parent].append(v)
    totals = list(map(sums, groups.values()))
    failed = '/'.join(str(sum(x)) for x in zip(*(v.failed for v in data)))
    print(f'{label}  states={len(data)} parents={len(totals)} A/R/AI={a:.4f}/{r:.4f}/{net:.4f}s'
          f'  R_vs_A={pct(a,r):.2f}% AI_vs_A={pct(a,net):.2f}% AI_vs_R={pct(r,net):.2f}%'
          f'  unproved_trials={failed}')
    if projection_times:
        p, = projection_times
        share = 100*(min(a,p,r)-net)/(a-net) if net < a else math.nan
        peak = max(data, key=lambda t:t.times[0])
        print(f'  P={p:.4f}s  P_vs_A={pct(a,p):.2f}% AI_vs_P={pct(p,net):.2f}%'
              f'  incremental_vs_fastest_fixed={share:.2f}%'
              f'  AI_vs_A_without_slowest={pct(a-peak.times[0],net-peak.times[2]):.2f}%')
    if brief:
        return
    for i, ref in enumerate(('A', 'R')):
        gains = [pct(t[i], t[2]) for t in totals]
        loo = [pct((a,r)[i]-t[i], net-t[2]) for t in totals] if len(totals)>1 else []
        spread = f'{min(loo):.2f}..{max(loo):.2f}%' if loo else 'n/a'
        print(f'  AI vs {ref}  faster parents={sum(x>0 for x in gains)}/{len(gains)}'
              f'  median={median(gains):.2f}%  leave-one-parent-out={spread}')
    if parents:
        for p in sorted(groups):
            print(' ', p, len(groups[p]), *(f'{v:.5f}' for v in sums(groups[p])))


def main(args):
    print(f'Development replay only. AI={args.ai}  Saved time = 100*(1 - sum(method)/sum(reference)).'
          ' Repeated passes averaged. Input rows never selected by speed.')
    pooled, seen, versions = [], set(), set()
    for batch in args.batches:
        states, builds = [], set()
        for part in batch.split('+'):
            rows, version = load(part, args.ai, args.rule, args.projection)
            states.extend(rows)
            builds.add(version)
        require(len(builds) == 1, 'cannot join different executables or weights with +')
        ids = {v.sha for v in states}
        require(len(ids) == len(states), 'duplicate inputs in one batch')
        overlap = ids & seen
        shared = {v.parent for v in states} & {v.parent for v in pooled}
        print(f'Overlap with earlier batches  inputs={len(overlap)}  parents={len(shared)}')
        pooled.extend(states)
        seen.update(ids)
        versions.update(builds)
        report(batch, states, args.parents)
        for tag, included in (('length<3', False), ('length>=3', True)):
            report(tag, [v for v in states if (v.length >= 3) == included], brief=True)
    if len(args.batches) > 1:
        if len(seen) != len(pooled) or len({v[1] for v in versions}) > 1:
            print('Pooled results omitted due to repeated inputs or different weights.')
            return
        print(f'\nExploratory stack only. Executables={len(versions)}. Shared parents count once.')
        report('stack', pooled)
        for tag, cutoff in [('length', 3), ('n', 30)]:
            report(f'{tag}<{cutoff}', [v for v in pooled if getattr(v, tag) < cutoff], brief=True)
            report(f'{tag}>={cutoff}', [v for v in pooled if getattr(v, tag) >= cutoff], brief=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('batches', nargs='*', default=DEFAULT)
    p.add_argument('--ai', '--candidate', default='N5b4p4T_miss1')
    p.add_argument('--rule', help='resolve multiple rules with identical non-learning settings')
    p.add_argument('--projection', action='store_true', help='check the old-order projection contrast as well')
    p.add_argument('--parents', action='store_true', help='show per-parent A/R/AI seconds')
    try:
        main(p.parse_args())
    except (OSError, ValueError, KeyError) as exc:
        p.error(str(exc))
