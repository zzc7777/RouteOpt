"""Trace-only reconstruction of one-shot event edits. No target prices at inference."""
from common28 import D, F, Path, f, pr, req
from collections import defaultdict
from functools import lru_cache
from math import isfinite
from live_data28 import describe
from arrival_data28 import observe, place
from exchange26 import checker
from witness27 import pair, remove
import numpy as np
import policy27
import run25
import test25


def text(q):
    return '.'.join(map(str, q)) or '-'


def tag(rows):
    h = 0
    for parent, start, q in rows:
        for value in (parent+1, start, len(q), *q):
            h = ((h ^ value)*1099511628211) & ((1 << 64)-1)
    return h


def project(path, cust, x, vehicles):
    """Read the actual prior pool, then its dispatch. Group before trimming."""
    lines = path.read_text('ascii').splitlines()
    n, m, used, count = map(int, lines[0].split()[6:10])
    if not count:
        return []
    at = n+m+2
    attached = {int(a[1]): int(a[0]) for a in
                (line.split() for line in lines[n+2:at])}
    raw, size = test25.parents(path)
    req(size == count and len(raw) == count+used, 'prior pool dimensions')
    orders = {}
    for i, visits in enumerate(raw):
        plan = i >= count
        row = lines[at+i-count if plan else at+used+i].split()
        rc, wt, src = ((0., 1., int(row[0])) if plan else
                       (float(row[0]), float(row[1]), int(row[2])))
        req(x not in visits, 'new customer in prior pool')
        for v in visits:
            if v in cust:
                break
            src = attached.get(v, src)
        q = tuple(dict.fromkeys(v for v in visits if v in cust))
        if not q:
            continue
        best, preferred, low, high = orders.get(q, (-1, -1, 1.e12, 0.))
        if best < 0 or plan or wt > high or (wt == high and rc < low):
            best, preferred = i, src
        orders[q] = best, preferred, min(low, rc), max(high, wt)
    result = []
    for seq, (i, preferred, _, _) in orders.items():
        for j in range(len(seq)):
            q = seq[j:]
            valid = vehicles(q, preferred)
            if valid:
                result.append((i, valid[0], q, preferred))
                break
    return result


def masks(path, folder, env, t, parents, starts, cust, depot):
    graph = [(s, q) for i, s, q, _ in parents if len(q) >= 2]
    mode = env['HP_LIVE28']
    doc = folder/'mask28.bin'
    net = mode == 'mask' and bool(graph)
    req(mode in ('mask', 'insert') and int(t['nsource28']) == len(graph)
        and int(t['net']) == int(net) and doc.is_file() == net, 'event graph accounting')
    if not net:
        return [q for _, _, q, _ in parents], 0.
    (seq, off, car, x, d, leg, prev), ids, src = describe(path, graph)
    draft, shifted = place(seq, off, car, x, d, leg)
    m = len(draft)
    data = doc.read_bytes()
    req(len(data) == 8+4*m*(F+D) and tuple(np.frombuffer(data, '<i4', 2)) == (1, m),
        'not a single event mask')
    z = np.frombuffer(data, '<f4', m*F, 8).reshape(m, F)
    scored = np.frombuffer(data, '<f4', m*D, 8+4*m*F).reshape(m, D)
    y = np.r_[prev, np.zeros(len(src))]
    y[x] = d[0, x]+d[x, 0]
    v = np.array([(*depot[:2], 0., 0., depot[2], 0.), *(cust[i] for i in ids[1:])])
    o = np.array([starts[k] for k in src])
    ref = observe(draft, shifted, car, x, d, leg, prev, y, v, o)
    req(np.allclose(z, ref, rtol=1.e-5, atol=1.e-5), 'event observations')
    groups = [(0, j, k, draft[shifted[j]:shifted[j+1]]) for j, (k, _) in enumerate(graph)]
    model = policy27.params(Path(env['HP_LMODEL28']).read_bytes())
    expected = policy27.predict(model, groups, ref)
    req(np.allclose(scored, expected, rtol=.0002, atol=.0002), 'event inference')
    # The virtual x is context only. Preserve the actual sign if the independent
    # float forward pass differs by roundoff near zero.
    keep = iter(scored[draft != x, 0] >= 0.)
    result = [q if len(q) < 2 else tuple(c for c in q if next(keep))
              for _, _, q, _ in parents]
    req(next(keep, None) is None, 'unused event score')
    return result, float(np.max(np.abs(scored-expected)))


def reprice(folder, t, bank, x, cust, starts, cost):
    """Reconstruct actual submissions, including rounds without submissions."""
    rounds = int(t['calls'])
    path = folder/'directprices28.csv'
    prices = defaultdict(dict)
    for r in f.rows(path) if path.is_file() else ():
        j, row, y = int(r['round']), int(r['row']), float(r['dual'])
        req(r['stage'] == t['stage'] and row not in prices[j] and isfinite(y),
            'bad actual price row')
        prices[j][row] = y
    req(0 <= rounds <= 4 and (set(prices) == set(range(1, rounds+1)) if bank else not prices),
        'actual event prices')
    sent = f.rows(folder/'offered25.csv')
    have = set()
    cap = min(160, 4*len(cust)+4)
    cursor = 0
    for turn, pi in sorted(prices.items()):
        req(pi.keys() == set(cust) | {-k for k in starts if k}, 'wrong rows at quote')
        n = 0
        for k, q in bank:
            if (k, q) in have:
                continue
            rc = cost(k, q)-sum(pi[i] for i in q)-pi.get(-k, 0.)
            if rc >= -1.e-5:
                continue
            req(cursor < len(sent), 'missing event quote')
            r = sent[cursor]
            req(int(r['round']) == turn and r['stage'] == t['stage'] and pair(r) == (k, q),
                'event quote order')
            f.close(rc, r['rc'])
            f.close(pi.get(-k, 0.), r['vehicle'])
            for i, value in zip(q, r['prices'].split('|'), strict=True):
                f.close(pi[i], value)
            cursor += 1
            have.add((k, q))
            n += 1
            if n == cap:
                break
    req(len(sent) == cursor == int(t['offered']) and
        int(t['event28']) == sum(x in q for k, q in have), 'event submission count')
    return sent


def audit(key, path, folder, env, t, control):
    _, x, starts, cust, depot = test25.projected(path)
    cost = checker(starts, cust, depot)

    @lru_cache(maxsize=40000)
    def vehicles(q, preferred):
        valid = (k for k in starts if isfinite(cost(k, q)))
        return sorted(valid, key=lambda k: (k != preferred, cost(k, q), k))[:2]

    def gaps(q):
        for j in range(len(q)+1):
            yield q[:j]+(x,)+q[j:]

    parents = project(path, cust, x, vehicles)
    source = folder/'parents28.csv'
    logs = f.rows(source) if source.is_file() else []
    kept, error = masks(path, folder, env, t, parents, starts, cust, depot)
    inputs = []
    edited = {}
    for (i, k, q, pref), keep, r in zip(parents, kept, logs, strict=True):
        req((int(r['mother']), int(r['start']), r['old'], int(r['preferred']), r['kept'])
            == (i, k, text(q), pref, text(keep)), 'wrong parent, anchor, projection or mask')
        inputs.append((i, k, q))
        if keep != q:
            edited[i] = (q, keep, k, pref)
    req(tag(inputs) == int(t['input28']) and int(t['ncut28']) == len(edited)
        and not int(t['derived']), 'event source count')
    variants = f.rows(folder/'variants25.csv')
    bank = {pair(r): int(r['mother']) for r in variants}
    req(len(bank) == len(variants) == int(t['variants']) and
        tag((i, k, q) for (k, q), i in bank.items()) == int(t['bank28']), 'bank identity')
    rank = [(-float(r['value']), pair(r)) for r in variants]
    req(rank == sorted(rank) and all(int(r['fresh']) == int(x in pair(r)[1])
                                     for r in variants), 'event queue order')
    # Verify the complete candidate pool. Two ties can differ in the last
    # floating point bit when distances are accumulated in reverse order.
    built = {}
    for (i, k, q, pref), keep in zip(parents, kept, strict=True):
        if len(q) >= 2:
            for s in vehicles(q, pref):
                built.setdefault((s, q), i)
        if not keep:
            continue
        choices = []
        for route in gaps(keep):
            cars = vehicles(route, pref)
            if cars:
                choices.append((cost(cars[0], route), [(s, route) for s in cars]))
        if choices:
            best = min(v for v, _ in choices)
            tied = [routes for v, routes in choices if abs(v-best) < 1.e-8]
            possible = [routes for routes in tied
                        if all(bank.get(b) == built.get(b, i) for b in routes)]
            req(possible, 'missing lowest feasible insertion')
            chosen = max(possible, key=lambda routes: sum(bank[b] == i for b in routes))
            for b in chosen:
                built.setdefault(b, i)
    req(bank == built, 'unexpected child, start, gap or duplicate owner')
    sent = reprice(folder, t, bank, x, cust, starts, cost)
    cases = []
    for r in sent:
        b = pair(r)
        s, child = b
        i = bank[b]
        if x not in child or i not in edited:
            continue
        q, survivor, k, pref = edited[i]
        # A failed preferred insertion need not mean no other vehicle works.
        feasible = {u for route in gaps(q) for u in starts if isfinite(cost(u, route))}
        cases.append(dict(key=key, stage=t['stage'], round=r['round'], mother=i,
                          preferred=pref, old_start=k, old=text(q), kept=text(survivor),
                          new_customer=x, gap=child.index(x), start=s, child=text(child),
                          rc=r['rc'], not_in_history=int(b not in control),
                          no_direct_same_start=int(s not in feasible),
                          no_direct_any_start=int(not feasible)))
    req(len(cases) == int(t['changed28']), 'changed quote count')
    return inputs, cases, error


def fallback(home, key, path, sig, env, state, refs, verify):
    for defect in ('pool', 'duals'):
        directory = home/'fallback'/defect
        f.publish(directory/'input.dat', remove(path, defect), verify)
        if not verify:
            pr.available()
        d, zs, _ = pr.trial(directory/'trial', [key, 'edit', defect], sig, directory/'input.dat',
                           env, 'replay', verify)
        t, = run25.method_check(d, env, zs)
        f.inspect(zs[0], state, env['HP_METHOD'], refs)
        req(zs[0]['status'] == 'Optimal' and not any(int(t[v]) for v in
            ('calls', 'kept', 'net', 'derived', 'offered', 'nsource28', 'ncut28',
             'event28', 'changed28')) and not (d/'mask28.bin').exists(),
            'event editor failed to abstain on missing '+defect)


def replay(home, plan, verify):
    arms = plan['arms']
    req(plan['kernel'] == 'event' and set(arms) == {'A', 'history', 'insert', 'edit'}
        and arms['edit']['HP_LIVE28'] == 'mask' and arms['insert']['HP_LIVE28'] == 'insert'
        and plan['passes'] == 1, 'event trace controls')
    sig = f.sha(home/'plan.json')
    rows, examples = [], []
    tested = False
    for _, keys, order in plan['schedule']:
        key, = keys
        path, state = pr.snapshot(key, plan['states'][key])
        refs = {}
        archives = {}
        for m in order:
            if not verify:
                pr.available()
            env = arms[m]
            folder, zs, _ = pr.trial(home/'witness'/key/m, [key, m], sig, path, env, 'replay', verify)
            z, = zs
            t, = run25.method_check(folder, env, zs)
            f.inspect(z, state, env['HP_METHOD'], refs)
            req(z['status'] == 'Optimal', 'event trace failed')
            if m != 'A':
                test25.audit(path, folder, t)
                archives[m] = folder, t
        hist, _ = archives['history']
        ins, _ = archives['insert']
        for fn in ('variants25.csv', 'offered25.csv'):
            req(f.sha(hist/fn) == f.sha(ins/fn), 'insert differs from history: '+fn)
        control = set(map(pair, f.rows(hist/'variants25.csv')))
        actual = {}
        for m in ('insert', 'edit'):
            folder, t = archives[m]
            inputs, cases, error = audit(key, path, folder, arms[m], t, control)
            actual[m] = inputs
            examples.extend(cases)
            rows.append(dict(key=key, arm=m, bank=t['kept'], submitted=t['offered'],
                             sources=t['nsource28'], cut=t['ncut28'], admitted=t['event28'],
                             changed=len(cases), novel=sum(r['not_in_history'] for r in cases),
                             blocked=sum(r['no_direct_any_start'] for r in cases), err=error))
        req(actual['insert'] == actual['edit'], 'changed parent sequence')
        if not tested and actual['edit']:
            fallback(home, key, path, sig, arms['edit'], state, refs, verify)
            tested = True
        print('checked', key, flush=True)
    req(tested, 'no event source for fallback check')
    f.publish(home/'event.csv', f.table(rows), verify)
    f.publish(home/'event_cases.csv', f.table(examples) if examples else b'', verify)
    for arm in ('insert', 'edit'):
        print(arm, {k: sum(int(r[k]) for r in rows if r['arm'] == arm)
                    for k in ('sources', 'cut', 'submitted', 'admitted', 'changed', 'novel', 'blocked')})
    print('max error', max(r['err'] for r in rows))
