"""One graph per training event, restricted to old orders blocking direct insertion.

pure retains as many old visits as possible. smooth uses historical signed
opportunity cost. Both targets use the exported preferred feasible old car.
Zero on every old visit means abstain. The event observation is always one.
"""
import argparse
from collections import Counter

import numpy as np
from numba import njit

from common28 import INNER, OUT, f, pr, req, setup, source, storage
import blocked_build28 as build
import event_data28 as event
from counter27 import realize


@njit
def blocked(seq, off, orig, x, v, o, d, leg):
    # Independent test of every gap against every start, before any removal.
    result = np.empty(len(orig), np.bool_)
    for p, k in enumerate(orig):
        first, _, _ = realize(seq[off[p]:off[p+1]], x, k, v, o, d, leg)
        result[p] = first < 0
    return result


def identity(base, alt):
    a, b = f.read(base/'done.json'), f.read(alt/'done.json')
    req(a['limit'] == 0 and not a['empty'] and b['base'] == base.name
        and b['base_sha'] == f.sha(base/'done.json') and b['files'].keys() == a['files'].keys()
        and b['cases'] == a['cases'] == f.sha(base/'cases.json') == f.sha(alt/'cases.json')
        and b['source']['program'] == a['source']['program']
        and b['source']['manifest'] == a['source']['manifest'] == event.prior.PIN,
        'require aligned complete event and preservation archives')
    scripts = dict(b['source']['scripts'])
    req(source(scripts) == scripts and a['source']['scripts'].items() <= scripts.items(),
        'archived teacher source mismatch')
    scripts.update(source(['blocked_data28.py', 'blocked_build28.py', 'event_data28.py',
                           '../dvrp-history-v10/counter27.py']))
    return dict(scripts=scripts, program=f.sha(build.PROGRAM), manifest=event.prior.PIN,
                archives={p.name:f.sha(p/'done.json') for p in (base, alt)})


def restrict(a, b, path, fresh, bank):
    seq, off, z = a['seq'], a['off'], a['z']
    parent, car = a['parent'], a['start']
    req(np.array_equal(a['source_index'], np.arange(len(parent)))
        and len(set(parent)) == len(parent) and np.array_equal(seq, b['seq'])
        and np.array_equal(off, b['off']) and np.array_equal(z, b['z']),
        'different source order, observation or numbering')

    # Convert the event-local IDs back to original customer IDs for the dump.
    _, x, starts, cust, depot = event.test25.projected(path)
    req(x == fresh, 'event identity')
    (state, ids, cars) = event.describe(path, [])
    loc, d, leg = state[3:6]
    v = np.array([(*depot[:2], 0., 0., depot[2], 0.), *(cust[c] for c in ids[1:])], np.float64)
    o = np.array([starts[k] for k in cars], np.float64)
    index = {k:j for j, k in enumerate(cars)}
    orig = np.array([index[k] for k in car], np.int64)
    old = seq != loc
    req(np.array_equal(z[0, :, 17] == 1, ~old)
        and np.all(np.add.reduceat((~old).astype(int), off[:-1]) == 1), 'missing event node')
    q, pos = seq[old], off - np.arange(len(off))
    idx = np.flatnonzero(blocked(q, pos, orig, loc, v, o, d, leg))
    req(len(idx) == len(bank), 'wrong blocked subset size')
    for j, (p, k, body) in zip(idx, bank, strict=True):
        req(parent[j] == p and car[j] == k and len(body) >= 2
            and body == tuple(ids[c] for c in q[pos[j]:pos[j+1]]),
            'wrong parent, start, old order or subset order')
    if not len(idx):
        return None

    offsets = np.cumsum(np.r_[0, np.diff(off)[idx]], dtype=np.int64)
    positions = np.flatnonzero(np.repeat(np.isin(np.arange(len(parent)), idx), np.diff(off)))
    feasible = a['feasible_x'][idx]
    reject = np.repeat(feasible == 0, np.diff(offsets)) & old[positions]
    out = dict(seq=seq[positions], off=offsets, z=z[:, positions, :], parent=parent[idx],
               start=car[idx], source_index=idx, feasible_x=feasible)
    for name, teacher in [('pure', b), ('smooth', a)]:
        mask = teacher['pure'][:, positions]
        mask[:, reject] = 0
        req((mask[0, ~old[positions]] == 1).all(), 'event slot label')
        out[name] = mask
    return out


def counts(n, data):
    rows = 0 if data is None else len(data['parent'])
    totals = Counter(states=1, available=n, direct=n-rows, blocked=rows,
                     empty_states=int(not rows), usable_states=0, skip_only_states=0)
    if not rows:
        return totals
    widths = np.diff(data['off']) - 1
    useful = data['feasible_x'] == 1
    totals.update(visits=len(data['seq']), old=int(widths.sum()), feasible=int(useful.sum()),
                  skip=int((~useful).sum()), skip_old=int(widths[~useful].sum()),
                  usable_states=int(useful.any()), skip_only_states=int(not useful.any()))
    removed = []
    for name in ('pure', 'smooth'):
        drop = np.add.reduceat((data[name][0] == 0).astype(int), data['off'][:-1])
        req(np.all((drop > 0) & (drop <= widths)) and np.array_equal(drop < widths, useful),
            'unchanged blocked order or false skip')
        removed.append(drop)
        totals.update({name+'_kept':int((widths-drop).sum()),
                       name+'_dropped':int(drop[useful].sum()),
                       name+'_zeros':int(drop.sum()),
                       name+'_single':int((useful & (drop == 1)).sum()),
                       name+'_multiple':int((useful & (drop > 1)).sum())})
    req((removed[0] <= removed[1]).all(), 'preservation target removed more')
    return totals


def balance(stats):
    # The zero class also contains abstentions. Count real deletions separately.
    old, skipped = stats['old'], stats['skip_old']
    return {name:dict(zero_rate=stats[name+'_zeros']/old if old else None,
                      deletion_rate=stats[name+'_dropped']/(old-skipped) if old > skipped else None)
            for name in ('pure', 'smooth')}


def generate(name):
    build.guard()
    base, alt = (storage('graphs', q) for q in ('event1', 'preserve1'))
    src = identity(base, alt)
    a, b = f.read(base/'done.json'), f.read(alt/'done.json')
    root = storage('graphs', name)
    root.mkdir(parents=True, exist_ok=False)
    cases = event.dump(root, build.PROGRAM)
    req(len(cases) == 502 and f.sha(root/'cases.json') == a['cases']
        and f.sha(root/'input.dat') == a['input'], 'training state order changed')
    proof, summary, families = {}, {}, set()
    totals, fit, inner = Counter(), Counter(), Counter()
    bank_file = root/'bank/edits.txt'
    with bank_file.open(encoding='ascii') as stream:
        batches = event.banks(stream, len(cases))
        current = next(batches, None)
        for i, (family, key, sig, fresh, _) in enumerate(cases):
            bank = []
            if current is not None and current[0] == i:
                bank = current[1]
                current = next(batches, None)
            path = event.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
            files = [p/(key+'.npz') for p in (base, alt)]
            req(pr.SPLIT[family] == 'train' and f.sha(path) == sig
                and all(f.sha(p) == m['files'][key] for p, m in zip(files, (a, b))),
                'changed archive or non-training state')
            with np.load(files[0], allow_pickle=False) as old, np.load(files[1], allow_pickle=False) as keep:
                graph = restrict(old, keep, path, fresh, bank)
                stats = counts(len(old['parent']), graph)
            totals.update(stats)
            (inner if family in INNER else fit).update(stats)
            summary[key] = dict(stats)
            if graph is not None:
                families.add(family)
                file = root/(key+'.npz')
                np.savez(file, **graph)
                proof[key] = f.sha(file)
            if (i+1) % 100 == 0:
                print('States, blocked, repairable', i+1, totals['blocked'], totals['feasible'], flush=True)
        req(current is None, 'extra bank states')
    req(identity(base, alt) == src and families == {c[0] for c in cases}
        and totals['available'] == a['totals']['available'], 'incomplete training coverage')
    info = dict(source=src, graphs=len(proof), visits=totals['visits'], files=proof,
                totals=dict(totals), fit=dict(fit), inner=dict(inner), counts=summary,
                balance=dict(fit=balance(fit), inner=balance(inner), all=balance(totals)),
                empty=[k for k in summary if k not in proof],
                skip_only=[k for k, row in summary.items() if row['skip_only_states']],
                train_tensor_bytes=168*totals['visits'], cases=f.sha(root/'cases.json'),
                input=f.sha(root/'input.dat'), bank=f.sha(bank_file))
    f.publish(root/'done.json', f.encoded(info))
    for tag, stats in [('fit', fit), ('inner', inner), ('all', totals)]:
        print(tag, dict(stats), balance(stats), flush=True)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        generate(args.name)
