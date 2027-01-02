"""How much of the missing root support admits a single contiguous deletion?

Read only the 183 inner-validation states in the training archive. No solver
or learned policy runs. The archive's current-stage LP is a diagnostic label.
A witness recovers that ordered column at its own feasible vehicle, allowing
an independent insertion of the disclosure. It is not an online decision.
"""
import argparse
import hashlib
import json
import sys
from collections import Counter, defaultdict
from math import inf, isfinite
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent/'dvrp-history-v9'))
from exchange26 import (INNER, checker, f, np, os, pr, projected, repaired, req,
                        signature, train_points)
from credit26 import basis, locate, rowids
from order26 import InOrder, templates

CLASSES = ('full', 'edge', 'inside', 'several', 'absent')


def matches(tree, body):
    """Return the best class and every nonempty one-block witness [lo,hi).

    The same old order can have several original route IDs. Keep one copy.
    The child's vehicle need not be the parent's vehicle.
    """
    req(body and len(body) == len(set(body)), 'expected distinct surviving customers')
    bits = tree.parents(body)
    if not bits:
        return 'absent', []
    edits = []
    while bits:
        i = (bits & -bits).bit_length()-1
        bits &= bits-1
        q = tree.orders[i]
        d = len(q)-len(body)
        if not d:
            req(q == body, 'invalid full witness')
            return 'full', []
        for lo in range(len(body)+1):
            hi = lo+d
            if q[:lo]+q[hi:] == body:
                edits.append((q, lo, hi))
                break  # unique indices, since every symbol in q is distinct
    if not edits:
        return 'several', []
    is_edge = any(lo == 0 or hi == len(q) for q, lo, hi in edits)
    return ('edge' if is_edge else 'inside'), edits


def source(path, cust, order):
    """Locate the first actual plan or pool line for this projected order."""
    lines = path.read_text('ascii').splitlines()
    n, m, p, k = map(int, lines[0].split()[6:10])
    for i, line in enumerate(lines[2+n+m:2+n+m+p+k]):
        start, length, *seq = map(int, line.split()[0 if i < p else 2:])
        req(len(seq) == length, 'malformed old route')
        if tuple(dict.fromkeys(v for v in seq if v in cust)) == order:
            return dict(line=3+n+m+i, kind='plan' if i < p else 'pool',
                        previous_start=start, raw=seq)
    raise ValueError('could not reproduce old order')


def witness(path, cust, tag, edits, x, k, q, cost, mass):
    # Prefer representatives of the reported class, then shortest deletions.
    parent, i, j = min(edits, key=lambda e: (e[1] > 0 and e[2] < len(e[0]),
                                             e[2]-e[1], e[0], e[1]))
    body = parent[:i]+parent[j:]
    pos = q.index(x) if x in q else None
    restored = body if pos is None else body[:pos]+(x,)+body[pos:]
    req(restored == q and 0 <= i < j <= len(parent) and
        (tag == 'edge') == (i == 0 or j == len(parent)), 'incorrect witness')
    return dict(block=path.stem, category=tag, **source(path, cust, parent),
                projected=parent, remove=[i,j], removed=parent[i:j], new=x,
                insert_at=pos, current_start=k, target=q, distance=cost, weight=mass)


def measure(item):
    parent, key, x, path, hashes, edits, features = item
    req(parent in INNER and pr.SPLIT[parent] == 'train', 'training inner fold only')
    check, folder = locate((parent, key, f.sha(path), x, hashes))
    req(path == check, 'wrong state')
    plan, event, starts, cust, depot = projected(path)
    req(event == x and x in cust, 'different disclosure')
    cost = checker(starts, cust, depot)
    _, c, _, _, routes, weights = basis(folder, starts, cust, depot, rowids(starts, cust))
    stage, = f.rows(folder/'stages.csv')
    req(int(stage['n']) == len(cust) and isfinite(float(stage['seconds'])), 'bad state')
    # Identical coverage and external vehicle define identical uncut root
    # columns. Compare minimum cost over orders on that coverage.
    bank = {}
    def include(r):
        val = cost(*r)
        req(isfinite(val), 'infeasible reference column')
        sig = signature(r)
        bank[sig] = min(bank.get(sig, inf), val)
        return val

    for r, row in zip(edits, features, strict=True):
        req(abs(include(r)-200*float(row[10])) < 0.0002, 'v8 price mismatch')
    for r in plan+repaired(cost, plan, x, starts, cust):
        include(r)
    orders = templates(path, cust, x)
    tree = InOrder(orders)
    stats = Counter(n=1, edits=len(edits), orders=len(orders))
    examples = []
    for (k, q), value, mass in zip(routes, c, weights, strict=True):
        req(mass > 1.e-7 and k in starts and set(q) <= cust.keys(), 'bad teacher')
        if len(q) < 2 or len(set(q)) != len(q):
            continue
        val = cost(k, q)
        req(isfinite(val) and abs(val-value) < 1.e-5, 'physical LP witness')
        stats['positive'] += 1
        if bank.get(signature((k,q)), inf) <= val+1.e-4:
            continue
        body = tuple(i for i in q if i != x)
        tag, cuts = matches(tree, body)
        stats['missing'] += 1
        stats[tag] += 1
        stats[tag+'_x'] += int(x in q)
        if tag in ('edge', 'inside'):
            stats['cut'] += 1
            stats['cut_x'] += int(x in q)
            shortest = min(j-i for _, i, j in cuts)
            stats['min_drop_'+str(shortest)] += 1
            stats['remain_'+str(min(3,len(body)))] += 1
            stats['single'] += int(shortest == 1)
            stats['single_x'] += int(shortest == 1 and x in q)
            stats['at_gap'] += int(x in q and any(i == q.index(x) for _,i,_ in cuts))
            stats['single_at_gap'] += int(x in q and any(
                i == q.index(x) and j == i+1 for _,i,j in cuts))
            stats['single_two_old'] += int(shortest == 1 and len(body) >= 2)
            stats['single_maximal'] += int(any(
                j == i+1 and tree.parents(q0).bit_count() == 1 for q0,i,j in cuts))
            stats['witnesses'] += len(cuts)
            stats['maximal_cut'] += int(any(tree.parents(q0).bit_count() == 1 for q0,_,_ in cuts))
            examples.append(witness(path, cust, tag, cuts, x, k, q, val, mass))
    req(sum(stats[t] for t in CLASSES) == stats['missing'] and
        stats['edge']+stats['inside'] == len(examples) == stats['cut'], 'partition')
    stats['missing_states'] = int(bool(stats['missing']))
    stats['cut_states'] = int(bool(examples))
    stats['single_states'] = int(bool(stats['single']))
    stats['cold_s'] = float(stage['seconds'])
    stats['cut_cold_s'] = stats['cold_s']*stats['cut_states']
    return stats, examples


def selfcheck():
    tree = InOrder({(1,2,3,4,5):True, (1,2,5,6):False})
    for body, label, count in [((1,2,5,6),'full',0), ((3,4,5),'edge',1),
                               ((1,2,5),'edge',2), ((1,4,5),'inside',1),
                               ((1,3,5),'several',0), ((2,1),'absent',0)]:
        tag, edits = matches(tree, body)
        req((tag,len(edits)) == (label,count), 'wrong class or witness count')
        req(all(q[:i]+q[j:] == body for q,i,j in edits), 'deletion failed')
    req(signature((7,(1,3))) == signature((7,(3,1))) != signature((8,(1,3))),
        'start and coverage')
    print('Order, full/one/several deletions, alternate parents and starts passed.')


def audit(limit):
    groups = defaultdict(Counter)
    totals, printed = Counter(), Counter()
    digest = hashlib.sha256()
    seen = set()
    fields = ('n','positive','missing','missing_states',*CLASSES,'cut','cut_states',
              'single','single_states','cut_x','single_x','cold_s','cut_cold_s')
    print('Rows count LP columns. *_states count distinct events. Times are archived cold times.')
    print('Witness input line is 1-based. Remove [lo,hi) and insert_at are 0-based.')
    for item in train_points():
        parent, key = item[:2]
        req(key not in seen, 'duplicate training state')
        seen.add(key)
        stats, examples = measure(item)
        groups[parent].update(stats)
        totals.update(stats)
        if stats['missing']:
            print('event', key, *(k+'='+str(stats[k]) for k in (*CLASSES,'single','cut_x')))
        for example in examples:
            raw = json.dumps(example, sort_keys=True, allow_nan=False, separators=(',',':'))
            digest.update((raw+'\n').encode('ascii'))
            bucket = example['category'], example['insert_at'] is not None
            if printed[bucket] < limit:
                print('witness', raw)
                printed[bucket] += 1
    req(set(groups) == INNER and len(seen) == 183, 'unexpected inner split')
    for name, a in [*sorted(groups.items()), ('all',totals)]:
        print(name, *(k+'='+format(a[k],'.9g') for k in fields))
    print('totals', json.dumps(dict(totals), sort_keys=True, allow_nan=False))
    print('one representative per cut column SHA256', digest.hexdigest())
    print('This matches archived ordered targets. It does not establish an online speedup.')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', nargs='?', choices=('selfcheck','audit'), default='audit')
    p.add_argument('--examples', type=int, default=1, help='per category and disclosure flag')
    args = p.parse_args()
    req(0 <= args.examples, 'invalid example count')
    if os.name == 'nt':
        pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    selfcheck()
    if args.command == 'audit':
        audit(args.examples)
