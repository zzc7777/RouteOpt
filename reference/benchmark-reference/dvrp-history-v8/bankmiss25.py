"""Mine useful, missing ordered repairs on the grow2 training split only.

  python -B -u bankmiss25.py build
  python -B bankmiss25.py selfcheck

This is an offline teacher. No prices or future events are supplied to the
online model. Its comparator is the finite all-repairs LP in bankteach25.
"""
from collections import Counter
import argparse
import os
from pathlib import Path
import sys

if __name__ == '__main__':
    sys.dont_write_bytecode = True
    for key in ('OMP_NUM_THREADS', 'MKL_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'NUMEXPR_NUM_THREADS'):
        os.environ[key] = '1'

import numpy as np
import bankteach25 as bank
from bankteach25 import N, OUT, PINS, f, pr, req

SOURCE = Path(__file__).resolve()
HOME = OUT/'supervision/miss1'
GROW2 = 'cee397f2df0a60e337bd036e9c193457bed914634d26b90b12201030e1990c85'
BUDGETS = (1, 4)


def _provenance():
    model = SOURCE.parent/'models/grow2'
    if not model.is_dir():
        model = OUT/'training/grow2'
    fit = f.read(model/'fit.json')
    bank._check_manifest(fit['manifest'])
    req(fit['name']=='grow2' and fit['model']==GROW2==f.sha(model/'policy.txt'), 'wrong seed policy')
    record = bank.HOME/'record.json'
    info = f.read(record)
    bank._check_manifest(info)
    req(info['source']==f.sha(bank.SOURCE) and info['targets']==f.sha(bank.HOME/'targets.bin'),
        'changed full LP labels')
    return dict(**PINS, source=f.sha(SOURCE), grow2=GROW2, fit=f.sha(model/'fit.json'),
                bank=info['source'], targets=info['targets'], bank_record=f.sha(record))


def read_misses(manifest):
    """Return one writable <f4 weight per edit, without importing SciPy or torch."""
    bank._check_manifest(manifest)
    req(HOME.resolve()==HOME, 'redirected supervision')
    meta = f.read(HOME/'record.json')
    req(all(meta[k]==v for k,v in _provenance().items()), 'miss teacher provenance')
    raw = (HOME/'misses.bin').read_bytes()
    req(meta['misses']==f.digest(raw) and meta['dtype']=='<f4' and meta['shape']==[N]
        and meta['budgets']==list(BUDGETS) and len(raw)==4*N, 'miss vector mismatch')
    weights = np.frombuffer(raw, dtype='<f4')
    req(np.isfinite(weights).all() and weights.min()>=0 and weights.max()<=1, 'invalid miss weights')
    pos = 0
    cases = f.read(bank.HOME/'record.json')['cases']
    req(len(cases)==len(meta['cases'])==505, 'incomplete supervision')
    for full, row in zip(cases, meta['cases']):
        req(full['key']==row['key'] and full['offset']==pos and len(row['runs'])==len(BUDGETS),
            'misaligned cases')
        end = pos+full['actions']
        expected = sum(r['status']=='miss' for r in row['runs'])/len(BUDGETS)
        req(abs(weights[pos:end].sum(dtype=float)-expected)<=1.e-6, 'wrong case mass')
        pos = end
    req(pos==N, 'truncated supervision')
    return weights.copy()


def _select(predict, x, edits, plan):
    # Singletons and empty returns are already in the base. Stay inside the bank
    # even if an inherited multistop route has no exact (vehicle, order) match.
    prior = {(k, q) for k, q in plan if len(q)>1}
    projected = [j for j, route in enumerate(edits) if route in prior]
    missing = len(prior)-len(projected)
    order = []
    if edits:
        scores = predict(x, edits)
        req(scores.shape==(len(edits),) and np.isfinite(scores).all(), 'bad grow2 scores')
        order = sorted((j for j, route in enumerate(edits) if route not in prior),
                       key=lambda j:(-scores[j], edits[j]))
    return projected, order, missing


def _weights(rc, gap):
    # Degenerate prices can expose negative edits even after reaching the
    # full bank optimum. Do not train the model to chase that arbitrary dual.
    req(np.isfinite(rc).all() and np.isfinite(gap) and gap>=-bank.TOL, 'invalid restricted prices')
    neg = rc < bank.NEG
    n = int(neg.sum())
    w = np.zeros_like(rc, dtype=float)
    if gap<=bank.TOL:
        return w, 'complete', n
    if not n:
        return w, 'below_threshold', 0
    strength = np.sqrt(-rc[neg])
    w[neg] = .5/n + .5*strength/strength.sum()
    return w, 'miss', n


def _budget(a, costs, base, optimum, support, selected):
    # Sort by export row after selecting so only column membership varies.
    sel = np.sort(np.asarray(selected, dtype=int))
    cols = np.r_[np.arange(base), base+sel]
    result = bank._solve(a[:,cols], costs[cols], allow_infeasible=True)
    if result is None:
        return np.zeros(len(support)), dict(selected=len(sel), status='infeasible')
    value, _, dual, _ = result
    rc = costs[base:] - a[:,base:].T @ dual
    req(len(rc)==len(support) and np.all(rc[sel]>=-bank.TOL), 'negative selected edit')
    gap = value-optimum
    # All base columns are present. The full-bank primal and this dual imply
    # gap <= sum_j lambda_j max(0,-rc_j), allowing float32 storage roundoff.
    upper = float(support @ np.maximum(-rc, 0.))
    req(gap<=upper*(1.+2.e-6)+bank.TOL*(a.shape[0]+1), 'inconsistent full-bank support')
    w, status, n = _weights(rc, gap)
    return w, dict(selected=len(sel), status=status, negative=n, gap=max(0.,gap))


def build():
    if (HOME/'record.json').is_file():
        read_misses(PINS)
        print('Existing verified misses:', HOME/'misses.bin')
        return
    import scipy
    import rankcheck25 as rank
    pins = _provenance()
    fit, predict = rank.load('grow2')
    req(fit['model']==pins['grow2'], 'wrong grow2')
    targets = bank.read_targets(fit['manifest'])
    full = f.read(bank.HOME/'record.json')['cases']
    index = rank.prior.LAB/'active/manifest.json'
    req(f.sha(index)==rank.prior.PIN, 'changed training index')
    inputs = {r['block']:r['input'] for r in f.read(index)}
    weights = np.zeros(N, dtype='<f4')
    cases = []
    stats = {str(b):Counter(miss=0, complete=0, infeasible=0, below_threshold=0) for b in BUDGETS}
    for i, key, inner, offset, starts, customers, depot, edits, x in bank._states():
        row = full[i]
        req(row['offset']==offset and row['actions']==len(edits) and row['key']==key
            and row['inner']==inner, 'wrong bank row')
        path = rank.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        req(f.sha(path)==inputs[key], 'changed training snapshot')
        plan = rank.prior.projected(path)[0]
        projected, order, outside = _select(predict, x, edits, plan)
        a, costs, base = bank._matrix(starts, customers, depot, edits, x)
        req(base==row['base'], 'changed initial routes')
        section = slice(offset, offset+len(edits))
        support = targets[section,0].astype(float)
        runs = []
        for b in BUDGETS:
            cap = min(160, b*len(customers)+4)
            w, run = _budget(a, costs, base, row['value'], support, projected+order[:cap])
            weights[section] += w/len(BUDGETS)
            runs.append(dict(b=b, k=cap, **run))
            counts = stats[str(b)]
            counts[run['status']] += 1
            counts['complete_with_negative'] += int(run['status']=='complete' and run['negative']>0)
            counts['negative_given_mass'] += int((w>0).sum())
        cases.append(dict(key=key, inner=inner, projected=len(projected), outside=outside, runs=runs))
        if (i+1)%50==0 or i==504:
            print('Miss supervision', i+1, '/ 505', stats, flush=True)
    req(len(cases)==len(full)==505 and _provenance()==pins, 'missing states or changed teacher')
    raw = weights.tobytes()
    record = dict(**pins, misses=f.digest(raw), dtype='<f4', shape=[N], positive=int((weights>0).sum()),
                  budgets=list(BUDGETS), cases=cases, stats=stats, teacher_index=rank.prior.PIN,
                  scipy=scipy.__version__, numpy=np.__version__, python=sys.version, options=bank.OPTIONS,
                  negative_threshold=bank.NEG, gap_threshold=bank.TOL,
                  scope='training only; base + in-bank projected plan + top min(160,b*n+4) distinct extra edits',
                  weight='mean of two budgets; half uniform and half proportional to sqrt(-rc) on misses')
    f.publish(HOME/'misses.bin', raw)
    f.publish(HOME/'record.json', f.encoded(record))
    read_misses(PINS)
    print('Verified', HOME, 'positive', record['positive'], 'outside', sum(r['outside'] for r in cases),
          'SHA', record['misses'], flush=True)


def selfcheck():
    rows = [(2,(3,4)), (0,(2,4)), (0,(4,2))]
    plan = [(0,(1,)), (2,(3,4)), (0,(3,4))]
    choose = lambda x,r:np.array([2.,1.,1.])
    req(_select(choose, None, rows, plan)==([0],[1,2],1), 'projection and stable order')
    rc = np.array([.1, -1., -9., 0.])
    w, status, n = _weights(rc, 1.)
    req(status=='miss' and n==2 and np.allclose(w,[0.,.375,.625,0.]), 'negative weights')
    for gap, price, state in [(0.,rc,'complete'), (1.e-5,rc*1.e-7,'below_threshold')]:
        w, status, _ = _weights(price, gap)
        req(not w.any() and status==state, 'zero case')
    print('In-memory projection, ordering, normalization and zero-mass checks passed')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', choices=('build','selfcheck'))
    args = cli.parse_args()
    if args.action=='selfcheck':
        selfcheck()
    else:
        req(HOME.resolve()==HOME, 'redirected supervision')
        pr.WORK = OUT
        with f.exclusive(OUT):
            pr.available()
            build()
