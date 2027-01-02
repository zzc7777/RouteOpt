"""Offline event editor. One graph per training state, using old prices only.

Rows follow the event exporter's original order, including distinct parents
with identical projected visits. By default keep at most 600 equally spaced
rows per state. Set --limit 0 for complete graphs. No new LP is solved.
"""
import argparse
from collections import Counter
from itertools import groupby

import numpy as np

from common28 import INNER, OUT, f, pr, req, setup, source, storage
from arrival_data28 import observe, place
from live_data28 import describe, prior, test25, training
from order_teacher28 import teach


def sample(n, limit):
    """Integer floor of evenly spaced positions. Sampling precedes labeling."""
    if limit < 0:
        raise ValueError('negative graph limit')
    if not limit or n <= limit:
        return np.arange(n, dtype=np.int64)
    return np.linspace(0, n-1, limit, dtype=np.int64)


def graph(state, v, o):
    """Build one graph from a nonempty bank of feasible old sequences."""
    seq, off, orig, x, d, leg, prev = state
    req(len(orig) and len(prev) == len(v) and prev[x] == 0.
        and np.isfinite(prev).all(), 'bad source prices or empty graph')
    draft, shifted = place(seq, off, orig, x, d, leg)
    old = draft != x
    req(np.array_equal(draft[old], seq) and (~old).sum() == len(orig), 'bad observation')
    solo = d[0, :] + d[:, 0]
    y = np.concatenate((prev, np.zeros(len(o))))
    y[x] = solo[x]
    z = observe(draft, shifted, orig, x, d, leg, prev, y, v, o)
    req(np.isfinite(z).all(), 'non-finite input')

    def target(price):
        # Cost with compulsory x differs from mileage plus the sum of
        # forgone old prices by a constant. At most m+2 nonnegative legs
        # and at most one price difference per customer bound the largest
        # possible advantage of skipping x, even for negative old prices.
        force = (np.diff(off).max()+2)*max(d.max(), leg.max()) + np.abs(price).sum() + 1.
        req(np.isfinite(force), 'unbounded admission bonus')
        quote = np.concatenate((price, np.zeros(len(o))))
        quote[x] = force
        keep, take = teach(seq, off, orig, x, v, o, d, leg, quote)
        keep[np.repeat(take == 0, np.diff(off))] = 1
        req((np.add.reduceat(keep, off[:-1]) > 0).all(), 'teacher dropped all old visits')
        result = np.ones(len(draft), np.uint8)
        result[old] = keep  # x is an observation, never a predicted admission.
        return result[None, :], take

    pure, feasible = target(prev)
    clipped = np.clip(prev, 0., solo)
    smooth, other = (pure, feasible) if np.array_equal(clipped, prev) else target(clipped)
    req(np.array_equal(feasible, other), 'admission cannot depend on prices')
    return dict(z=z[None, :, :], pure=pure, smooth=smooth, seq=draft, off=shifted,
                feasible_x=feasible)


def prepare(path, fresh, bank, limit):
    old, _ = test25.parents(path)
    _, x, starts, cust, depot = test25.projected(path)
    req(fresh == x, 'wrong event')
    for parent, k, q in bank:
        req(0 <= parent < len(old) and k in starts and len(q) == len(set(q)) >= 2
            and x not in q, 'bad source route')
        visits = tuple(dict.fromkeys(c for c in old[parent] if c in cust and c != x))
        req(q == visits[-len(q):], 'not a projected historical suffix')
        f.visit(starts[k], q, cust, depot)
    idx = sample(len(bank), limit)
    rows = [(bank[i][1], bank[i][2]) for i in idx]
    state, ids, src = describe(path, rows)
    v = np.array([(*depot[:2], 0., 0., depot[2], 0.), *(cust[c] for c in ids[1:])], np.float64)
    o = np.array([starts[k] for k in src], np.float64)
    data = graph(state, v, o)
    data.update(source_index=idx, parent=np.array([bank[i][0] for i in idx], np.int64),
                start=np.array([k for k, _ in rows], np.int64))
    return data


def dump(root, program):
    # Same frozen input manifest and HP_DUMP28 call as live_data28.dump.
    # Stream the full banks by state instead of retaining all Python tuples.
    cases = training()
    req(len(cases) == 502 and all(pr.SPLIT[c[0]] == 'train' for c in cases), 'training only')
    pack = bytearray()
    for _, key, sig, _, _ in cases:
        path = prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        raw = path.read_bytes()
        req(f.digest(raw) == sig and path.resolve() == path, 'changed training state')
        pack.extend(raw.rstrip()+b'\n')
    f.publish(root/'input.dat', bytes(pack))
    f.publish(root/'cases.json', f.encoded(cases))
    pr.available()
    pr.child(program, root/'input.dat', dict(HP_ARM10='A', HP_METHOD='record',
             HP_EDIT25='export', HP_DUMP28='1'), root/'bank')
    return cases


def banks(stream, count):
    last = -1
    for i, lines in groupby(stream, key=lambda row: int(row.split(None, 1)[0])):
        req(last < i < count, 'out of order event bank')
        last = i
        rows = []
        for line in lines:
            _, parent, k, body = line.split()
            rows.append((int(parent), int(k), tuple(map(int, body.split('.')))))
        yield i, rows


def identity(program):
    scripts = source(['event_data28.py', 'event_build28.py', 'event28.inc', 'common28.py',
                      'order_teacher28.py', 'arrival_data28.py', 'live_data28.py',
                      '../dvrp-history-v7/test_repair.py', '../dvrp-history-v8/test25.py',
                      '../dvrp-history-v9/credit26.py'])
    return dict(scripts=scripts, program=f.sha(program), manifest=prior.PIN)


def build(name, limit=600):
    import event_build28
    event_build28.guard()
    req(limit >= 0, 'bad event graph limit')
    root = storage('graphs', name)
    root.mkdir(parents=True, exist_ok=False)
    src = identity(event_build28.PROGRAM)
    cases = dump(root, event_build28.PROGRAM)
    proof, counts = {}, {}
    totals = Counter()
    families = set()
    with (root/'bank/edits.txt').open(encoding='ascii') as stream:
        for i, bank in banks(stream, len(cases)):
            family, key, sig, fresh, _ = cases[i]
            path = prior.LAB/'inputs'/(pr.checked(key)+'.dat')
            req(f.sha(path) == sig, 'changed state after export')
            data = prepare(path, fresh, bank, limit)
            file = root/(key+'.npz')
            np.savez(file, **data)
            families.add(family)
            proof[key] = f.sha(file)
            counts[key] = dict(available=len(bank), sampled=len(data['source_index']),
                               visits=len(data['seq']), feasible=int(data['feasible_x'].sum()),
                               dropped=int((data['pure'] == 0).sum()),
                               clipped_dropped=int((data['smooth'] == 0).sum()))
            totals.update(counts[key])
            if len(proof) % 100 == 0:
                print('Event graphs', len(proof), dict(totals), flush=True)
    req(identity(event_build28.PROGRAM) == src and families == {c[0] for c in cases}
        and len(families - INNER) == 17 and INNER <= families, 'incomplete event graphs')
    visits = totals['visits']
    # float32 features, target and weight, int64 owner and customer.
    tensor_bytes = visits * (36*4 + 4 + 4 + 8 + 8)
    info = dict(source=src, graphs=len(proof), visits=visits, files=proof, counts=counts,
                totals=dict(totals), sample='evenly spaced by export order, 0 = all', limit=limit,
                train_tensor_bytes=tensor_bytes, empty=[c[1] for c in cases if c[1] not in proof],
                cases=f.sha(root/'cases.json'), bank=f.sha(root/'bank/edits.txt'),
                input=f.sha(root/'input.dat'))
    f.publish(root/'done.json', f.encoded(info))
    print('Graphs', len(proof), 'totals', dict(totals), 'training input MiB', round(tensor_bytes/2**20, 1))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--limit', type=int, default=600)
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        build(args.name, args.limit)
