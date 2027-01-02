"""Offline only. Compare edit objectives on pair1's inner training holdout.

No solving, training or timing. Each item is a whole repair. Count the union
of distinct usable columns from up to K items, separately for each state.
The three oracle orders use hindsight, including the root LP at closure.
"""
import argparse
from collections import Counter, defaultdict
import math
import os

for key in ('MKL_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'OMP_NUM_THREADS'):
    os.environ[key] = '1'

import numpy as np
from build24 import HERE, OUT, pr, f
from check_policy import read_model
from test_repair import projected
from train import LAB, end_prices

req = pr.req
ARCHIVE = OUT/'training/pair1'
REFERENCE = f.read(HERE/'models/pair1/fit.json')


def policy(name):
    directory = HERE/'models'/pr.checked(name)
    if not directory.exists():
        directory = OUT/'training'/name
    meta = f.read(directory/'fit.json')
    req(meta['paired'] and meta['inner'] == REFERENCE['inner'], 'different holdout')
    req(all(meta[k] == REFERENCE[k] for k in ('features', 'examples', 'teacher_manifest')),
        'different edit archive')
    path = directory/'policy.txt'
    req(f.sha(path) == meta['model'], 'changed policy')
    return [np.asarray(a) for a in read_model(path, True)]


def score(weights, features):
    w, b, u, v, c, out = weights
    h = np.maximum(0., features @ w.reshape(24, 32).T + b)
    logits = h @ u
    exp = np.exp(logits - logits.max())
    context = exp @ h / exp.sum()
    joint = np.concatenate((h, np.broadcast_to(context, h.shape)), axis=1)
    return np.maximum(0., joint @ v.reshape(24, 48).T + c) @ out


def archived():
    examples = ARCHIVE/'examples.json'
    path = ARCHIVE/'export/actions.txt'
    req(f.sha(examples) == REFERENCE['examples'] and f.sha(path) == REFERENCE['features'],
        'changed training export')
    held = {i: row for i, row in enumerate(f.read(examples)) if row[0] in REFERENCE['inner']}
    req(all(pr.SPLIT[r[0]] == 'train' for r in held.values()), 'wrong split')
    edits, partners = defaultdict(list), {}
    with path.open(encoding='ascii') as src:
        for line in src:
            i, group, start, link, seq, cost, *features = line.split()
            i, group = int(i), int(group)
            if i not in held:
                continue
            route = int(start), (() if seq == '-' else tuple(map(int, seq.split('.'))))
            x = np.asarray(features, dtype=float)
            req(len(x) == 32, 'feature count')
            # For both the first and companion route, feature 10 is distance / 200.
            item = route, round(x[10] * 200, 1)
            if group:
                req((i, group) not in partners and group < 0, 'ambiguous companion')
                partners[i, group] = item
            else:
                edits[i].append((int(link), item, float(cost), x))
    for i, row in held.items():
        if len(edits[i]) >= 2:
            yield row, [([a, partners[i, j]] if j else [a], cost, x)
                        for j, a, cost, x in edits[i]]


def teacher(row):
    parent, key, digest, fresh, files = row
    path = LAB/'inputs'/(key+'.dat')
    folder = LAB/'teach'/key
    rec = f.read(folder/'record.json')
    req(rec['split'] == 'train' and rec['parent'] == parent and rec['status'] == 'Optimal'
        and f.sha(path) == digest == rec['sha'], 'wrong teacher')
    d = folder/rec['folder']
    req(all(f.sha(d/k) == files[k] for k in ('prices.csv', 'target17.txt')), 'changed teacher')
    old, x, starts, cust, depot = projected(path)
    req(x == fresh, 'new request')
    positive = set()
    for line in (d/'target17.txt').read_text('ascii').splitlines()[1:]:
        w, s, *p = line.split()
        if float(w) > 1.e-6 and len(p) == len(set(p)):
            positive.add((int(s), tuple(map(int, p))))
    first = f.rows(d/'prices.csv')[0]
    req([first[k] for k in ('valid', 'late', 'exact', 'soft')] == ['1', '0', '0', '0'],
        'first cost LP unavailable')
    initial = tuple({int(k): float(v) for k, v in
                     (t.split('=') for t in first[name].split('|') if t)} for name in ('y', 'u'))
    req(set(initial[0]) == set(cust) and set(initial[1]) == set(starts)-{0}, 'wrong initial LP')
    final = end_prices(d, positive, starts, cust, depot)
    return set(old), x, initial, final, positive


def rc(item, dual):
    (start, seq), dist = item
    return dist - dual[1].get(start, 0.) - sum(dual[0][v] for v in seq)


def run(width, models):
    req(width > 0, 'positive edit budget required')
    nets = {name: policy(name) for name in ['pair1', *models]}
    counts, hits = Counter(), defaultdict(Counter)
    for row, edits in archived():
        old, x, initial, final, positive = teacher(row)
        usable, tight, new, both_tight = [], set(), set(), set()
        costs = np.asarray([a[1] for a in edits])
        features = np.stack([a[2] for a in edits])
        ranks = {'distance': costs}
        ranks.update({'net_'+k: -score(w, features) for k, w in nets.items()})
        maximum, minimum, fresh_only = [], [], []
        for pair, _, _ in edits:
            first = pair[0][0]
            req(x in first[1], 'expected a new-customer route')
            new.add(first)
            gaps = {a[0]: rc(a, final) for a in pair}
            req(min(gaps.values()) >= -2.e-4, 'invalid final dual')
            gaps = {r: max(0., v) for r, v in gaps.items()}
            # All feasible singletons and external empty returns are already in the LP.
            available = {r for r, dist in pair if len(r[1]) > 1 and r not in old
                         and rc((r, dist), initial) < -1.e-5}
            usable.append(available)
            tight.update(r for r in available if gaps[r] < 2.e-4)
            if max(gaps.values()) < 2.e-4:
                both_tight.update(available)
            maximum.append(max(gaps.values()))
            minimum.append(min((gaps[r] for r in available), default=math.inf))
            fresh_only.append(gaps[first] if first in available else math.inf)
        ranks.update(oracle_max=maximum, oracle_min_usable=minimum, oracle_new_only=fresh_only)
        possible = set.union(*usable)
        counts.update(groups=1, actions=len(edits), usable_groups=int(bool(possible)),
                      usable=len(possible), tight=len(tight), tight_new=len(tight & new),
                      positive=len(possible & positive), tight_without_tight_partner=len(tight-both_tight))
        for name, values in ranks.items():
            # Infinite penalties sort last. All ties use added distance, then archive order.
            indices = sorted(range(len(edits)), key=lambda j: (values[j], costs[j]))[:width]
            chosen = set.union(*(usable[j] for j in indices))
            hits[name].update(usable=len(chosen), tight=len(chosen & tight),
                              tight_new=len(chosen & tight & new), positive=len(chosen & positive),
                              groups_positive=int(bool(chosen & positive)))
    req(counts['groups'] == REFERENCE['held'][0]['groups'], 'holdout size')
    print('Training holdout only. K =', width, 'edits. Oracle orders are not online methods.')
    print(dict(counts))
    print('order usable tight tight_new positive groups_positive')
    for name, row in hits.items():
        print(name, *(row[k] for k in ('usable', 'tight', 'tight_new', 'positive', 'groups_positive')))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--model', action='append', default=[], help='additional paired model, repeatable')
    cli.add_argument('--width', type=int, default=12)
    args = cli.parse_args()
    run(args.width, args.model)
