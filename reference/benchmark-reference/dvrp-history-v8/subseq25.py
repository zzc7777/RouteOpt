"""Offline family pricing on the six inner training parents, never on test data.

Each current, feasible edit gives a fixed start and an ordered set of stops.
We may delete the newly disclosed customer or any old customers. At least two
stops (hence at least one old customer) must remain. The parent itself is
allowed. No route can change vehicle, add customers or reorder stops. This diagnostic never runs or modifies a solver.

Times on hits are sums of the *original* pricing calls, not savings. These
are frozen dual opportunities, not statements about reoptimized LPs.
"""
import argparse
from collections import Counter
from itertools import islice
import math
import os
import sys
from time import perf_counter

sys.dont_write_bytecode = True
for var in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS',
            'NUMEXPR_NUM_THREADS', 'BLIS_NUM_THREADS', 'VECLIB_MAXIMUM_THREADS'):
    os.environ[var] = '1'
EPS = 1.e-6
NEG = -1.e-5


def check(ok, message):
    if not ok:
        raise ValueError(message)


class Family:
    """Resource-constrained shortest path in the DAG of a single edit."""
    def __init__(self, k, order, starts, customers, depot, dist):
        self.k, self.order = k, order
        src = starts[k]
        self.deadline = depot[2]
        check(len(order) >= 2 and len(set(order)) == len(order), 'malformed parent')
        vs = [customers[v] for v in order]
        check(all(c[2] >= 0 for c in vs) and sum(c[2] for c in vs) <= src[3] + EPS,
              'parent capacity')
        self.nodes = []
        for i, (v, stop) in enumerate(zip(order, vs)):
            first = dist(src, stop)
            self.nodes.append((v, first, src[2] + first, stop[3], stop[4] + EPS,
                               stop[5], dist(stop, depot), [dist(t, stop) for t in vs[:i]]))

    def best(self, y, u):
        # Every subsequence inherits its parent's capacity feasibility.
        # A rounded direct arc can be *longer* than a two-leg detour.
        # Prefixes need both departure time and reduced cost as resources.
        labels = []
        offset = -u[self.k] if self.k else 0.
        best, mask = math.inf, 0
        for j, (v, first, at, ready, due, service, back, inbound) in enumerate(self.nodes):
            bit = 1 << j
            nxt = []
            dual = y[v]
            if at <= due:
                nxt.append((max(ready, at) + service, offset + first - dual, bit))
            for origin, leg in zip(labels, inbound):
                for time, rc, picked in origin:
                    arrival = time + leg
                    if arrival > due:
                        break  # Sorted by departure.
                    leave = max(ready, arrival) + service
                    value = rc + leg - dual
                    take = picked | bit
                    # The extension already has >=2 stops. Evaluate its return
                    # BEFORE a singleton at v can dominate it for future moves.
                    if value + back < best and leave + back <= self.deadline + EPS:
                        best, mask = value + back, take
                    nxt.append((leave, value, take))
            frontier = []
            for label in sorted(nxt):
                if not frontier or label[1] < frontier[-1][1]:
                    frontier.append(label)
            labels.append(frontier)
        check(mask, 'no feasible subsequence of a feasible edit')
        return best, tuple(v for j, v in enumerate(self.order) if mask & (1 << j))


def self_test():
    """Compare to explicit enumeration on small invented orders only."""
    from itertools import combinations
    import random

    def dist(p, q):
        return math.floor((math.hypot(p[0]-q[0], p[1]-q[1])+EPS)*10)/10

    def trial(start, src, stops, depot, duals, price):
        routes = tuple(stops)
        fam = Family(start, routes, {start: src}, stops, depot, dist)
        actual, witness = fam.best(duals, {start: price})
        feasible = {}
        for n in range(2, len(routes)+1):
            for seq in combinations(routes, n):
                loc, now, total, load = src, src[2], 0., 0.
                for v in seq:
                    item = stops[v]
                    arc = dist(loc, item)
                    load += item[2]
                    now += arc
                    if now > item[4]+EPS or load > src[3]+EPS:
                        break
                    now = max(now, item[3]) + item[5]
                    total += arc
                    loc = item
                else:
                    back = dist(loc, depot)
                    if now + back <= depot[2]+EPS:
                        feasible[seq] = total + back - sum(duals[v] for v in seq) - (price if start else 0.)
        check(witness in feasible and abs(min(feasible.values())-actual) < 1.e-8
              and abs(feasible[witness]-actual) < 1.e-8, 'enumeration mismatch')
        return witness

    # The direct 0->8 diagonal takes 11.3 but via (4,4) it takes 11.2.
    stops = {1: (0,0,1,0,1,0), 2: (4,4,1,0,6,0), 3: (8,8,1,0,11.25,0)}
    q = trial(7, (0,0,0,3), stops, (0,0,23), {1:30, 2:-1, 3:30}, -4.)
    check(q == (1,2,3), 'rounded shortcut')
    line = {i: (i,0,1,0,10,0) for i in range(1,4)}
    q = trial(0, (0,0,0,3), line, (0,0,9), {1:8, 2:-3, 3:8}, 100.)
    check(q == (1,3), 'must allow deletion in the middle')
    q = trial(3, (0,0,0,3), line, (0,0,9), {1:-5, 2:-1, 3:8}, 2.)
    check(q == (2,3), 'a singleton cannot finish')
    try:
        Family(0, tuple(line), {0:(0,0,0,2)}, line, (0,0,9), dist)
    except ValueError as bad:
        check(str(bad) == 'parent capacity', 'incorrect failure')
    else:
        raise AssertionError('overloaded parent not rejected')
    rng = random.Random(2505)
    for i in range(48):
        src = (0,0,3,32)
        stops = {}
        now, prev = src[2], src
        for j in range(2+i%6):
            pos = (rng.randrange(20), rng.randrange(20))
            now += dist(prev, pos)
            ready, service = rng.randrange(24), rng.randrange(4)
            now = max(now, ready)
            stops[3*j+1] = (*pos, rng.randint(1,4), ready, now+rng.randrange(3), service)
            now += service
            prev = pos
        depot = (0,0,now+dist(prev, src))
        trial(i%3, src, stops, depot, {j:rng.uniform(-8,25) for j in stops}, rng.uniform(-9,9))
    print('PASS: 51 synthetic families checked against enumeration and 1 overloaded parent rejected. No project data loaded.')


def run(limit, full):
    import opportunity25 as op
    from opportunity25 import f, prior, np, r
    from functools import lru_cache

    started = perf_counter()
    fit, predict = r.load('grow2')
    check(fit['valid_n'] == 183 and fit['twin'] and not fit['release']
          and fit['teacher_index'] == prior.PIN, 'expected grow2 internal validation split')
    totals, summary, comparison = Counter(), {}, Counter()
    for key, sig, fresh, hashes, edits, x in islice(r.states(fit), limit):
        path = prior.LAB/'inputs'/(key+'.dat')
        check(f.sha(path) == sig, 'state changed')
        _, event, starts, cust, depot = prior.projected(path)
        check(event == fresh, 'event mismatch')
        z, times, active, hits = op.opportunities(key, hashes, edits, x)
        wd = prior.LAB/'teach'/key
        folder = wd/f.read(wd/'record.json')['folder']
        trace = op.prices(folder/'prices.csv')
        direct = op.reduced(edits, x, trace)
        check(np.array_equal(direct < NEG, hits), 'trace drift')
        n = len(cust)
        check(int(z['n']) == n and len(trace) == len(active), 'state/price count mismatch')
        totals.update(states=1, edits=len(edits), eligible=len(active), productive=int(active.sum()),
                      stage_s=float(z['seconds']), exact_s=float(z['exact_s']),
                      eligible_s=times.sum(), productive_s=times[active].sum(),
                      first_productive=int(active[0]), later_productive=int(active[1:].sum()),
                      later_productive_s=times[1:][active[1:]].sum())
        t = perf_counter()
        groups = {}
        for label, scores in [('rule', r.rule(x)), ('grow2', predict(x, edits))]:
            check(np.isfinite(scores).all(), 'nonfinite ranks')
            order = sorted(range(len(edits)), key=lambda i: (-scores[i], edits[i]))
            for rate in (1, 4):
                take = order[:min(160, rate*n+4)]
                if label == 'rule':
                    check((x[take, 3] < 4).all(), 'clipped rule')
                groups[f'{label}/b{rate}'] = take
        if full:
            groups['all'] = range(len(edits))
        totals['ranking_s'] += perf_counter()-t
        # Process each distinct parent once across budgets/rankers. Recheck
        # the physical cost and all resources of every returned minimum.
        full_min = direct.min(axis=0)
        full_hits = full_min < NEG
        totals['all_direct'] += int(full_hits.sum())
        totals['all_direct_s'] += times[full_hits].sum()
        pool = set(edits)
        chosen = sorted(set().union(*groups.values()))
        dist = lru_cache(maxsize=None)(f.distance)
        dp = np.full(direct.shape, np.inf)
        novel = np.zeros(direct.shape, dtype=bool)
        retained = np.zeros(direct.shape, dtype=bool)
        t = perf_counter()
        checks = 0
        for i in chosen:
            k, seq = edits[i]
            fam = Family(k, seq, starts, cust, depot, dist)
            cost = f.visit(starts[k], seq, cust, depot)[0]
            check(abs(cost - round(float(x[i,10])*200.,1)) < EPS, 'direct price mismatch')
            checked = {seq: cost}
            checks += 1
            for j, (_, y, u) in enumerate(trace):
                rc, q = fam.best(y, u)
                if q not in checked:
                    check(len(q) >= 2 and any(v != fresh for v in q), 'lost reference to an old stop')
                    checked[q] = f.visit(starts[k], q, cust, depot)[0]
                    checks += 1
                actual = checked[q] - sum(y[v] for v in q) - (u[k] if k else 0.)
                check(abs(actual-rc) <= 1.e-6 and actual <= direct[i,j]+1.e-6, 'price mismatch')
                dp[i,j] = actual
                novel[i,j] = (k, q) not in pool
                retained[i,j] = fresh in q
        totals['dp_and_verify_s'] += perf_counter()-t
        totals.update(checked=checks, unique_parents=len(chosen), evaluations=len(chosen)*len(trace))
        check(not np.any(dp[:,~active] < NEG), 'negative family at a zero-column pass')
        seen = {}
        for name, take in groups.items():
            raw = hits[take].any(axis=0)
            best = dp[take].min(axis=0)
            found = best < NEG
            check(not np.any(raw & ~found), 'lost a direct hit')
            gain, extra = found & ~raw, found & ~full_hits
            lower = found & (best < full_min + NEG)
            new = ((dp[take] < NEG) & novel[take]).any(axis=0)
            with_event = ((dp[take] < NEG) & retained[take]).any(axis=0)
            seen[name] = found
            a = summary.setdefault(name, Counter())
            a.update(direct=int(raw.sum()), dp=int(found.sum()), plus=int(gain.sum()),
                     extra_all=int(extra.sum()), extra_states=int(extra.any()),
                     better_all=int(lower.sum()), novel_min=int(new.sum()),
                     plus_kept_event=int((gain & with_event).sum()),
                     direct_s=times[raw].sum(), dp_s=times[found].sum(),
                     plus_s=times[gain].sum(), extra_all_s=times[extra].sum(),
                     first_direct=int(raw[0]), first_hits=int(found[0]),
                     later_direct=int(raw[1:].sum()), later_hits=int(found[1:].sum()),
                     later_extra_all=int(extra[1:].sum()), later_plus_s=times[1:][gain[1:]].sum())
            if active.any():
                last = np.flatnonzero(active)[-1]
                a['last_productive_direct'] += int(raw[last])
                a['last_productive_hits'] += int(found[last])
        for rate in (1,4):
            learned = seen[f'grow2/b{rate}']
            rule = seen[f'rule/b{rate}']
            comparison[f'b{rate}_learned_only'] += int((learned & ~rule).sum())
            comparison[f'b{rate}_rule_only'] += int((rule & ~learned).sum())
            comparison[f'b{rate}_learned_only_s'] += times[learned & ~rule].sum()
            comparison[f'b{rate}_rule_only_s'] += times[rule & ~learned].sum()
    if limit is None:
        check(totals['states'] == 183, 'incomplete diagnostic')
    print('Internal training parents only. Original pricing times in seconds, NOT savings.')
    print('b1/b4 = min(160, rate*n+4). Plus vs same shortlist. Extra_all vs full direct library.')
    print('better_all: lower than full direct minimum by >1e-5. novel_min: a parent minimum absent from that library.')
    def show(name, counts):
        print(name, ' '.join(f'{k}={v:.7g}' for k,v in counts.items()))
    show('summary', totals)
    for name, counts in summary.items():
        show(name, counts)
    show('DP coverage', comparison)
    print('Offline wall including data reads %.3fs' % (perf_counter()-started))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--self-test', action='store_true', help='only synthetic orders, no datasets')
    cli.add_argument('--full', action='store_true', help='also compute subsequence minima for the entire unranked library')
    cli.add_argument('--limit', type=int, help='smoke check on the first N inner states')
    args = cli.parse_args()
    if args.limit is not None and not 1 <= args.limit <= 183:
        cli.error('--limit must be between 1 and 183')
    if args.self_test:
        self_test()
    else:
        run(args.limit, args.full)
