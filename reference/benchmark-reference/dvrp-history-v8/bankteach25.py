"""Offline labels from the LP over initial routes + all feasible edits, training only.

  python -B -u bankteach25.py build
  python -B -u bankteach25.py score newmodel --budget 4
  python -B -u bankteach25.py score --top-k 80
  python -B bankteach25.py selfcheck

The score uses the six inner training parents. Objective recovery and absence
of negative *omitted edits* are separate diagnostics under dual degeneracy.
Neither proves anything about routes outside this finite column bank.
"""
import argparse
from collections import Counter
from hashlib import sha256
import itertools
import math
import os
from pathlib import Path
import sys
import warnings

if __name__ == '__main__':
    sys.dont_write_bytecode = True
    for name in ('OMP_NUM_THREADS', 'MKL_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'NUMEXPR_NUM_THREADS'):
        os.environ[name] = '1'

import numpy as np
from build25 import OUT, f, pr

req = pr.req
HOME = OUT / 'supervision/bank1'
SOURCE = Path(__file__).resolve()
PINS = dict(inputs='506a4c4181eecc761cd69337ff3a1b2b2f9b3ffc28fca87dc707cd368faf3a33',
            features='9b72992b8cb3c959a9c1334974db2b00660f12889ffe6d1e62c6b9813973b0f2',
            edits='fdba3449908e7e421d67a6f4480663b587edd37e6bc4333887850bc27b443afb')
N = 1_110_871
TOL = 1.e-6
NEG = -1.e-5
OPTIONS = dict(threads=1, parallel=False, primal_feasibility_tolerance=1.e-8,
               dual_feasibility_tolerance=1.e-8)


def _check_manifest(m):
    req(all(m[k] == digest for k, digest in PINS.items()), 'need the exact grow2 ordered edits')


def read_targets(manifest):
    """NumPy-only consumer. Ignore build-specific paths if training bytes match."""
    _check_manifest(manifest)
    req(HOME.resolve() == HOME, 'redirected supervision')
    meta = f.read(HOME/'record.json')
    _check_manifest(meta)
    raw = (HOME/'targets.bin').read_bytes()
    req(meta['source'] == f.sha(SOURCE) and meta['targets'] == f.digest(raw)
        and meta['dtype'] == '<f4' and meta['shape'] == [N, 2] and len(raw) == 8*N, 'mismatched labels')
    y = np.frombuffer(raw, dtype='<f4').reshape(N, 2)
    req(np.isfinite(y).all() and y.min() >= 0 and y[:, 0].max() <= 1+TOL, 'invalid labels')
    return y.copy()


def _hash_file(path):
    h = sha256()
    with path.open('rb') as src:
        for block in iter(lambda: src.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def _states(inner=False):
    import rankcheck25 as rank
    fit, _ = rank.load('grow2')
    manifest = fit['manifest']
    _check_manifest(manifest)
    homes = [p.parent for p in (OUT/'actions').glob('*/dump.json') if f.read(p) == manifest]
    req(len(homes) == 1, 'need original grow2 dump')
    home, = homes
    raw = home / manifest['where']
    for path, k in [(home/'examples.json', 'inputs'), (raw/'features.bin', 'features'), (raw/'edits.txt', 'edits')]:
        req(path.resolve() == path and _hash_file(path) == PINS[k], 'changed training data')
    index = rank.prior.LAB / 'active/manifest.json'
    req(f.sha(index) == rank.prior.PIN, 'changed source manifest')
    training = {(r['parent'], r['block'], r['input']) for r in f.read(index)}
    examples = f.read(home/'examples.json')
    parents = {r[0] for r in examples}
    req(len(examples) == len({r[1] for r in examples}) == 505 and len(parents)==23
        and len(rank.INNER)==6 and rank.INNER <= parents, 'training group count')
    features = np.memmap(raw/'features.bin', mode='r', dtype='<f4', shape=(N, rank.F))
    offset = 0
    seen = Counter()
    with (raw/'edits.txt').open('rt', encoding='ascii') as src:
        groups = itertools.groupby(src, key=lambda t: int(t.split(' ', 1)[0]))
        j, group = next(groups, (None, None))
        for i, (parent, key, sig, fresh, _) in enumerate(examples):
            req((parent, key, sig) in training and pr.SPLIT[parent] == 'train'
                and key.split('_')[0] == parent, 'outside training split')
            inside = parent in rank.INNER
            take = not inner or inside
            starts_at = offset
            edits = []
            if i == j:
                for line in group:
                    if take:
                        _, vehicle, seq = line.split()
                        edits.append((int(vehicle), tuple(map(int, seq.split('.')))))
                    offset += 1
                j, group = next(groups, (None, None))
            if offset-starts_at >= 2:
                seen[inside] += 1
            if not take or (inner and len(edits) < 2):
                continue
            path = rank.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
            req(path.resolve() == path and f.sha(path) == sig, 'training snapshot')
            _, event, starts, customers, depot = rank.prior.projected(path)
            req(fresh == event and len(set(edits)) == len(edits), 'event or duplicate edit')
            x = features[starts_at:offset]
            req(len(x) == len(edits) and np.isfinite(x).all(), 'unaligned feature rows')
            if edits:
                req(np.all(np.rint(x[:,34]*60) == len(customers)) and
                    np.all(np.rint(x[:,35]*12) == len(starts)-1), 'wrong state')
            yield i, key, inside, starts_at, starts, customers, depot, edits, x
        req(j is None and offset == N and seen == {False:319, True:183}, 'incomplete training groups')


def _matrix(starts, customers, depot, edits, x):
    """Match addInitialRoutes: empty external returns and all feasible one-stop routes."""
    from scipy.sparse import csc_matrix
    req(0 in starts and min(customers) > 0 and min(starts) == 0, 'invalid start or customer IDs')
    rows = list(customers) + [-k for k in starts if k]
    pos = {v:i for i, v in enumerate(rows)}
    costs, idx, ptr = [], [], [0]

    def add(k, q, optional=False):
        try:
            value = f.visit(starts[k], q, customers, depot)[0]
        except ValueError as exc:
            if optional and str(exc).startswith('Route infeasible at customer'):
                return
            raise
        costs.append(round(value, 1))
        idx.extend(pos[j] for j in q)
        if k:
            idx.append(pos[-k])
        ptr.append(len(idx))

    for k in starts:
        if k:
            add(k, (), True)
    for v in customers:
        for k in starts:
            add(k, (v,), True)
    base = len(costs)
    for j, (k, q) in enumerate(edits):
        req(k in starts and len(q) >= 2 and len(set(q)) == len(q) and set(q) <= customers.keys(),
            'invalid vehicle or non-elementary edit')
        req(bool(x[j,6]) == bool(k) and round(float(x[j,8])*10) == len(q), 'route metadata')
        add(k, q)
        req(abs(costs[-1] - 200*float(x[j,10])) < .0002, 'physical edit cost mismatch')
    matrix = csc_matrix((np.ones(len(idx)), idx, ptr), shape=(len(rows), len(costs)))
    return matrix, np.asarray(costs), base


def _validate(a, c, x, dual, value):
    reduced = c - a.T @ dual
    req(np.isfinite(x).all() and np.isfinite(reduced).all() and np.isfinite(dual).all()
        and x.min() >= -TOL and x.max() <= 1+TOL and np.max(np.abs(a @ x - 1)) <= TOL,
        'invalid primal coverage or weights')
    req(reduced.min() >= -TOL and np.max(np.abs(reduced*x)) <= TOL
        and abs(float(c @ x)-value) <= TOL and abs(float(dual.sum())-value) <= TOL,
        'invalid dual, objective or complementarity')
    return reduced


def _solve(a, c, allow_infeasible=False):
    from scipy.optimize import linprog, OptimizeWarning
    with warnings.catch_warnings():
        # SciPy forwards these two HiGHS options but warns that they are native.
        warnings.filterwarnings('ignore', message='Unrecognized options detected:.*threads.*', category=OptimizeWarning)
        lp = linprog(c, A_eq=a, b_eq=np.ones(a.shape[0]), bounds=(0, None),
                     method='highs-ds', options=OPTIONS.copy())
    if allow_infeasible and lp.status == 2:
        return None
    req(lp.success and lp.status == 0, 'bank LP failed: ' + lp.message)
    dual = lp.eqlin.marginals
    reduced = _validate(a, c, lp.x, dual, lp.fun)
    req(np.max(np.abs(reduced-lp.lower.marginals)) <= TOL, 'inconsistent reduced costs')
    return float(lp.fun), lp.x, dual, reduced


def build():
    import scipy
    import rankcheck25 as rank
    if (HOME/'record.json').is_file():
        read_targets(PINS)
        print('Existing verified targets:', HOME/'targets.bin')
        return
    digest = f.sha(SOURCE)
    y = np.empty((N, 2), dtype='<f4')
    cases = []
    for i, key, inner, offset, starts, customers, depot, edits, x in _states():
        a, costs, base = _matrix(starts, customers, depot, edits, x)
        value, weights, _, reduced = _solve(a, costs)
        dest = y[offset:offset+len(edits)]
        dest[:,0] = np.maximum(weights[base:], 0)
        dest[:,1] = np.maximum(reduced[base:], 0)
        cases.append(dict(key=key, inner=inner, offset=offset, actions=len(edits), base=base, value=value))
        if (i+1) % 50 == 0 or i == 504:
            print('Verified bank LPs', i+1, '/ 505, edits', offset+len(edits), flush=True)
    req(len(cases)==505 and np.isfinite(y).all() and digest==f.sha(SOURCE), 'incomplete targets')
    raw = y.tobytes()
    record = dict(**PINS, targets=f.digest(raw), source=digest, shape=list(y.shape), dtype='<f4',
                  fields=['lambda','reduced_cost'], teacher_index=rank.prior.PIN,
                  inner=sorted(rank.INNER), positive=int(np.sum(y[:,0] > TOL)),
                  tight=int(np.sum(y[:,1] <= TOL)), cases=cases, scipy=scipy.__version__,
                  numpy=np.__version__, python=sys.version, method='highs-ds', options=OPTIONS,
                  scope='training only, base + entire ordered edit bank, no branch or cut rows')
    f.publish(HOME/'targets.bin', raw)
    f.publish(HOME/'record.json', f.encoded(record))
    read_targets(PINS)
    print('Verified', HOME, 'positive', record['positive'], 'tight', record['tight'], 'SHA', record['targets'])


def _assess(a, costs, base, optimum, weights, selected, counts):
    # Sort by export index after ranking: the same column set sees the same LP ordering.
    cols = np.r_[np.arange(base), base+np.sort(selected)]
    solution = _solve(a[:,cols], costs[cols], allow_infeasible=True)
    counts['states'] += 1
    counts['columns'] += len(selected)
    counts['mass'] += float(np.sum(weights, dtype=float))
    counts['retained'] += float(np.sum(weights[selected], dtype=float))
    if solution is None:
        counts['infeasible'] += 1
        return
    value, _, dual, _ = solution
    gap = value - optimum
    req(gap >= -TOL, 'subset below full bank optimum')
    omitted_rc = costs[base:] - a[:,base:].T @ dual
    req(np.all(omitted_rc[selected] >= -TOL), 'negative included edit')
    negative = int(np.sum(omitted_rc < NEG))
    counts['recovered'] += int(gap <= TOL)
    counts['with_negative'] += int(negative > 0)
    counts['negative_edits'] += negative
    counts['equal_with_negative'] += int(gap <= TOL and negative > 0)
    counts['sum_gap'] += max(0., gap)
    counts['sum_full'] += optimum


def score(names, budget, top_k):
    import rankcheck25 as rank
    targets = read_targets(PINS)
    cases = f.read(HOME/'record.json')['cases']
    models = {'rule':lambda x, routes:rank.rule(x)}
    for name in dict.fromkeys(['grow2', 'support1', *names]):
        if name == 'rule':
            continue
        fit, models[name] = rank.load(name)
        _check_manifest(fit['manifest'])
    scores = {name:Counter() for name in models}
    n = clipped = 0
    for i, key, inner, offset, starts, customers, depot, edits, x in _states(inner=True):
        a, c, base = _matrix(starts, customers, depot, edits, x)
        row = cases[i]
        req(inner and row['inner'] and row['key']==key and row['offset']==offset
            and row['base']==base and row['actions']==len(edits), 'bank alignment')
        weights = targets[offset:offset+len(edits),0]
        limit = top_k if top_k is not None else min(160, budget*len(customers)+4)
        for name, predict in models.items():
            values = predict(x, edits)
            req(values.shape==(len(edits),) and np.isfinite(values).all(), 'invalid ranking')
            order = sorted(range(len(edits)), key=lambda j:(-values[j], edits[j]))
            sel = np.array(order[:limit], dtype=int)
            if name == 'rule':
                clipped += int(len(sel)<len(edits) and np.any(x[sel,3] >= 4.))
            _assess(a, c, base, row['value'], weights, sel, scores[name])
        n += 1
    req(n == 183, 'expected six inner training parents')
    print('Inner training states only:', n, 'rule with clipped prices at selection:', clipped)
    print('method states selected infeasible optimum_restored with_omitted_negative '
          'equal_but_negative omitted_negative_edits total_gap_feasible gap_pct_feasible support_mass_pct')
    for name, t in scores.items():
        gap = 100*t['sum_gap']/t['sum_full'] if t['sum_full'] else None
        mass = 100*t['retained']/t['mass'] if t['mass'] else None
        print(name, t['states'], t['columns'], t['infeasible'], t['recovered'], t['with_negative'],
              t['equal_with_negative'], t['negative_edits'], round(t['sum_gap'],6), gap, mass)


def selfcheck():
    # Synthetic in-memory 3-row example. No access to real training examples.
    starts = {0:(0,0,0,10), 9:(3,0,0,10)}
    customers = {1:(1,0,1,0,40,0), 2:(2,0,1,0,40,0)}
    edits = [(0,(1,2)), (9,(2,1))]
    x = np.zeros((2,36), np.float32)
    x[:,6], x[:,8], x[:,10] = [0,1], .2, [.02,.015]
    a, c, base = _matrix(starts, customers, (0,0,50), edits, x)
    req(base==5 and a.shape==(3,7) and list(c)==[3,2,3,4,3,4,3], 'initial routes')
    primal = np.array([0.,0,0,0,0,0,1])
    dual = np.array([0.,0,3])
    reduced = _validate(a, c, primal, dual, 3.)
    req(np.array_equal(reduced[-2:], [4,0]), 'reduced cost signs')
    other = np.array([2.,2.,1.])
    _validate(a[:,:6], c[:6], np.array([0.,1,0,0,1,0]), other, 5.)
    req((c-a.T@other)[-1] < NEG and other.sum()==5, 'omitted improving edit')
    print('In-memory cost, equalities, dual and omission checks passed')


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', choices=('build', 'score', 'selfcheck'))
    cli.add_argument('models', nargs='*', help='extra model names for score')
    size = cli.add_mutually_exclusive_group()
    size.add_argument('--budget', type=int, default=4, help='k=min(160,budget*n+4)')
    size.add_argument('--top-k', type=int, help='fixed k in every state')
    args = cli.parse_args()
    if args.action == 'selfcheck':
        selfcheck()
        return
    req(HOME.resolve()==HOME and args.budget>0 and (args.top_k is None or args.top_k>0), 'path or budget')
    pr.WORK = OUT
    with f.exclusive(OUT):
        pr.available()
        if args.action == 'build':
            req(not args.models, 'only score accepts models')
            build()
        else:
            score(args.models, args.budget, args.top_k)


if __name__ == '__main__':
    main()
