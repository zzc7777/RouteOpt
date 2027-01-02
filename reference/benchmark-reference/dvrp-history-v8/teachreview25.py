"""Replay training prices offline to review which whole-column repairs matter.

  python -B teachreview25.py support1 grow2 --budget 1 --parents
  python -B teachreview25.py --self-check

Only the six inner training parents are evaluated. No solver or training.
All rankings are finalized from the disclosed snapshot before replaying prices.
A hit is a negative edit at an archived cold price. The price itself will
change if the master is restarted, so these counts do not estimate speed.
The candidate exports are float32, including clipped inputs for the rule.
"""
import argparse
from collections import Counter, defaultdict
import math
import os
from pathlib import Path
import sys

if __name__ == '__main__':
    sys.dont_write_bytecode = True
    for key in ('MKL_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'OMP_NUM_THREADS', 'NUMEXPR_NUM_THREADS'):
        os.environ[key] = '1'

import numpy as np
import bankteach25 as bank
import delta25 as d
import opportunity25 as opp
import rankcheck25 as rank
from build25 import OUT, f, pr

req = pr.req
RC = 1.e-5
TOL = 2.e-4
EPS = 1.e-6


def seeded(path):
    """M. Reanchor the previous plan and try each position for the event."""
    plan, fresh, starts, cust, depot = rank.prior.projected(path)

    def cost(k, q):
        return f.visit(starts[k], q, cust, depot)[0]

    best = math.inf
    base = None
    for i, (k, q) in enumerate(plan):
        cur = cost(k, q)
        for j in range(len(q)+1):
            z = q[:j]+(fresh,)+q[j:]
            try:
                change = cost(k, z)-cur
            except ValueError:
                continue
            if change < best - 1.e-8:
                best = change
                base = plan[:]
                base[i] = k, z
    try:
        single = cost(0, (fresh,))
    except ValueError:
        single = math.inf
    if single < best - 1.e-8:
        base = plan + [(0, (fresh,))]
    req(base and len(set(base)) == len(base), 'M must be feasible')
    ids = [v for route in base for v in d.rows(route)]
    req(len(ids) == len(set(ids)) and set(ids) == set(cust) | {-k for k in starts if k},
        'M does not partition the stage rows')
    return set(base), fresh


def incidence(routes, cols):
    a = np.zeros((len(routes), len(cols)), dtype=float)
    for j, r in enumerate(routes):
        for row in d.rows(r):
            a[j, cols[row]] = 1.
    return a


def independent(eligible, cap, plan):
    """Prefer independent changes to the M partition, then fill by score.

    The rows of plan are disjoint incidence vectors. Subtracting their
    projection removes directions already covered by the repaired plan.
    This priority is not an LP basis or a rank test on a full master.
    """
    if len(eligible) <= cap:
        return list(range(len(eligible)))
    p = plan / np.sqrt(plan.sum(1)[:, None])
    v = eligible - (eligible @ p.T) @ p
    bound = min(cap, v.shape[1]-len(p))
    keep = []
    basis = np.empty((bound, v.shape[1]))
    for j, z in enumerate(v):
        if len(keep) == bound:
            break
        q = basis[:len(keep)]
        z -= q.T @ (q @ z)
        z -= q.T @ (q @ z)
        norm2 = z @ z
        if norm2 > 1.e-9:
            basis[len(keep)] = z / math.sqrt(norm2)
            keep.append(j)
    seen = set(keep)
    return (keep + [i for i in range(cap) if i not in seen])[:cap]


def span(eligible, cap, plan):
    """Dense counterpart of the 6K rank decoder in span25.inc."""
    if len(eligible) <= cap:
        return list(range(len(eligible)))
    frozen = plan / np.sqrt((plan.sum(1)+1.)[:, None])
    z = eligible - (eligible @ frozen.T) @ frozen
    gain = 1. + (z*eligible).sum(1)
    weight = np.arange(1, len(z)+1, dtype=float)
    keep = []
    for _ in range(cap):
        score = np.floor(1.e9*gain**2/weight + .5)
        score[keep] = -1.
        i = int(score.argmax())
        keep.append(i)
        u = z[i].copy() / np.sqrt(gain[i])
        step = eligible @ u
        z -= step[:, None] * u[None, :]
        gain -= step**2
    return keep


def queues(edits, x, seed, models, num):
    ids = sorted({v for r in seed for v in d.rows(r)})
    idx = {v:j for j, v in enumerate(ids)}
    plan = incidence(sorted(seed), idx)
    req(np.all(plan.sum(0) == 1), 'initial plan partition')
    selected = {}
    free = [j for j, r in enumerate(edits) if r not in seed]
    for name, fn in models.items():
        scores = fn(x, edits)
        req(len(edits) == len(scores) and np.isfinite(scores).all(), 'invalid scores')
        order = sorted(free, key=lambda j:(-scores[j], edits[j]))
        sub = order[:6*num]
        v = incidence([edits[j] for j in sub], idx)
        cap = min(num, len(sub))
        for key, items in [('top', list(range(cap))), ('span6', span(v, cap, plan)),
                           ('ind4', independent(v[:4*num], cap, plan))]:
            req(len(items) == len(set(items)) == cap, key)
            selected[name, key] = [sub[j] for j in items]
    return selected


def shared_rc(seed, starts, cust, depot, trace):
    """Minimum reduced cost of all M routes, feasible singletons and empty starts."""
    routes = set(seed)
    routes.update((k, ()) for k in starts if k)
    routes.update((k, (v,)) for k in starts for v in cust)
    values = []
    for k, q in sorted(routes):
        try:
            c = round(f.visit(starts[k], q, cust, depot)[0], 1)
        except ValueError:
            req((k, q) not in seed, 'infeasible M')
            continue
        values.append([c - sum(y[v] for v in q) - u.get(k, 0.) for _, y, u in trace])
    return np.min(values, axis=0)


def plateaus(trace, productive, value):
    """Each zero-column exact call closes one epoch. An ng update may follow."""
    obj = np.array([sum(y.values()) + sum(u.values()) for _, y, u in trace])
    end = np.flatnonzero(~productive)
    req(len(end) and end[-1] == len(obj)-1 and abs(obj[end[0]] - value) < TOL,
        'first closure is not the teacher LP')
    flat = np.zeros(len(obj), dtype=bool)
    last = 0
    for j in end:
        diff = obj[last:j+1] - obj[j]
        req(diff.min() > -TOL, 'LP value below epoch end')
        flat[last:j+1] = diff <= TOL
        last = j+1
    return flat, end


def update(key, hashes, starts, cust, depot, edits, x, seed, choices, total, by_policy, by_parent):
    # Everything from here down is retrospective. No labels feed queues().
    _, _, productive, hits = opp.opportunities(key, hashes, edits, x)
    home = rank.prior.LAB/'teach'/key
    folder = home/f.read(home/'record.json')['folder']
    trace = opp.prices(folder/'prices.csv')
    rc = opp.reduced(edits, x, trace)
    req(np.array_equal(hits, rc < -RC), 'inconsistent replay')
    target, _ = d.read_target(key, hashes, starts, cust, depot)
    value = sum(f.visit(starts[k], q, cust, depot)[0]*w for (k, q), w in target.items())
    flat, end = plateaus(trace, productive, value)
    fixed = shared_rc(seed, starts, cust, depot, trace) < -RC
    req(not np.any(fixed & ~productive), 'common negative at closure')
    best = -rc.min(0)
    possible = (best > RC) & ~fixed
    first = possible & (np.arange(len(trace)) <= end[0])
    plateau = first & flat
    # A target from the first closure cannot label a later, tightened LP.
    terminal = rc[:, end[0]]
    weights = np.asarray([target.get(r, 0.) for r in edits])
    pos = weights > EPS
    tight = terminal < TOL
    req(terminal.min() >= -TOL and np.max(abs(weights*terminal)) < TOL, 'teacher mismatch')
    available = pos & np.array([r not in seed for r in edits])

    def hit(mask):
        return hits[mask].any(axis=0)

    pos_hit, tight_hit = hit(pos), hit(tight)
    # Mother features summarize ordered sequences. Plans enter at weight 1.
    dormant = (x[:, 2] > .5) & (x[:, 1] <= EPS)
    total.update(states=1, candidates=len(edits), missing_support=available.sum(),
                 producing=productive.sum(), producing_flat=(productive & flat).sum(),
                 fixed=fixed.sum(), possible=possible.sum(), possible_flat=(possible & flat).sum(),
                 multi_epoch=int(len(end) > 1), first=first.sum(), first_flat=plateau.sum(),
                 pos_first=(pos_hit & first).sum(), pos_flat=(pos_hit & plateau).sum(),
                 tight_first=(tight_hit & first).sum(), tight_flat=(tight_hit & plateau).sum(),
                 dormant=dormant.sum())
    for tag, mask in [('plan', x[:, 0] > .5), ('plan_or_positive', x[:, 1] > EPS),
                      ('dormant', dormant), ('same_start', x[:, 5] > .5),
                      ('with_event', x[:, 7] > .5), ('without_event', x[:, 7] < .5)]:
        total[tag+'_flat'] += int((hit(mask) & plateau).sum())
    for label, ids in choices.items():
        chosen = np.asarray(ids, dtype=int)
        gain = -rc[chosen].min(0, initial=0.)
        covered = (gain > RC) & possible
        winning = (gain >= best-RC) & possible
        metrics = dict(slots=len(ids), support=available[chosen].sum(),
                       alt_tight=(tight & ~pos)[chosen].sum(), dormant=dormant[chosen].sum(),
                       hits=covered.sum(), best=winning.sum(), flat=(covered & flat).sum(),
                       pre_plateau=(covered & ~flat).sum(),
                       quality=(gain[possible]/best[possible]).sum())
        by_policy[label].update(metrics)
        by_parent[label].update(metrics)
    by_parent['total'].update(states=1, possible=possible.sum(), miss=available.sum())


def run(names, rate, parents):
    fit, _ = rank.load('grow2')
    manifest = fit['manifest']
    bank._check_manifest(manifest)
    home, = [p.parent for p in (OUT/'actions').glob('*/dump.json') if f.read(p) == manifest]
    examples = f.read(home/'examples.json')
    models = {'rule':lambda x, edits:rank.rule(x)}
    for name in names:
        req(name not in models and Path(name).name == name, 'duplicate or invalid model')
        info, models[name] = rank.load(name)
        bank._check_manifest(info['manifest'])
    total = Counter()
    results = defaultdict(Counter)
    groups = defaultdict(lambda:defaultdict(Counter))
    for i, key, inside, _, starts, cust, depot, edits, x in bank._states(inner=True):
        parent, block, sig, event, hashes = examples[i]
        req(inside and parent in rank.INNER and key == block and pr.SPLIT[parent] == 'train',
            'wrong cohort')
        path = rank.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        req(f.sha(path) == sig, 'wrong snapshot')
        seed, fresh = seeded(path)
        req(fresh == event, 'wrong event')
        cap = min(160, rate*len(cust)+4)
        choices = queues(edits, x, seed, models, cap)
        update(key, hashes, starts, cust, depot, edits, x, seed, choices,
               total, results, groups[parent])
    req(set(groups) == rank.INNER and total['states'] == 183 and total['candidates'] == 421220,
        'unexpected training cohort')
    print('Cold price replay on inner training parents. Counts do not imply time savings.')
    print('First = first LP closure only. Flat = LP value within 0.0002 of epoch end.')
    print('The source masks on first_flat overlap. Quality sums best relative violations.')
    print('Hits and best are incremental over M and shared initial columns across all epochs.')
    print(' '.join(k+'='+str(v) for k, v in total.items()))
    print('model decoder', *next(iter(results.values())).keys())
    for k, v in results.items():
        print(*k, *[round(y, 3) for y in v.values()])
    if parents:
        print('parent states possible support model decoder support_hit hit best')
        for name, g in sorted(groups.items()):
            for key in results:
                c = g[key]
                print(name, *g['total'].values(), *key, c['support'], c['hits'], c['best'])


def self_check():
    from spancheck25 import greedy
    base = [(1, (1, 2)), (0, (3, 4)), (0, (5,))]
    edits = [(0, (2, 1)), (0, (1, 2)), (1, (3, 4)), (0, (2, 3)),
             (1, (1, 4)), (1, (3, 5)), (0, (1, 5)), (0, (3, 5))]
    cols = {v:i for i, v in enumerate((-1, 1, 2, 3, 4, 5))}
    b = incidence(base, cols)
    a = incidence(edits, cols)
    for k in range(1, len(edits)+1):
        pool = a[:6*k]
        result = [edits[j] for j in span(pool, k, b)]
        req(result == greedy(base, edits, k), 'span decoder')
        ix = independent(pool, k, b)
        size = np.linalg.matrix_rank(np.vstack((b, pool)))
        req(len(set(ix)) == k and
            np.linalg.matrix_rank(np.vstack((b, pool[ix]))) == min(k + len(b), size), 'rank')
    flat, end = plateaus([(0, {1:v}, {}) for v in (8., 7., 7., 10., 10.)],
                         np.array([1, 1, 0, 1, 0], dtype=bool), 7.)
    req(end.tolist() == [2, 4] and flat.tolist() == [False, True, True, True, True], 'ng epochs')
    print('OK. Rank, span and two-epoch controls passed.')


if __name__ == '__main__':
    if os.name == 'nt':
        pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('names', nargs='*', default=['support1', 'grow2'])
    cli.add_argument('--budget', type=int, choices=(1, 2, 4), default=1)
    cli.add_argument('--parents', action='store_true')
    cli.add_argument('--self-check', action='store_true')
    args = cli.parse_args()
    if args.self_check:
        self_check()
    else:
        run(args.names, args.budget, args.parents)
