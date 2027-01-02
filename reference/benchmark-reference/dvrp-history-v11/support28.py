"""Read-only, training-only coverage of one cold uncut root LP support per event.

The support archive retains elementary multi-customer columns with positive
weight. Structural matches ignore start identity and the chosen gap for x.
A match without x is the intact or trimmed old order. Set inclusion is a
looser bound allowing reordering. The physical check applies only to unchanged old orders and direct insertions,
allows either of the two eligible starts and any tied cheapest gap. These are
opportunities, not observed submissions, solver acceleration or test results.
"""
import sys
sys.dont_write_bytecode = True

from collections import Counter, defaultdict
from math import isfinite
from common28 import OUT, f, pr, req
import native27
from event_data28 import banks, prior
from event_witness28 import checker, project, test25


def archive(name, cases):
    root = OUT/'graphs'/name
    info = f.read(root/'done.json')
    file = root/'bank/edits.txt'
    req(f.sha(file) == info['bank'] and f.sha(root/'cases.json') == info['cases']
        and f.read(root/'cases.json') == cases and info['source']['manifest'] == prior.PIN,
        'changed training archive '+name)
    with file.open(encoding='ascii') as stream:
        groups = banks(stream, len(cases))
        current = next(groups, None)
        for i in range(len(cases)):
            if current and current[0] == i:
                yield current[1]
                current = next(groups, None)
            else:
                yield []
        req(current is None, 'extra states')


def matches(row, whole, blocked):
    key, x = row['key'], row['x']
    path = prior.LAB/'inputs'/(pr.checked(key)+'.dat')
    req(pr.SPLIT[row['parent']] == 'train' and f.sha(path) == row['sig'], 'training input')
    _, fresh, starts, cust, depot = test25.projected(path)
    req(x == fresh, 'event changed')
    cost = checker(starts, cust, depot)

    def vehicles(q, pref):
        valid = (k for k in starts if isfinite(cost(k, q)))
        return sorted(valid, key=lambda k: (k != pref, cost(k, q), k))[:2]

    def first(q, pref):
        if pref in starts and isfinite(cost(pref, q)):
            return [pref]
        return vehicles(q, pref)

    # The graph dump omits singletons, but a single old stop can receive x.
    parents = project(path, cust, x, first)
    req([(i, k, q) for i, k, q, _ in parents if len(q) >= 2] == whole
        and set(blocked) <= set(whole), 'changed projection '+key)
    closed = {i for i, _, _ in blocked}
    by = defaultdict(list)
    for i, _, b, pref in parents:
        item = i, b, frozenset(b), pref
        for v in b:
            by[v].append(item)

    for k, r, weight in row['support']:
        q = tuple(v for v in r if v != x)
        req(len(r) == len(set(r)) >= 2 and weight > 0 and isfinite(cost(k, tuple(r))), 'support')
        flags = {'total'}
        target = frozenset(q)
        for i, b, pool, pref in by[q[0]]:
            if not target <= pool:
                continue
            flags.add('set_upper')
            walk = iter(b)
            if not all(v in walk for v in q):
                continue
            flags.add('order_upper')
            if b != q:
                if i in closed:
                    flags.add('blocked')
                if len(b) == len(q)+1:
                    flags.add('one_drop')
                continue
            req(x not in r or i not in closed, 'directly insertable blocked source')
            flags.add('direct')
            cars = vehicles(tuple(r), pref)
            if k not in cars:
                continue
            flags.add('start')
            if x in r:
                gaps = (q[:g]+(x,)+q[g:] for g in range(len(q)+1))
                best = min(cost(ks[0], child) for child in gaps if (ks := vehicles(child, pref)))
                if cost(cars[0], tuple(r)) > best+1.e-8:
                    continue
            flags.add('physical')
        # Count each support route once. If both source types can explain
        # the same edit, the blocked-only restriction already suffices.
        if 'order_upper' in flags and 'direct' not in flags:
            flags.add('extra')
            flags.add('from_blocked' if 'blocked' in flags else 'only_open')
            if 'one_drop' in flags:
                flags.add('single_drop')
        yield x in r, weight, flags


def main():
    cases = native27.training()
    a, b = archive('event1', cases), archive('blocked1', cases)
    counts, weights, states = Counter(), Counter(), defaultdict(set)
    sources = nblocked = 0
    for case, row, whole, blocked in zip(cases, native27.load(), a, b, strict=True):
        req(case[1] == row['key'], 'state order')
        sources += len(whole)
        nblocked += len(blocked)
        for has_x, w, flags in matches(row, whole, blocked):
            for field in flags:
                counts[has_x, field] += 1
                weights[has_x, field] += w
                states[has_x, field].add(row['key'])
    req((len(cases), sources, nblocked) == (502, 366459, 132814), 'training sample')
    print('Training states / graph sources / blocked sources', len(cases), sources, nblocked)
    print('Cold LP support only. No budget, submission or time claim. Tied cheapest gaps allowed.')
    print('group metric routes LP_weight states')
    for x in (True, False):
        for field in ('total', 'direct', 'start', 'physical', 'order_upper', 'set_upper',
                      'extra', 'single_drop', 'from_blocked', 'only_open'):
            print('with_x' if x else 'no_x', field, counts[x, field],
                  round(weights[x, field], 6), len(states[x, field]))


if __name__ == '__main__':
    main()
