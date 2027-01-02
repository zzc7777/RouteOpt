"""Trace the common startup pool and every live deletion at actual LP prices."""
from common28 import f, req
from types import FunctionType, SimpleNamespace
import queue_witness27 as q
from live_audit27 import PerRound
import test25


def local(fn, **overrides):
    """Run the original verifier with a private namespace, leaving v8/v10 intact."""
    return FunctionType(fn.__code__, dict(fn.__globals__, **overrides))


def audit(path, folder, expected):
    trace = folder/'skipped25.csv'
    if not trace.exists():
        return test25.audit(path, folder, expected)
    _, x, _, _, depot = test25.projected(path)
    extra = f.rows(trace)
    req(int(expected['inline']) == 1 and len(extra) == int(expected['derived']), 'live count')

    def batch(root, t, keys, logged, starts, cust):
        # v8 reads one list per call. Append only this call's live edits, with
        # no changes to its original costs, budget, duplicate or price checks.
        rounds = {int(r['round']): list(range(len(logged))) for r in f.rows(root/'inloop25.csv')}
        limit = min(len(logged), 160, int(t['batch'])*len(cust)+4)
        costs = keys.copy()
        last = (0, -1)
        for i, row in enumerate(extra, len(logged)):
            rd, rank = int(row['round']), int(row['rank'])
            req(row['stage'] == t['stage'] and rd in rounds and 0 <= rank < limit and
                last < (rd, rank), 'wrong live call or parent order')
            last = rd, rank
            k, seq = route = q.pair(row)
            parent = q.pair(logged[rank])[1]
            req(route not in costs and 2 <= len(seq) < len(parent) and set(seq)-{x},
                'duplicate or improper live deletion')
            # audit() independently checks fixed vehicle, subsequence and exact
            # call of submission against skipped25 after finishing batch_trace.
            costs[route] = f.visit(starts[k], seq, cust, depot)[0]
            rounds[rd].append(i)
        view = PerRound(logged+extra, list(rounds.values()))
        test25.batch_trace(root, t, costs, view, starts, cust)
        req(view.used == len(rounds), 'missing live scan')

    local(test25.audit, batch_trace=batch)(path, folder, expected)
    y = {(int(r['round']), int(r['row'])): float(r['dual'])
         for r in f.rows(folder/'loopprices25.csv')}
    for r in f.rows(folder/'offered25.csv'):
        rd = int(r['round'])
        k, seq = q.pair(r)
        f.close(y[rd, -k] if k else 0., r['vehicle'])
        for i, v in zip(seq, r['prices'].split('|'), strict=True):
            f.close(y[rd, i], v)


def check(key, m, folder, env, t, ref, path):
    if 'HP_LIVE28' not in env:
        return q.check(key, m, folder, env, t, ref, path)
    derived = {q.pair(r) for r in f.rows(folder/'skipped25.csv')}

    def rows(file):
        items = f.rows(file)
        if file == folder/'offered25.csv':
            return [r for r in items if q.pair(r) not in derived]
        return items

    # Only v10's bank membership test sees bank-only returns. audit() checked
    # all submissions, including every child, in the actual pricing order.
    result = local(q.check, f=SimpleNamespace(rows=rows, close=f.close))(
        key, m, folder, env, t, ref, path)
    if result:
        from live_data28 import validate_moves
        result['maxdiff'] = validate_moves(path, folder, env)
    return result


def replay(home, plan, verify):
    arms = plan['arms']
    live = {m: e['HP_LIVE28'] for m, e in arms.items() if 'HP_LIVE28' in e}
    req({'A','R','manual','edit'} <= arms.keys() and live.get('edit') == 'mask' and
        'manual' not in live and set(live.values()) <= {'mask','dp','undo'} and
        all(arms[m].get('HP_QUEUE27') == '1' and arms[m]['HP_ACTION27'] == 'rule'
            for m in ['manual', *live]), 'wrong live controls')
    local(q.replay, check=check, test25=SimpleNamespace(audit=audit))(home, plan, verify)

    def directory(p):
        return p/f.read(p/'receipt.json')['folder']

    for fault in ('pool','duals'):
        d = directory(home/'fallback'/fault/'trial')
        req(not f.rows(d/'skipped25.csv') and not f.rows(d/'offered25.csv'), 'live fallback')
    rows = []
    for key, state in plan['states'].items():
        base = home/'witness'/key
        reference = directory(base/'manual')
        bank = [q.pair(r)[1] for r in f.rows(reference/'variants25.csv')]
        path, _ = q.pr.snapshot(key, state)
        x = test25.projected(path)[1]
        for arm in live:
            folder = directory(base/arm)
            for name in ('initial25.txt','variants25.csv','actions27.csv'):
                a, b = reference/name, folder/name
                req(a.exists() == b.exists() and (not a.exists() or f.sha(a) == f.sha(b)),
                    'different startup '+name)
            extra = f.rows(folder/'skipped25.csv')
            withdrawn = separated = 0
            for r in extra:
                parent = bank[int(r['rank'])]
                child = set(q.pair(r)[1])
                withdrawn += x in parent and x not in child
                gone = [j for j, c in enumerate(parent) if c not in child]
                separated += gone[-1]-gone[0]+1 != len(gone)
            rows.append(dict(key=key, arm=arm, derived=len(extra), withdrawn=withdrawn,
                             noncontiguous=separated))
    f.publish(home/'live.csv', f.table(rows), verify)
