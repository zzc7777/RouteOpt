"""Exact sparse 3-customer + 1-vehicle separation on a rational root point."""
from collections import Counter
from itertools import combinations
from math import lcm

from audit_snapshot import Row, ids, require


def triple_rows(point):
    """Return every strictly violated definition and its exact scaled violation.
    Positive internal row IDs denote customers. Negative IDs denote external starts.
    """
    point.verify()
    require(min(point.customers)>0 and all(k>0 for k in point.starts),'expected positive IDs')
    scale = lcm(*(x.denominator for x in point.x))
    vehicles = tuple(-k for k in point.starts)
    universe = point.customers + vehicles
    mass = Counter()
    repeats, light = [], set()
    for r,x in zip(point.routes,point.x):
        if not x:
            continue
        w = int(x*scale)
        hits = Counter(r.path)
        if r.start:
            hits[-r.start] = 1
        base = sorted(hits)
        for size in (1,2,3):
            for s in combinations(base,size):
                mass[s] += w
        # Three distinct light rows or three light hits with multiplicity.
        light.update(combinations(base,3))
        repeated = {i for i in hits if hits[i]>=2}
        if repeated:
            repeats.append((hits,w,repeated))
        for i in repeated:
            other = [a for a in universe if a!=i]
            if hits[i]>=3:
                light.update(tuple(sorted((i,j,h))) for j,h in combinations(other,2))
            else:
                for j in base:
                    if i!=j:
                        light.update(tuple(sorted((i,j,h))) for h in other if j!=h)
    stats = Counter(scored=0,ng_corrected=0)
    rows = {}
    for t in sorted(light):
        if t[1]<0:  # at least two vehicles
            continue
        for h in point.customers if t[0]<0 else vehicles:
            if h in t:
                continue
            stats['scored'] += 1
            v = mass[t]-mass[h,]
            v += sum(mass[tuple(sorted((h,i)))] for i in t)
            v -= sum(mass[tuple(sorted((h,i,j)))] for i,j in combinations(t,2))
            selected = t+(h,)
            touched = False
            for hits,w,repeated in repeats:
                if repeated.isdisjoint(selected):
                    continue
                touched = True
                actual = sum(hits[i] for i in t)-hits[h]
                clipped = sum(i in hits for i in t)-int(h in hits)
                v += w*(actual//3-clipped//3)
            stats['ng_corrected'] += int(touched)
            if v>0:
                c = tuple(sorted(i for i in selected if i>0))
                k, = (-i for i in selected if i<0)
                weights = tuple(1+int(i==h) for i in c+(-k,))
                rows[Row(c,(k,),3,weights)] = v
    return rows,scale,dict(stats)


def dense_triples(n, starts, signed_support, tolerance, winners=None):
    """Evaluate all 4*m*binom(n,3) definitions on an actual signed solver snapshot.

    No seeds, co-visit filter, gain decomposition, truncation, or selection
    rules. Check the distance to the numerical admission threshold separately.
    If provided, winners must agree on all customer sets and attain the maximum
    for each, allowing tied vehicles and heavy rows.
    """
    from itertools import islice
    import numpy as np

    vehicles = sorted(starts - {0})
    if n < 3 or not vehicles:
        require(not winners, 'unexpected winners without triples')
        return 0, 0, 0, 0
    require(np.isfinite(tolerance) and tolerance >= 0, 'invalid violation tolerance')
    require(len(signed_support) > 0, 'missing three-customer support')
    a = np.zeros((n+1, len(signed_support)), dtype=np.int32)
    b = np.zeros((len(vehicles), len(signed_support)), dtype=np.int32)
    x = np.empty(len(signed_support))
    for j, (route, weight, visits) in enumerate(signed_support):
        require(len(route.path) < 2**29 and route.start in starts and np.isfinite(weight),
                'invalid signed column')
        for i, count in visits.items():
            require(1 <= i <= n, 'customer outside local stage')
            a[i, j] = count
        if route.start:
            b[vehicles.index(route.start), j] = 1
        x[j] = weight
    triples = combinations(range(1, n+1), 3)
    size = max(1, 1_000_000//b.size)
    examined, positive, definitions = 0, 0, 0
    while block := list(islice(triples, size)):
        indices = np.asarray(block)
        counts = a[indices]
        base = counts.sum(axis=1, dtype=np.int32)
        won = np.zeros(len(block), dtype=bool)
        matrices = {}
        for slot in (-1, 0, 1, 2):
            # slot -1 assigns numerator two to the vehicle.
            customers = base if slot < 0 else base + counts[:, slot, :]
            numerator = customers[:, None, :] + (2*b if slot < 0 else b)[None, :, :]
            numerator //= 3
            scores = np.einsum('bmr,r->bm', numerator, x) - 1.
            if winners is not None:
                matrices[slot] = scores
            require(float(np.min(np.abs(scores-tolerance))) > 1.e-10,
                    'near a violation threshold; check the original numbers at higher precision')
            violated = scores > tolerance
            won |= violated.any(axis=1)
            definitions += int(np.count_nonzero(violated))
        if winners is not None:
            best = np.maximum.reduce([m.max(axis=1) for m in matrices.values()])
            for index in np.flatnonzero(won):
                base_key = block[index]
                require(base_key in winners, f'missing violated triple {base_key}')
                start,weights,claimed = winners[base_key]
                require(start in vehicles and sorted(weights)==[1,1,1,2], 'invalid 3+1 assignment')
                slot = weights.index(2)
                value = matrices[-1 if slot==3 else slot][index,vehicles.index(start)]
                require(value>tolerance and abs(value-claimed)<1.e-9 and abs(value-best[index])<1.e-9,
                        f'wrong winner or score for {base_key}')
        examined += len(block)
        positive += int(np.count_nonzero(won))
    require(winners is None or len(winners)==positive, 'spurious triple in probe')
    return examined, examined*4*len(vehicles), positive, definitions


def explain_seeds(p,trace,triples):
    cols = [(r,float(raw['x'])) for r,raw in zip(p.routes,trace['COL']) if float(raw['x'])>0]
    together = Counter()
    score = Counter()
    seeds = set()
    for k in (0,)+p.starts:
        hits, joint = Counter(),Counter()
        for r,w in cols:
            if r.start!=k:
                continue
            base = sorted(set(r.path))
            for i in base:
                hits[i] += w
            for a in combinations(base,2):
                joint[a] += w
                together[a] += w
        if k==0:
            continue
        ranked = []
        for a in combinations(sorted(hits),2):
            amount = min(hits[i]-joint[a] for i in a)
            score[a] = max(score[a],amount)
            if amount>0:
                ranked.append((-amount,a))
        seeds.update(pair for _,pair in sorted(ranked)[:int(trace['ROOT'][0]['pairs'])])
    # This coverage diagnostic intentionally checks the source-driven branch
    # only. It must not credit a seed injected by the fallback rule.
    require(len(seeds)>=int(trace['ROOT'][0]['pairs']) and len(seeds)==int(trace['END'][0]['seeds']),
            'seed mismatch or fallback seeds present')
    allowed = set()
    ranked = []
    for triple in combinations(p.customers,3):
        pairs = list(combinations(triple,2))
        if seeds.intersection(pairs):
            allowed.add(triple)
            connected = sum(together[a]>0 for a in pairs)>=2
            value = 0.
            for pair in pairs:
                value += score[pair]
            ranked.append((not connected,-value,triple))
    order = [c for _,_,c in sorted(ranked)]
    visited = {tuple(p.customers[i-1] for i in ids(r['c'])) for r in trace['VISIT']
               if len(ids(r['c']))==3 and r['d']=='1'}
    require(visited==set(order[:int(trace['ROOT'][0]['beam'])]), 'observed beam mismatch')
    positive = {r.c for r in triples}
    return dict(seeds=len(seeds),generated=len(order),positive=len(positive),
                reachable=len(positive&allowed),visited=len(visited),hit=len(visited&positive),
                earliest=next((j for j,c in enumerate(order,1) if c in positive),None),
                unrestricted_seeds=sum(any(score[pair]>0 for pair in combinations(c,2)) for c in positive),
                positive_connected=sum(sum(together[a]>0 for a in combinations(c,2))>=2 for c in positive))
