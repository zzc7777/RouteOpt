"""Trace checks for moving the same blocked edit bank before the first LP."""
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


def initial(folder, t, bank, original, x, cust, cost):
    """The initial add is physical, unpriced and sorted only at insertion."""
    logged = delta.optional(folder, 'front28.csv')
    rows = list(map(pair, logged))
    expected = list(islice(delta.interleave(bank, original), min(160, 2*len(cust)+4)))
    req(rows == expected and len(rows) == len(set(rows)) == int(t['seed_extra']),
        'wrong initial order, duplicate, or initial budget')
    req(not rows or len(cust) >= 2, 'premature initial edits')
    for b, r in zip(rows, logged, strict=True):
        req(r['stage'] == t['stage'] and int(r['novel']) == int(b not in original)
            and isfinite(cost(*b)), 'bad unpriced start, route or origin')
    req(sum(b not in original for b in rows) == int(t['frontnew28']) and
        sum(x in q for k, q in rows) == int(t['frontx28']) and
        base.tag((0, k, q) for k, q in sorted(rows)) == int(t['starter_tag']),
        'initial counters or sorted physical keys disagree')
    return logged


def later(folder, t, bank, x, cust, starts, cost, original=None):
    """Recompute prices from round two onward. The first round used no dual."""
    if original is None:
        original = bank
    head = initial(folder, t, bank, original, x, cust, cost)
    have = {pair(r) for r in head}
    prices = defaultdict(dict)
    for r in delta.optional(folder, 'directprices28.csv'):
        j, row, y = int(r['round']), int(r['row']), float(r['dual'])
        req(r['stage'] == t['stage'] and row not in prices[j] and isfinite(y),
            'repeated row or invalid quote')
        prices[j][row] = y
    calls = int(t['calls'])
    req(0 <= calls <= 4 and (not head or calls >= 1) and
        (set(prices) == set(range(2, calls+1)) if head else not prices),
        'missing price round or priced start')
    sent = f.rows(folder/'offered25.csv')
    cap = min(160, 4*len(cust)+4)
    cursor = 0
    for turn, pi in sorted(prices.items()):
        req(pi.keys() == set(cust) | {-s for s in starts if s}, 'wrong quote rows')

        def rc(b):
            k, q = b
            return cost(k, q)-sum(pi[c] for c in q)-pi.get(-k, 0.)

        valid = (b for b in bank if b not in have and rc(b) < -1.e-5)
        for b in islice(delta.interleave(valid, original), cap):
            req(cursor < len(sent), 'missing negative quote')
            r = sent[cursor]
            req(int(r['round']) == turn and r['stage'] == t['stage'] and pair(r) == b
                and b not in have, 'wrong alternation, round or resubmission of initial route')
            k, q = b
            f.close(rc(b), r['rc'])
            f.close(pi.get(-k, 0.), r['vehicle'])
            for c, value in zip(q, r['prices'].split('|'), strict=True):
                f.close(pi[c], value)
            cursor += 1
            have.add(b)
    req(len(sent) == cursor == int(t['offered']) and
        sum(x in pair(r)[1] for r in sent) == int(t['event28']), 'later quote counters')
    return sent


def audit_group(key, path, archives, arms):
    # First reconstruct the unmodified bank from raw history. Only this local
    # function changes its mask and pricing hooks; no module state is mutated.
    control = FunctionType(base.audit.__code__, dict(vars(base), masks=blocked.masks, reprice=later))
    ins, t0 = archives['insert']
    original = {pair(r): int(r['mother']) for r in f.rows(ins/'variants25.csv')}
    digest = f.sha(ins/'variants25.csv')
    inputs, _, _ = control(key, path, ins, arms['insert'], t0, original)
    req(not any(int(t0[k]) for k in ('skip28', 'novel28', 'ncut28', 'frontnew28', 'changed28')),
        'unexpected learning in the insert arm')
    source = delta.optional(ins, 'parents28.csv')
    parents = [(i, s, q, int(r['preferred'])) for (i, s, q), r in zip(inputs, source, strict=True)]
    _, x, starts, cust, depot = test25.projected(path)
    cost = checker(starts, cust, depot)
    edit, t1 = archives['edit']
    now, t2 = archives['now']
    for name in ('variants25.csv', 'mask28.bin'):
        p, q = edit/name, now/name
        req(p.is_file() == q.is_file() and (not p.exists() or f.sha(p) == f.sha(q)),
            'different generation at different delivery times: '+name)
    req(delta.optional(edit, 'parents28.csv') == delta.optional(now, 'parents28.csv'),
        'changed masks or parent order')
    for k in ('net', 'bank28', 'input28', 'nsource28', 'ncut28', 'skip28', 'novel28'):
        req(t1[k] == t2[k], 'changed generation: '+k)
    req(all(t0[k] == t1[k] for k in ('input28', 'nsource28', 'parents')), 'different inputs')
    banks = {a: delta.check_queue(folder, t, original, digest, x)
             for a, (folder, t) in archives.items()}
    edited, err = delta.rebuild(path, edit, arms['edit'], t1, parents, banks['edit'],
                                original, x, starts, cust, depot, cost)
    for b, i in banks['edit'].items():
        if b not in original:
            req(i in edited and x in b[1] and tuple(c for c in b[1] if c != x) == edited[i][-1],
                'new key without a real blocked parent')
    results, examples = [], []
    for arm in ('insert', 'edit', 'now'):
        folder, t = archives[arm]
        bank = banks[arm]
        head = delta.optional(folder, 'front28.csv')
        if arm == 'now':
            req(not head and not any(int(t[k]) for k in
                ('seed_extra', 'frontx28', 'frontnew28', 'starter_tag')), 'priced arm got a head start')
            sent = delta.quotes(folder, t, bank, original, x, cust, starts, cost, True)
        elif arm == 'edit':
            sent = later(folder, t, bank, x, cust, starts, cost, original)
        else:
            sent = f.rows(folder/'offered25.csv')  # already verified by control()
        # An empty reduced-cost cell marks an unpriced initial route. The two
        # lists must not share physical keys, even across different mothers.
        early = [dict(r, round='0', rc='') for r in head]
        winners = delta.cases_for(key, arm, early, bank, original, edited,
                                  dict(t, changed28=t['frontnew28']), x)
        later_cases = delta.cases_for(key, arm, sent, bank, original, edited, t, x)
        req(len({pair(r) for r in head+sent}) == len(head)+len(sent) and
            len(winners)+len(later_cases) <= int(t['novel28']) <=
            2*(int(t['ncut28'])-int(t['skip28'])) and
            0 <= int(t['skip28']) <= int(t['ncut28']) <= int(t['nsource28']),
            'overlap or excess changed routes')
        if arm == 'edit' and not winners and not later_cases:
            req(head == delta.optional(ins, 'front28.csv') and
                f.sha(folder/'offered25.csv') == f.sha(ins/'offered25.csv'),
                'different effective quotes without a new route')
        examples.extend(winners+later_cases)
        results.append(dict(key=key, arm=arm, bank=len(bank), original=len(original),
                            insert_sha256=digest, bank_sha256=f.sha(folder/'variants25.csv'),
                            sources=t['nsource28'], cut=t['ncut28'], skip=t['skip28'],
                            novel=t['novel28'], initial=len(head), front_x=t['frontx28'],
                            front_new=len(winners), submitted=len(sent), admitted=t['event28'],
                            changed=len(later_cases), total_new=len(winners)+len(later_cases),
                            err=err if arm != 'insert' else 0.))
    return results, examples, bool(inputs)


def replay(home, plan, verify):
    arms = plan['arms']
    req(plan['kernel'] == 'front' and set(arms) == {'A', 'insert', 'edit', 'now'}
        and plan['passes'] == 1 and arms['insert']['HP_LIVE28'] == 'insert'
        and arms['insert']['HP_FRONT28'] == '1' and 'HP_MIX28' not in arms['insert']
        and arms['now']['HP_LIVE28'] == 'mask' and arms['now']['HP_MIX28'] == '1'
        and 'HP_FRONT28' not in arms['now'] and arms['edit'] == dict(arms['now'], HP_FRONT28='1'),
        'front trace controls')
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
            req(z['status'] == 'Optimal', 'front trace failed')
            if arm == 'A':
                req(not delta.optional(folder, 'front28.csv'), 'contaminated cold start')
                continue
            req(not int(t['seed_base']) and not (folder/'initial25.txt').exists() and
                not (folder/'basis25.txt').exists(), 'unexpected dispatch basis')
            # v8 checks initial25.txt only. It still checks all physical routes,
            # negative offers and the original quote tag. initial() independently
            # reconstructs the actual starter tag using the front28.csv stream.
            test25.audit(path, folder, dict(t, starter_tag='0'))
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
                req(not any(int(t[k]) for k in ('skip28', 'novel28', 'seed_base', 'seed_extra',
                    'frontnew28', 'frontx28', 'starter_tag')) and
                    not delta.optional(folder, 'front28.csv'), 'unexpected initial fallback edits')
            tested = True
        print('checked', key, flush=True)
    req(tested or not any(int(r['sources']) or int(r['bank']) for r in rows),
        'missing fallback check')
    f.publish(home/'front.csv', f.table(rows), verify)
    empty = (b'key,arm,stage,round,mother,preferred,old_start,old,kept,new_customer,gap,'
             b'start,child,rc,not_in_insert,no_direct_any_start\r\n')
    f.publish(home/'front_cases.csv', f.table(examples) if examples else empty, verify)
    for arm in ('insert', 'edit', 'now'):
        print(arm, {k: sum(int(r[k]) for r in rows if r['arm'] == arm)
                    for k in ('sources', 'cut', 'skip', 'novel', 'initial', 'front_x',
                              'front_new', 'submitted', 'admitted', 'changed', 'total_new')})
    print('max error', max(r['err'] for r in rows))
