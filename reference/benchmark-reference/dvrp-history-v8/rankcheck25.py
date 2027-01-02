"""Offline ranking on the six inner model-selection parents only. No solving.

LP targets are simple positive columns with at least two stops, including
their current start. "Changed" means missing from BOTH original prior plan
and prior column pool as a (start, sequence) pair. "Insert" contains x.
The first-price screen uses the first valid cold, unboxed cost LP. The rule
and network scores are reconstructed from float32 exports. Near ties can vary.
"""
import argparse
import collections
import itertools
import sys

sys.dont_write_bytecode = True
from train25 import F, H, INNER, HERE, OUT, f, np, pr, prior, req


def load(name):
    home = HERE/'models'/pr.checked(name)
    if not home.is_dir():
        home = OUT/'training'/name
    fit = f.read(home/'fit.json')
    path = home/'policy.txt'
    req(set(fit['inner']) == INNER and fit['teacher_index'] == prior.PIN and
        fit['model'] == f.sha(path) and fit['name'] == name, 'model provenance')
    header, *rows = path.read_text('ascii').splitlines()
    if header in (f'INCIDENCE25 {F} {H}',f'CHOICE25 {F} {H}'):
        from policy_check25 import evaluate
        return fit, lambda x,routes:evaluate(path,x,routes)
    req(header == f'COLUMN25 {F} {H}', 'unsupported architecture')
    w, b, q, joint, bias, head = [np.fromstring(r, dtype=np.float32, sep=' ') for r in rows]

    def score(x):
        h = np.maximum(0, x @ w.reshape(H, F).T + b)
        a = h @ q
        weights = np.exp(a-a.max())
        context = (weights @ h) / weights.sum()
        j = joint.reshape(H, 2*H)
        return np.maximum(0, h @ j[:, :H].T + (bias + j[:, H:] @ context)) @ head

    return fit, lambda x,routes:score(x)


def states(fit):
    m = fit['manifest']
    possible = [p.parent for p in (OUT/'actions').glob('*/dump.json') if f.read(p)==m]
    req(len(possible)==1,'need one original training dump')
    home = possible[0]
    dest = home/m['where']
    for path, key in [(home/'examples.json', 'inputs'), (dest/'features.bin', 'features'),
                      (dest/'edits.txt', 'edits')]:
        req(f.sha(path) == m[key], 'inconsistent training export')
    data = f.read(home/'examples.json')
    x = np.memmap(dest/'features.bin', mode='r', dtype=np.float32).reshape(-1, F)
    end = count = 0
    with (dest/'edits.txt').open('rt', encoding='ascii') as src:
        for i, lines in itertools.groupby(src, key=lambda l: int(l.split(' ', 1)[0])):
            start = end
            parent, key, sig, fresh, hashes = data[i]
            if parent not in INNER:
                end += sum(1 for _ in lines)
                continue
            req(pr.SPLIT[parent] == 'train' and key.split('_')[0] == parent, 'train only')
            routes = [(int(k), tuple(map(int, q.split('.')))) for _, k, q in
                      (line.split() for line in lines)]
            end += len(routes)
            req(len(set(routes)) == len(routes), 'duplicate candidate')
            count += 1
            yield key, sig, fresh, hashes, routes, x[start:end]
    req(end == len(x) and count == fit['valid_n'], 'unexpected inner groups')


def labels(key, sig, fresh, hashes, routes, x):
    path = prior.LAB/'inputs'/(key+'.dat')
    home = prior.LAB/'teach'/key
    record = f.read(home/'record.json')
    d = home/record['folder']
    req(f.sha(path) == sig and record['split'] == 'train' and record['block'] == key and
        all(f.sha(d/k) == hashes[k] for k in ('target17.txt', 'prices.csv')), 'teacher')
    plan, event, starts, cust, depot = prior.projected(path)
    req(event == fresh, 'event mismatch')
    lines = path.read_text('ascii').splitlines()
    n, m, p, k = map(int, lines[0].split()[6:10])
    old = set()
    for j, line in enumerate(lines[n+m+2:n+m+2+p+k]):
        s, _, *r = map(int, line.split()[0 if j < p else 2:])
        old.add((s, tuple(r)))
    active = set()
    for line in (d/'target17.txt').read_text('ascii').splitlines()[1:]:
        w, start, *ids = line.split()
        if float(w) > 1.e-6 and len(set(ids)) == len(ids):
            active.add((int(start), tuple(map(int, ids))))
    cost = np.round(x[:, 10].astype(float)*200, 1)

    def rc(y, u):
        return cost - np.array([u.get(s, 0.)+sum(y[j] for j in r) for s, r in routes])

    gap = rc(*prior.end_prices(d, active, starts, cust, depot))
    req(gap.min() >= -2.e-4, 'terminal dual inconsistent')
    _, y, u = prior.potential_admissions((None, key, path, None, None, None))
    negative = (rc(y, u) < -1.e-5) & [r not in plan for r in routes]
    target = {r for r in active if len(r[1]) >= 2}
    new = np.array([fresh in r for s, r in routes])
    lp = np.array([r in target for r in routes])
    metrics = np.column_stack((lp & new, lp, gap < 1.e-4, [r not in old for r in routes], new))
    counts = sum(fresh in r for s, r in target), len(target), len(target.intersection(plan))
    return min(160, 4*n+4), negative, metrics, counts


def rule(x):
    # Invert the exported normalizations. Distances use one decimal.
    a = x.astype(float)
    return (-50*a[:, 3] - np.round(50*a[:, 12], 1) - 2*(1-a[:, 5])
            + .04*a[:, 4] + 20*a[:, 1]).astype(np.float32)


def main(names, mixes=False,per_customer=4,congested=False):
    models = {'rule': lambda x,routes:rule(x)}
    ref = None
    for name in names:
        fit, models[name] = load(name)
        ref = ref or fit
        req(all(ref['manifest'][k]==fit['manifest'][k]for k in ('inputs','features','edits')),
            'different action sets')
    totals = collections.defaultdict(lambda: np.zeros(6, dtype=np.int64))
    denom = np.zeros(3, dtype=np.int64)
    ns=0
    for key, sig, fresh, hashes, routes, x in states(ref):
        cap, negative, metrics, counts = labels(key, sig, fresh, hashes, routes, x)
        n=round(float(x[0,34])*60)
        req(n>0 and cap==min(160,4*n+4),'current demand size')
        if congested and negative.sum()<=cap:continue
        cap=min(160,per_customer*n+4)
        ns+=1
        denom += counts
        ranks = {}
        for name, predict in models.items():
            scores = predict(x,routes)
            ranks[name] = sorted(range(len(routes)), key=lambda j: (-scores[j], routes[j]))
        for mode, eligible in [('all', np.ones(len(routes), bool)), ('negative', negative)]:
            take = {'available': np.flatnonzero(eligible)}
            for name, order in ranks.items():
                take[name] = [i for i in order if eligible[i]][:cap]
            if mode=='negative' and len(take['available']) > cap:
                req((x[take['rule'], 3] < 4).all(), 'clipped old price at cutoff')
            if mixes and mode == 'negative':
                # Match each model's new-customer quota with the rule's ranking.
                # This diagnoses composition and is not an independent baseline.
                a, b = [[j for j in ranks['rule'] if eligible[j] and metrics[j, 4] == fresh]
                        for fresh in (True, False)]
                budget = len(take['rule'])
                quotas = {'rule20': round(.20*budget)}
                quotas.update({'rule+quota_'+m: int(metrics[take[m], 4].sum()) for m in names})
                for label, goal in quotas.items():
                    k = max(budget-len(b), min(len(a), goal))
                    take[label] = a[:k]+b[:budget-k]
            for name, idx in take.items():
                totals[mode, name] += np.r_[len(idx), metrics[idx].sum(axis=0)]
    print('Inner validation only.', ns, 'of',ref['valid_n'],'states with candidates. LP new/all/in projected plan', *denom)
    print('screen method count LP_new LP_all tight changed inserted | LP_new% LP_all% eligible_LP% tight% changed% inserted%')
    for (mode, name), row in totals.items():
        n, new, hits, tight, changed, inserted = row
        available = totals[mode, 'available'][2]
        ratios = new/denom[0], hits/denom[1], hits/available, tight/n, changed/n, inserted/n
        print(mode, name, *row, '|', *(f'{v:.2%}' for v in ratios))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('models', nargs='*', default=['edit1', 'path1'])
    cli.add_argument('--mixes', action='store_true', help='also test a 20%% quota and model-matched quotas')
    cli.add_argument('--budget',type=int,choices=range(1,17),default=4)
    cli.add_argument('--congested',action='store_true',help='compare budgets on one cohort with more than min(160,4n+4) eligible edits')
    args = cli.parse_args()
    main(args.models, args.mixes,args.budget,args.congested)
