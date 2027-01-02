"""Offline expressibility of root LP support from the immediately prior stage.

Only the 505 pinned training snapshots are read. A hit is a witness that a
candidate could be formed, not the result of ranking, pricing, or timing.
Simple target columns include their physical start. The separate sequence
report collapses distinct starts within a state. A repeated customer excludes
a projected donor or target from the main tables.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import sys

sys.dont_write_bytecode = True
V7 = Path(__file__).resolve().parent.parent / 'dvrp-history-v7'
sys.path.insert(0, str(V7))
from build24 import OUT, f, pr

LAB = pr.ROOT / 'build/hp22'
PIN = '506a4c4181eecc761cd69337ff3a1b2b2f9b3ffc28fca87dc707cd368faf3a33'
require = f.require


def snapshot(path, fresh, counts):
    lines = iter(path.read_text('ascii').splitlines())
    h = next(lines).split()
    n, m, p, k, q, b = map(int, h[6:12])
    require(h[-1] == '-1', 'unmasked stage')
    cust = {int(i): tuple(map(float, attr)) for i, *attr in
            (next(lines).split() for _ in range(n))}
    vehicles = [next(lines).split() for _ in range(m+1)]
    starts = {int(s): tuple(map(float, row)) for s, loc, *row in vehicles}
    commit = {int(loc): int(s) for s, loc, *_ in vehicles if int(s)}
    plan, pool, clean = set(), set(), set()
    known = set()
    for j in range(p+k):
        fields = next(lines).split()
        start, length, *r = map(int, fields if j < p else fields[2:])
        require(length == len(r), 'malformed old column')
        known.update(r)
        seq = tuple(i for i in r if i in cust)
        if not seq:
            counts['empty projected donor'] += 1
            continue
        if len(seq) != len(set(seq)):
            require(j >= p, 'non-elementary prior plan')
            counts['repeated projected donor'] += 1
            continue
        # Original numeric vehicle vs. matching the last commitment in the removed prefix.
        mapped = start
        for i in r:
            if i in cust:
                break
            mapped = commit.get(i, mapped)
        donor = start, mapped, seq
        if j < p:
            plan.add(donor)
        else:
            pool.add(donor)
            if len(r) == len(set(r)):
                clean.add(donor)
            else:
                counts['repeated raw donor now simple'] += 1
    for _ in range(q):
        known.add(int(next(lines).split()[0]))
    previous = set(map(int, next(lines).split()))
    require(not list(lines) and len(previous) == b and known <= previous and
            set(cust)-previous == {fresh}, 'history disclosure')
    return cust, starts, tuple(map(float, h[3:6])), plan, pool, clean


def support(path, cust, starts, depot, counts):
    targets = set()
    for line in path.read_text('ascii').splitlines()[1:]:
        w, key, *ids = line.split()
        route = tuple(map(int, ids))
        start = int(key)
        require(float(w) > 1e-6 and start in starts and set(route) <= cust.keys(), 'target mismatch')
        if len(route) != len(set(route)):
            counts['repeated LP target'] += 1
            continue
        # Every hit reconstructs this exact order at this current start. Check
        # the finished route (not the pre-edit donor) against actual resources.
        f.visit(starts[start], route, cust, depot)
        if len(route) < 2:
            counts['singleton LP target' if route else 'empty LP target'] += 1
            continue
        targets.add((start, route))
    return targets


def coverage(donors, targets, x, mode):
    # A donated suffix does not carry its own vehicle. In a splice, only
    # the left parent contributes the starting point.
    allseq = {s for _, _, s in donors}
    tails = {s[i:] for s in allseq for i in range(len(s))}
    buckets = defaultdict(set)
    for old, mapped, seq in donors:
        key = old if mode == 'same' else mapped if mode == 'commit' else None
        buckets[key].add(seq)
    for start in ({s for s, _ in targets} if mode in ('same', 'commit') else {None}):
        source = buckets[start]
        minus = {s[:j]+s[j+1:] for s in source for j in range(len(s))}
        prefix = {s[:j+1] for s in source for j in range(len(s))}
        suffix = {s[j:] for s in source for j in range(len(s))}
        for t, route in targets:
            if start is not None and t != start:
                continue
            # Testing all insertion positions is equivalent to stripping x
            # from this elementary target and matching the ordered residual.
            r = tuple(i for i in route if i != x)
            direct = r in source
            drop = direct or r in minus
            trim = drop or r in prefix or r in suffix
            def splice(size):
                return any(r[:j] in prefix and r[j:] in tails for j in range(size, len(r)-size+1))
            strong = trim or splice(2)
            yield ('new' if x in route else 'old'), (1, direct, drop, trim, strong, strong or splice(1))


def main(min_n):
    manifest = OUT/'training/useful1/examples.json'
    require(f.sha(manifest) == PIN, 'incorrect training inputs')
    samples = f.read(manifest)
    require(len(samples) == len({row[1] for row in samples}) == 505, 'training size')
    counts = Counter()
    totals = defaultdict(lambda: [0]*6)
    for parent, key, sig, x, files in samples:
        require(pr.SPLIT[parent] == 'train' and key.split('_')[0] == parent, 'training only')
        path = LAB/'inputs'/(key+'.dat')
        require(f.sha(path) == sig, 'snapshot digest')
        if min_n and int(path.read_text('ascii').splitlines()[0].split()[6]) < min_n:
            continue
        counts['states'] += 1
        cust, starts, depot, plan, pool, clean = snapshot(path, x, counts)
        where = LAB/'teach'/key
        meta = f.read(where/'record.json')
        ref = where/meta['folder']/'target17.txt'
        require(meta['status'] == 'Optimal' and meta['split'] == 'train' and
                meta['parent'] == parent and f.sha(ref) == files['target17.txt'], 'teacher digest')
        targets = support(ref, cust, starts, depot, counts)
        planseq = {s for _, _, s in plan}
        extra = {r for r in pool if r[2] not in planseq}
        for label, sources in [('plan', plan), ('pool', pool), ('union', pool | plan),
                               ('pool-only-extra', extra), ('pool-raw-simple', clean)]:
            for mode in ('same', 'commit', 'any', 'sequence'):
                queries = {(None, r) for _, r in targets} if mode == 'sequence' else targets
                for tag, hits in coverage(sources, queries, x, mode):
                    total = totals[label, mode, tag]
                    for i, value in enumerate(hits):
                        total[i] += value
    print('Training only. Min current customer count =', min_n, dict(counts))
    print('same: original key, commit: mapped key, any: any current feasible key, sequence: any with keys collapsed')
    print('new: insert x once. trim: keep one end. splice2/1: ordered prefix + suffix with >=2/1 old ids apiece.')
    print('Cumulative hits. pool excludes plan injections, pool-only-extra also removes orders seen in plan.')
    print('source mode target N direct +drop1 +trim +splice2 +splice1')
    for (label, mode, tag), row in sorted(totals.items()):
        require(row[1:] == sorted(row[1:]) and row[-1] <= row[0], 'coverage accounting')
        print(label, mode, tag, row[0], *(f'{v}({v/row[0]:.1%})' for v in row[1:]))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--min-n', type=int, default=0)
    main(cli.parse_args().min_n)
