"""Audit complete projected rosters and subsequent pricing on one shared repair bank."""
from collections import defaultdict
from itertools import islice
from math import isfinite
from types import FunctionType

from common28 import f, pr, req
from exchange26 import checker
from witness27 import pair
import blocked_witness28 as blocked
import delta_witness28 as delta
import event_witness28 as base
import run25
import test25


def complete(path, plan, x, starts, cust, cost):
    """Independently insert x in the old dispatch, including an extra depot trip."""
    lines = path.read_text('ascii').splitlines()
    n, m, used, pool, duals = map(int, lines[0].split()[6:11])
    if n < 2 or not pool:
        return []
    pos = n+m+2+used+pool
    old = {int(i): float(y) for i, y in (s.split() for s in lines[pos:pos+duals])}
    if not all(i in old and isfinite(old[i]) for i in cust if i != x):
        return []
    if (len({int(line.split()[1]) for line in lines[n+2:n+2+m]}) != m or
            sorted(k for k, _ in plan if k) != sorted(set(starts)-{0}) or
            sorted(i for _, q in plan for i in q) != sorted(set(cust)-{x}) or
            not all(isfinite(cost(k, q)) for k, q in plan)):
        return []
    # Resolve equal detours in dispatch order, then gap order. A fresh depot
    # vehicle is considered last, and needs a strict improvement to replace it.
    best = float('inf')
    result = []
    for row, (k, q) in enumerate(plan):
        for gap in range(len(q)+1):
            child = q[:gap]+(x,)+q[gap:]
            delta_cost = cost(k, child)-cost(k, q)
            if delta_cost < best-1.e-8:
                result = [*plan[:row], (k, child), *plan[row+1:]]
                best = delta_cost
    if cost(0, (x,)) < best-1.e-8:
        result = [*plan, (0, (x,))]
    return result


def check_roster(folder, t, expected, starts, cust, cost):
    file = folder/'roster28.txt'
    got = []
    if file.is_file():
        for line in file.read_text('ascii').splitlines():
            k, *q = map(int, line.split())
            got.append((k, tuple(q)))
    extra = sorted((k, q) for k, q in expected if len(q) >= 2)
    req(got == (expected if extra else []), 'not the projected least-detour dispatch')
    req(len(extra) == int(t['roster28']) <= len(cust)//2 and
        base.tag((0, k, q) for k, q in extra) == int(t['rostertag28']),
        'initial multistop count or physical insertion order')
    req(not any(int(t[j]) for j in ('seed_base', 'seed_extra', 'starter_tag', 'set_basis',
        'confirmed', 'derived')), 'unexpected warm basis, bound or secondary edits')
    if got:
        req(sorted(i for _, q in got for i in q) == sorted(cust) and
            sorted(k for k, _ in got if k) == sorted(set(starts)-{0}) and
            all((k or q) and isfinite(cost(k, q)) for k, q in got),
            'invalid physical coverage or start')
        # Default RMP columns are feasible empty returns and feasible singletons.
        default = {(k, ()) for k in starts if k and isfinite(cost(k, ()))}
        default.update((k, (i,)) for i in cust for k in starts if isfinite(cost(k, (i,))))
        z, = f.rows(folder/'stages.csv')
        req(set(got) <= default | set(extra) and len(default)+len(extra) == int(z['init_cols']),
            'wrong initial RMP size or incomplete default coverage')
    return set(extra)


def prices(folder, t, bank, original, x, cust, starts, cost, have, mixed):
    """The roster is in the master but does not consume a priced round or slot."""
    dual = defaultdict(dict)
    for r in delta.optional(folder, 'directprices28.csv'):
        turn, i, pi = int(r['round']), int(r['row']), float(r['dual'])
        req(r['stage'] == t['stage'] and i not in dual[turn] and isfinite(pi), 'invalid price row')
        dual[turn][i] = pi
    calls = int(t['calls'])
    req(0 <= calls <= 4 and (set(dual) == set(range(1, calls+1)) if bank else not dual),
        'wrong pricing rounds')
    cap = min(160, 4*len(cust)+4)
    seen = set(have)
    sent = f.rows(folder/'offered25.csv')
    cursor = 0
    for turn, pi in sorted(dual.items()):
        req(pi.keys() == set(cust) | {-k for k in starts if k}, 'incomplete current dual')

        def rc(b):
            k, q = b
            return cost(k, q)-sum(pi[i] for i in q)-pi.get(-k, 0.)

        valid = (b for b in bank if b not in seen and rc(b) < -1.e-5)
        queue = delta.interleave(valid, original) if mixed else valid
        for b in islice(queue, cap):
            req(cursor < len(sent), 'missing negative column')
            r = sent[cursor]
            req(int(r['round']) == turn and r['stage'] == t['stage'] and
                pair(r) == b and b not in seen, 'roster collision or wrong quote order')
            k, q = b
            f.close(rc(b), r['rc'])
            f.close(pi.get(-k, 0.), r['vehicle'])
            for i, value in zip(q, r['prices'].split('|'), strict=True):
                f.close(pi[i], value)
            cursor += 1
            seen.add(b)
    req(len(sent) == cursor == int(t['offered']) and
        sum(x in pair(r)[1] for r in sent) == int(t['event28']), 'priced submission counters')
    return sent


def audit_group(key, path, archives, arms):
    plan, x, starts, cust, depot = test25.projected(path)
    cost = checker(starts, cust, depot)
    roster = complete(path, plan, x, starts, cust, cost)
    active = {arm: check_roster(d, t, roster if arm != 'mix' else [], starts, cust, cost)
              for arm, (d, t) in archives.items()}
    req(active['insert'] == active['edit'] and not active['mix'], 'unequal dispatch controls')

    def plain(folder, t, bank, x, cust, starts, cost):
        return prices(folder, t, bank, bank, x, cust, starts, cost, active['insert'], False)

    # Only replace these hooks locally. The original event replay validates
    # the baseline projection, ordered dispatch sources and complete bank.
    control = FunctionType(base.audit.__code__, dict(vars(base), masks=blocked.masks, reprice=plain))
    ins, t0 = archives['insert']
    original = {pair(r): int(r['mother']) for r in f.rows(ins/'variants25.csv')}
    digest = f.sha(ins/'variants25.csv')
    inputs, _, _ = control(key, path, ins, arms['insert'], t0, original)
    req(not any(int(t0[k]) for k in ('skip28', 'novel28', 'changed28', 'ncut28')),
        'unexpected insert modification')
    src = delta.optional(ins, 'parents28.csv')
    parents = [(i, k, q, int(r['preferred'])) for (i, k, q), r in zip(inputs, src, strict=True)]
    edit, t1 = archives['edit']
    mix, t2 = archives['mix']
    for name in ('variants25.csv', 'parents28.csv', 'mask28.bin'):
        a, b = edit/name, mix/name
        req(a.is_file() == b.is_file() and (not a.exists() or f.sha(a) == f.sha(b)),
            'generation differs between edit and mix: '+name)
    for field in ('net', 'bank28', 'input28', 'nsource28', 'ncut28', 'skip28', 'novel28'):
        req(t1[field] == t2[field], 'different graph or edit bank: '+field)
    req(all(t0[j] == t1[j] for j in ('input28', 'nsource28', 'parents')), 'source mismatch')
    banks = {a: delta.check_queue(d, t, original, digest, x) for a, (d, t) in archives.items()}
    edited, err = delta.rebuild(path, edit, arms['edit'], t1, parents, banks['edit'],
                                original, x, starts, cust, depot, cost)
    for b, i in banks['edit'].items():
        if b not in original:
            req(i in edited and x in b[1] and tuple(v for v in b[1] if v != x) == edited[i][-1],
                'untraceable new physical key')

    summary, examples = [], []
    for arm in ('insert', 'edit', 'mix'):
        folder, t = archives[arm]
        bank = banks[arm]
        head = active[arm]
        if arm == 'insert':
            sent = f.rows(folder/'offered25.csv')  # verified in plain()
        elif arm == 'edit':
            sent = prices(folder, t, bank, original, x, cust, starts, cost, head, True)
        else:
            sent = delta.quotes(folder, t, bank, original, x, cust, starts, cost, True)
        cases = delta.cases_for(key, arm, sent, bank, original, edited, t, x)
        req(head.isdisjoint(map(pair, sent)) and
            0 <= int(t['skip28']) <= int(t['ncut28']) <= int(t['nsource28']) and
            int(t['novel28']) <= 2*(int(t['ncut28'])-int(t['skip28'])), 'invalid roster or budget')
        if not cases and head == active['insert']:
            req(f.sha(folder/'offered25.csv') == f.sha(ins/'offered25.csv') and
                t['quote_tag'] == t0['quote_tag'], 'changed quotes in absence of new columns')
        examples.extend(cases)
        summary.append(dict(key=key, arm=arm, bank=len(bank), original=len(original),
                            insert_sha256=digest, bank_sha256=f.sha(folder/'variants25.csv'),
                            roster=len(head), roster_in_bank=len(head.intersection(bank)),
                            roster_with_x=sum(x in q for k, q in head),
                            sources=t['nsource28'], cut=t['ncut28'], skip=t['skip28'],
                            novel=t['novel28'], submitted=len(sent), admitted=t['event28'],
                            changed=len(cases), err=err if arm != 'insert' else 0.))
    return summary, examples, bool(inputs)


def replay(home, plan, verify):
    arms = plan['arms']
    req(plan['kernel'] == 'roster' and set(arms) == {'A', 'insert', 'edit', 'mix'}
        and plan['passes'] == 1 and arms['insert']['HP_LIVE28'] == 'insert'
        and 'HP_MIX28' not in arms['insert'] and arms['insert']['HP_ROSTER28'] == '1'
        and arms['mix']['HP_LIVE28'] == 'mask' and arms['mix']['HP_MIX28'] == '1'
        and 'HP_ROSTER28' not in arms['mix'] and arms['edit'] == dict(arms['mix'], HP_ROSTER28='1'),
        'roster trace controls')
    sig = f.sha(home/'plan.json')
    rows, cases = [], []
    tested = False
    for p, keys, order in plan['schedule']:
        key, = keys
        req(p == 1 and len(order) == len(arms) and set(order) == set(arms), 'missing paired arm')
        path, state = pr.snapshot(key, plan['states'][key])
        refs, archives = {}, {}
        for arm in order:
            if not verify:
                pr.available()
            env = arms[arm]
            folder, zs, _ = pr.trial(home/'witness'/key/arm, [key, arm], sig, path, env, 'replay', verify)
            z, = zs
            t, = run25.method_check(folder, env, zs)
            f.inspect(z, state, env['HP_METHOD'], refs)
            req(z['status'] == 'Optimal', 'roster trace failed')
            if arm == 'A':
                req(not (folder/'roster28.txt').exists(), 'contaminated cold start')
            else:
                test25.audit(path, folder, t)
                archives[arm] = folder, t
        summary, changed, has_input = audit_group(key, path, archives, arms)
        rows.extend(summary)
        cases.extend(changed)
        if not tested and has_input:
            base.fallback(home, key, path, sig, arms['edit'], state, refs, verify)
            for defect in ('pool', 'duals'):
                trial = home/'fallback'/defect/'trial'
                folder = trial/f.read(trial/'receipt.json')['folder']
                t, = f.rows(folder/'edits25.csv')
                req(not any(int(t[j]) for j in ('skip28', 'novel28', 'roster28', 'rostertag28'))
                    and not (folder/'roster28.txt').exists(), 'roster used with missing '+defect)
            tested = True
        print('checked', key, flush=True)
    req(tested or not any(int(r['bank']) or int(r['sources']) for r in rows),
        'missing fallback check')
    f.publish(home/'roster.csv', f.table(rows), verify)
    empty = (b'key,arm,stage,round,mother,preferred,old_start,old,kept,new_customer,gap,'
             b'start,child,rc,not_in_insert,no_direct_any_start\r\n')
    f.publish(home/'roster_cases.csv', f.table(cases) if cases else empty, verify)
    for arm in ('insert', 'edit', 'mix'):
        print(arm, {k: sum(int(r[k]) for r in rows if r['arm'] == arm)
                    for k in ('roster', 'roster_in_bank', 'roster_with_x', 'sources', 'cut',
                              'skip', 'novel', 'submitted', 'admitted', 'changed')})
    print('max error', max(r['err'] for r in rows))
