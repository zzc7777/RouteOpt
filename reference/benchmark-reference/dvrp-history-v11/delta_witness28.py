"""Trace-only audit of old-first deduplication and two equal-budget quote orders."""
from collections import defaultdict
from itertools import islice, zip_longest
from math import isfinite
from types import FunctionType

from common28 import f, pr, req
import blocked_witness28 as blocked
import event_witness28 as base
from exchange26 import checker
from witness27 import pair
import run25
import test25


def optional(folder, name):
    path = folder/name
    return f.rows(path) if path.is_file() else []


def interleave(routes, original):
    left, right = [], []
    for b in routes:
        (left if b in original else right).append(b)
    for group in zip_longest(left, right):
        yield from (b for b in group if b is not None)


def quotes(folder, t, bank, original, x, cust, starts, cost, mix):
    """Reprice from the full queue on every call. Offered order precedes RMP sort."""
    if not mix:
        return base.reprice(folder, t, bank, x, cust, starts, cost)
    prices = defaultdict(dict)
    for r in optional(folder, 'directprices28.csv'):
        j, row, y = int(r['round']), int(r['row']), float(r['dual'])
        req(r['stage'] == t['stage'] and row not in prices[j] and isfinite(y),
            'duplicate or invalid price')
        prices[j][row] = y
    calls = int(t['calls'])
    req(0 <= calls <= 4 and (set(prices) == set(range(1, calls+1)) if bank else not prices),
        'wrong pricing rounds')
    sent = f.rows(folder/'offered25.csv')
    have = set()
    cap = min(160, 4*len(cust)+4)
    for turn, pi in sorted(prices.items()):
        req(pi.keys() == set(cust) | {-s for s in starts if s}, 'wrong price rows')

        def rc(b):
            k, q = b
            return cost(k, q)-sum(pi[c] for c in q)-pi.get(-k, 0.)

        valid = (b for b in bank if b not in have and rc(b) < -1.e-5)
        for b in islice(interleave(valid, original), cap):
            req(len(have) < len(sent), 'missing mixed quote')
            r = sent[len(have)]
            req(r['stage'] == t['stage'] and int(r['round']) == turn and pair(r) == b,
                'wrong alternation, queue order or round')
            k, q = b
            f.close(rc(b), r['rc'])
            f.close(pi.get(-k, 0.), r['vehicle'])
            for i, value in zip(q, r['prices'].split('|'), strict=True):
                f.close(pi[i], value)
            have.add(b)
    req(len(have) == len(sent) == int(t['offered']) and
        sum(x in q for _, q in have) == int(t['event28']), 'mixed quote count')
    return sent


def check_queue(folder, t, original, digest, x):
    """Hash the filtered raw CSV, retaining mother, score, all other fields and order."""
    path = folder/'variants25.csv'
    rows = f.rows(path)
    lines = path.read_bytes().splitlines(keepends=True)
    req(len(lines) == 1+len(rows), 'unexpected bank layout')
    inherited = [lines[0]]
    ordered = {}
    for r, raw in zip(rows, lines[1:], strict=True):
        b = pair(r)
        req(b not in ordered and int(r['fresh']) == int(x in b[1]) and
            r['stage'] == t['stage'] and not int(r['released']) and isfinite(float(r['value'])),
            'invalid or repeated candidate')
        ordered[b] = int(r['mother'])
        if b in original:
            inherited.append(raw)
    keep_hash = f.digest(b''.join(inherited))
    req(keep_hash == digest and [b for b in ordered if b in original] == list(original)
        and all(ordered[b] == original[b] for b in original), 'changed inherited queue or owner')
    rank = [(-float(r['value']), pair(r)) for r in rows]
    req(rank == sorted(rank) and len(ordered) == int(t['kept']) == int(t['variants'])
        and base.tag((i, k, q) for (k, q), i in ordered.items()) == int(t['bank28'])
        and len(ordered)-len(original) == int(t['novel28']), 'merged queue or novel count')
    return ordered


def rebuild(path, folder, env, t, parents, bank, original, x, starts, cust, depot, cost):
    # The blocked mask independently tests all vehicles and insertion positions.
    kept, error = blocked.masks(path, folder, env, t, parents, starts, cust, depot)
    traces = optional(folder, 'parents28.csv')
    edited = {}
    built = dict(original)
    for (i, k, q, pref), keep, r in zip(parents, kept, traces, strict=True):
        req((int(r['mother']), int(r['start']), r['old'], int(r['preferred']), r['kept'])
            == (i, k, base.text(q), pref, base.text(keep)), 'event source or mask changed')
        if q == keep:
            continue
        req(len(q) >= 2 and i not in edited and
            not any(isfinite(cost(s, q[:j]+(x,)+q[j:])) for j in range(len(q)+1)
                    for s in starts), 'direct insertion was possible')
        edited[i] = (k, q, pref, keep)
        if not keep:
            continue
        # Choose the cheapest preferred-feasible gap, then use the same gap
        # for the alternative vehicle. Compare tied costs to the recorded owner.
        choices = []
        for j in range(len(keep)+1):
            child = keep[:j]+(x,)+keep[j:]
            cars = sorted((s for s in starts if isfinite(cost(s, child))),
                          key=lambda s: (s != pref, cost(s, child), s))[:2]
            if cars:
                choices.append((cost(cars[0], child), [(s, child) for s in cars]))
        if choices:
            best = min(v for v, _ in choices)
            options = [bs for v, bs in choices if abs(v-best) < 1.e-8 and
                       all(bank.get(b) == built.get(b, i) for b in bs)]
            req(options, 'missing feasible child or replacement of an earlier owner')
            chosen = max(options, key=lambda bs: sum(bank[b] == i for b in bs))
            for b in chosen:
                built.setdefault(b, i)
    req(built == bank and len(edited) == int(t['ncut28']) and
        sum(not keep for _, _, _, keep in edited.values()) == int(t['skip28']),
        'wrong two-pass ownership, edits or skipped orders')
    return edited, error


def cases_for(key, arm, sent, bank, original, edited, t, x):
    rows = []
    for r in sent:
        b = pair(r)
        if b in original:
            continue
        i = bank[b]
        start, child = b
        req(i in edited and x in child and tuple(c for c in child if c != x) == edited[i][-1],
            'novel route not produced by its blocked parent')
        k, old, pref, keep = edited[i]
        rows.append(dict(key=key, arm=arm, stage=t['stage'], round=r['round'], mother=i,
                         preferred=pref, old_start=k, old=base.text(old), kept=base.text(keep),
                         new_customer=x, gap=child.index(x), start=start, child=base.text(child),
                         rc=r['rc'], not_in_insert=1, no_direct_any_start=1))
    req(len(rows) == int(t['changed28']) <= int(t['novel28']), 'non-novel changed count')
    return rows


def audit_group(key, path, archives, arms):
    # Keep the v8 and event checks intact. Scope the blocked mask to this audit.
    baseline = FunctionType(base.audit.__code__, dict(vars(base), masks=blocked.masks))
    ins, t0 = archives['insert']
    rows = f.rows(ins/'variants25.csv')
    original = {pair(r): int(r['mother']) for r in rows}
    digest = f.sha(ins/'variants25.csv')
    inputs, _, _ = baseline(key, path, ins, arms['insert'], t0, original)
    req(not any(int(t0[j]) for j in ('skip28', 'novel28', 'changed28', 'ncut28')),
        'unexpected insert modifications')
    src = optional(ins, 'parents28.csv')
    parents = [(i, s, q, int(r['preferred'])) for (i, s, q), r in zip(inputs, src, strict=True)]
    _, x, starts, cust, depot = test25.projected(path)
    cost = checker(starts, cust, depot)
    edit, t1 = archives['edit']
    mix, t2 = archives['mix']
    for name in ('variants25.csv', 'parents28.csv', 'mask28.bin'):
        a, b = edit/name, mix/name
        req(a.is_file() == b.is_file() and (not a.exists() or f.sha(a) == f.sha(b)),
            'edit/mix artifact mismatch: '+name)
    for field in ('net', 'bank28', 'input28', 'nsource28', 'ncut28', 'skip28', 'novel28'):
        req(t1[field] == t2[field], 'unequal neural generation: '+field)
    req(all(t0[j] == t1[j] for j in ('input28', 'nsource28', 'parents')), 'unequal source')
    banks = {arm: check_queue(d, t, original, digest, x) for arm, (d, t) in archives.items()}
    edited, err = rebuild(path, edit, arms['edit'], t1, parents, banks['edit'],
                          original, x, starts, cust, depot, cost)
    # Check every new physical key, even those never sent to the master.
    for (k, q), i in banks['edit'].items():
        if (k, q) not in original:
            req(i in edited and x in q and tuple(c for c in q if c != x) == edited[i][-1],
                'added route without a real modified blocked source')
    result, examples = [], []
    for arm in ('insert', 'edit', 'mix'):
        folder, t = archives[arm]
        bank = banks[arm]
        sent = (f.rows(ins/'offered25.csv') if arm == 'insert' else
                quotes(folder, t, bank, original, x, cust, starts, cost, arm == 'mix'))
        cases = cases_for(key, arm, sent, bank, original, edited, t, x)
        if not cases:
            req(f.sha(folder/'offered25.csv') == f.sha(ins/'offered25.csv') and
                t['quote_tag'] == t0['quote_tag'], 'changed quotes without an added column')
        req(0 <= int(t['skip28']) <= int(t['ncut28']) <= int(t['nsource28']) and
            int(t['novel28']) <= 2*(int(t['ncut28'])-int(t['skip28'])), 'repair budget')
        examples.extend(cases)
        result.append(dict(key=key, arm=arm, bank=len(bank), original=len(original),
                           insert_sha256=digest, bank_sha256=f.sha(folder/'variants25.csv'),
                           sources=t['nsource28'], cut=t['ncut28'], skip=t['skip28'],
                           novel=t['novel28'], submitted=len(sent), admitted=t['event28'],
                           changed=len(cases), blocked=len(cases), err=err if arm != 'insert' else 0.))
    return result, examples, bool(inputs)


def replay(home, plan, verify):
    arms = plan['arms']
    req(plan['kernel'] == 'delta' and set(arms) == {'A', 'insert', 'edit', 'mix'}
        and plan['passes'] == 1 and arms['insert']['HP_LIVE28'] == 'insert'
        and arms['edit']['HP_LIVE28'] == 'mask' and 'HP_MIX28' not in arms['edit']
        and arms['mix'] == dict(arms['edit'], HP_MIX28='1'), 'delta trace controls')
    sig = f.sha(home/'plan.json')
    rows, examples = [], []
    tested = False
    for p, keys, order in plan['schedule']:
        key, = keys
        req(p == 1 and len(order) == len(arms) and set(order) == set(arms), 'missing paired method')
        path, state = pr.snapshot(key, plan['states'][key])
        refs, archives = {}, {}
        for arm in order:
            if not verify:
                pr.available()
            env = arms[arm]
            folder, zs, _ = pr.trial(home/'witness'/key/arm, [key, arm], sig, path, env,
                                     'replay', verify)
            z, = zs
            t, = run25.method_check(folder, env, zs)
            f.inspect(z, state, env['HP_METHOD'], refs)
            req(z['status'] == 'Optimal', 'delta trace failed')
            if arm != 'A':
                test25.audit(path, folder, t)
                archives[arm] = folder, t
        summary, changed, has_input = audit_group(key, path, archives, arms)
        rows.extend(summary)
        examples.extend(changed)
        if not tested and has_input:
            base.fallback(home, key, path, sig, arms['edit'], state, refs, verify)
            for defect in ('pool', 'duals'):
                trial = home/'fallback'/defect/'trial'
                folder = trial/f.read(trial/'receipt.json')['folder']
                t, = f.rows(folder/'edits25.csv')
                req(not int(t['skip28']) and not int(t['novel28']), 'unexpected fallback repair')
            tested = True
        print('checked', key, flush=True)
    req(tested or not any(int(r['sources']) or int(r['bank']) for r in rows),
        'missing fallback check')
    f.publish(home/'delta.csv', f.table(rows), verify)
    empty = (b'key,arm,stage,round,mother,preferred,old_start,old,kept,new_customer,gap,'
             b'start,child,rc,not_in_insert,no_direct_any_start\r\n')
    f.publish(home/'delta_cases.csv', f.table(examples) if examples else empty, verify)
    for arm in ('insert', 'edit', 'mix'):
        print(arm, {k: sum(int(r[k]) for r in rows if r['arm'] == arm)
                    for k in ('sources', 'cut', 'skip', 'novel', 'submitted', 'admitted', 'changed')})
    print('max error', max(r['err'] for r in rows))
