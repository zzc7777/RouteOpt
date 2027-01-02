"""Read a completed hp27 witness trace. No timing, solving or training.

On each state compare direct's extra initial and subsequently offered columns
with complete reference libraries, including the common projected and repaired
dispatch. A signature is (startKey, sorted customer IDs). Comparing minimum
costs for equal signatures is meaningful at the uncut, unbranched root only.
A returned column need not enter a basis or appear in the dispatch.
"""
import argparse
import csv
import json
import sys
from collections import Counter, defaultdict
from math import isfinite

sys.dont_write_bytecode = True
from common27 import OUT, f, req, storage
from contracts27 import script
from exchange26 import checker, signature
from test25 import parents, projected

REF = ('R', 'rule', 'whole', 'fixed')
PARTS = ('seed', 'offered', 'union')


def route(row):
    return int(row['start']), tuple(map(int, row['seq'].split('.')))


def receipt(home, key, arm, digest):
    root = home/'witness'/key/arm
    rec = f.read(root/'receipt.json')
    req(rec['key'] == [key, arm] and rec['hash'] == digest and rec['code'] == 0,
        f'unmatched receipt {key}/{arm}')
    folder = root/rec['folder']
    req(folder.resolve() == folder and folder.parent == root, 'redirected trace')
    for name, sha in rec['raw'].items():
        path = folder/name
        req(path.parent == folder and path.resolve() == path and f.sha(path) == sha,
            f'bad trace digest {key}/{arm}/{name}')

    def lines(name):
        req(name in rec['raw'], f'unsealed {key}/{arm}/{name}')
        return (folder/name).read_text('ascii').splitlines()
    return lines, rec['raw']


def read_arm(home, key, arm, digest, state, cost, x, old, customers):
    lines, raw = receipt(home, key, arm, digest)

    def rows(name):
        return csv.DictReader(lines(name+'.csv'))

    stage, = rows('stages')
    stats, = rows('edits25')
    req(stage['status'] == 'Optimal' and stage['stage'] == stats['stage'] and
        int(stage['stage']) == state['stage'], 'wrong or unfinished stage')
    base, extra = int(stats['seed_base']), int(stats['seed_extra'])
    initial = []
    if 'initial25.txt' in raw:
        for line in lines('initial25.txt'):
            k, *q = map(int, line.split())
            initial.append((k, tuple(q)))
    req(len(initial) == base+extra == len(set(initial)), 'supplement count')
    seed = set(initial[base:])
    bank = {}
    for row in rows('variants25'):
        r = route(row)
        req(row['stage'] == stage['stage'] and r not in bank and
            abs(cost(*r)-float(row['cost'])) < 1e-6, 'bad variant cost or identity')
        bank[r] = int(row['mother'])
    offers = set()
    for row in rows('offered25'):
        req(row['stage'] == stage['stage'] and float(row['rc']) < 0, 'invalid offer')
        offers.add(route(row))
    req(len(bank) == int(stats['variants']) and len(offers) == int(stats['offered'])
        and (seed | offers) <= bank.keys() and not seed & offers, 'wrong supply trace')
    out = dict(base=initial[:base], bank=bank, seed=seed, offered=offers, union=seed | offers)
    if arm not in ('direct', 'fixed'):
        return out

    orders, moves = {}, {}
    produced = defaultdict(set)
    for line in lines('orders27.txt'):
        t, p, k, *seq = map(int, line.split())
        req(t == state['stage'] and 0 <= p < len(old) and p not in orders and seq and
            x not in seq and seq == list(dict.fromkeys(i for i in old[p] if i in customers)),
            'invalid projected parent')
        orders[p] = (k, tuple(seq))
    req(len(orders) == int(stats['parents']), 'missing parent')
    for row in rows('actions27'):
        p, op, i, j, gap = (int(row[s]) for s in ('mother', 'op', 'left', 'right', 'gap'))
        req(p in orders and moves.setdefault(p, (op, i, j)) == (op, i, j), 'ambiguous edit')
        rem, take = script(orders[p][1], x, op, i, j)
        req((0 <= gap <= len(rem)) if take else (gap == -1), 'incorrect insertion')
        r = route(row)
        q = rem[:gap]+(x,)+rem[gap:] if take else rem
        req(r in bank and r[1] == q and r not in produced[p], 'edit did not produce route')
        produced[p].add(r)
    req(all(r in produced[p] for r, p in bank.items()), 'missing retained owner')
    out.update(orders=orders, moves=moves, produced=produced,
               graph=raw['inputs27.bin'], logits=raw.get('out27.bin'))
    return out


def best(routes, cost):
    """Least-cost representative, deterministic on ties including alternative gaps."""
    table = {}
    for r in routes:
        v, s = cost(*r), signature(r)
        req(isfinite(v), 'infeasible reference or offered route')
        if s not in table or (v, r) < table[s]:
            table[s] = v, r
    return table


def compare(rows, ref, direct, x):
    tally = Counter(total=len(rows), absent=0, cheaper=0, equal=0, dearer=0,
                    absent_cut=0, absent_with_x=0)
    for s, (v, r) in rows.items():
        if s not in ref:
            tally['absent'] += 1
            tally['absent_cut'] += int(direct['moves'][direct['bank'][r]][0] >= 2)
            tally['absent_with_x'] += int(x in s[1])
        else:
            delta = v-ref[s][0]
            tally['equal' if abs(delta) < 1e-6 else 'cheaper' if delta < 0 else 'dearer'] += 1
    req(sum(tally[k] for k in ('absent', 'cheaper', 'equal', 'dearer')) == len(rows),
        'signature partition')
    return tally


def boundaries(d, b):
    """Compare retained owners; also count duplicate emissions by any owner."""
    req(d['orders'] == b['orders'] and d['graph'] == b['graph'] and d['logits'] == b['logits'] and
        (not d['orders'] or d['logits']), 'different fixed/direct inputs or logits')
    a, z = d['moves'], b['moves']
    common = a.keys() & z.keys()
    cut = {p for p in common if a[p][0] == z[p][0] >= 2}
    changed = {p for p in cut if a[p] != z[p]}
    metrics = Counter(parents=len(d['orders']), same_op_cut=len(cut), changed=len(changed),
                      different_op=sum(a[p][0] != z[p][0] for p in common),
                      one_side=len(a.keys() ^ z.keys()))
    for part in PARTS:
        owned = [defaultdict(set), defaultdict(set)]
        all_seen = [set(), set()]
        for side, arm in enumerate((d, b)):
            for r in arm[part]:
                owned[side][arm['bank'][r]].add(signature(r))
                all_seen[side].add(signature(r))
        counts = Counter(neither=0, direct_only=0, fixed_only=0, both=0,
                         neither_any_owner=0, nonempty_but_shared=0)
        for p in changed:
            u, v = owned[0][p], owned[1][p]
            counts['both' if u and v else 'direct_only' if u else 'fixed_only' if v else 'neither'] += 1
            if not (d['produced'][p] & d[part] or b['produced'][p] & b[part]):
                counts['neither_any_owner'] += 1
            # Even a retained output can have the same coverage supplied by
            # another parent on the other side. This does not test equality of cost.
            if (u or v) and u <= all_seen[1] and v <= all_seen[0]:
                counts['nonempty_but_shared'] += 1
        req(sum(counts[k] for k in ('neither', 'direct_only', 'fixed_only', 'both')) == len(changed)
            and counts['neither_any_owner'] <= counts['neither'], 'parent partition')
        metrics.update({part+'_'+k: v for k, v in counts.items()})
    return metrics, changed


def examples(key, x, d, b, rows, joint, changed):
    # At most one concise example each with/without x. Same old parent,
    # same decision to admit x, same vehicle, different deletion endpoints.
    for s in sorted(rows.keys()-joint.keys()):
        v, r = rows[s]
        p = d['bank'][r]
        if p not in changed:
            continue
        _, i, j = d['moves'][p]
        _, l, h = b['moves'][p]
        src, q = d['orders'][p]
        for br in sorted(b['produced'][p]):
            if br[0] != r[0]:
                continue
            seed = r in d['seed']
            rank = (not seed, br not in b['union'], i == j, src != r[0], j-i, len(q), key, p, r)
            yield rank, dict(state=key, x=x, mother=p, source=src, parent=q, start=r[0],
                             direct_cut=(i, j), direct=r[1], cost=v, when='seed' if seed else 'offered',
                             fixed_cut=(l, h), fixed_candidate=br[1], fixed_sent=br in b['union'])


def one(home, key, digest, state):
    path = OUT/'inputs'/(key+'.dat')
    req(path.parent == OUT/'inputs' and path.resolve() == path and f.sha(path) == state['sha'],
        'snapshot mismatch')
    plan, x, starts, cust, depot = projected(path)
    req(sorted(i for _, q in plan for i in q) == sorted(set(cust)-{x}), 'projected plan mismatch')
    cost = checker(starts, cust, depot)
    old, _ = parents(path)
    arms = {a: read_arm(home, key, a, digest, state, cost, x, old, cust) for a in (*REF, 'direct')}
    d, b = arms['direct'], arms['fixed']
    req(all(z['base'] == d['base'] for z in arms.values()), 'different common dispatch')
    common = set(plan) | set(d['base'])
    r = best(common | arms['R']['bank'].keys(), cost)
    joint = best(common.union(*(arms[k]['bank'] for k in REF)), cost)
    parts = {k: best(d[k], cost) for k in PARTS}
    counts = {'R_'+k: compare(v, r, d, x) for k, v in parts.items()}
    counts.update({'joint_'+k: compare(v, joint, d, x) for k, v in parts.items()})
    counts['spans'], changed = boundaries(d, b)
    return counts, examples(key, x, d, b, parts['union'], joint, changed)


def analyze(name):
    home = storage('runs', name)
    plan = f.read(home/'plan.json')
    digest = f.sha(home/'plan.json')
    needed = {*REF, 'direct'}
    req(plan['kind'] == 'trace' and plan['trace'] and plan['passes'] == 1 and
        needed <= plan['arms'].keys() and all(plan['arms'][k].get('HP_ACTION27') == k
        for k in needed-{'R'}) and 'HP_ACTION27' not in plan['arms']['R'],
        'need single-pass R, rule, whole, fixed and direct trace')
    states, samples = {}, {}
    total = defaultdict(Counter)
    for _, keys, methods in plan['schedule']:
        key, = keys
        req(key not in states and needed <= set(methods), 'invalid witness schedule')
        counts, candidates = one(home, key, digest, plan['states'][key])
        states[key] = counts
        for k, t in counts.items():
            total[k].update(t)
        for rank, z in candidates:
            take = z['x'] in z['direct']
            if take not in samples or rank < samples[take][0]:
                samples[take] = rank, z
    req(states and states.keys() == plan['states'].keys(), 'incomplete witness states')
    return dict(name=name, plan_sha256=digest, states=states, total=total,
                examples=[samples[t][1] for t in sorted(samples)])


def report(result):
    print(result['name'], 'plan sha256', result['plan_sha256'])
    print('State+start+customer set. Full banks plus projected and repaired dispatch.')
    print('joint = R + rule + whole + fixed. Costs compared only for matching signatures.')
    print('state ref_part total absent cheaper equal dearer absent_cut absent_with_x')
    for key, data in [*result['states'].items(), ('ALL', result['total'])]:
        for part, t in data.items():
            if part != 'spans':
                print(key, part, *(t[k] for k in
                    ('total', 'absent', 'cheaper', 'equal', 'dearer', 'absent_cut', 'absent_with_x')))
    print('Changed spans on matched parents, direct vs fixed. Supply uses retained owner.')
    print('neither_any_owner excludes even duplicate routes supplied by another owner.')
    print('nonempty_but_shared counts nonempty owner outputs covered on both sides.')
    metrics = ('parents', 'same_op_cut', 'changed', 'different_op', 'one_side')
    buckets = ('neither', 'direct_only', 'fixed_only', 'both', 'neither_any_owner', 'nonempty_but_shared')
    print('state', *metrics, 'part', *buckets)
    for key, data in [*result['states'].items(), ('ALL', result['total'])]:
        z = data['spans']
        for part in PARTS:
            print(key, *(z[m] for m in metrics), part, *(z[part+'_'+k] for k in buckets))
    print('Absent from joint, same action and vehicle. Cuts are zero-based, inclusive.')
    for z in result['examples']:
        print(json.dumps(z))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--name', default='check2', help='archived trace in build/hp27/runs')
    parser.add_argument('--json', action='store_true', help='JSON on stdout')
    args = parser.parse_args()
    result = analyze(args.name)
    if args.json:
        print(json.dumps(result, sort_keys=True))
    else:
        report(result)
