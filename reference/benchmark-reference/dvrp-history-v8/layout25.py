"""RouteOpt-layout-v1. Project-generated validation and holdout distributions.

The location families and two-endpoint window sampling draw on RL4CO. These
are new RouteOpt instances, not official RL4CO data. The event model, service
times, discrete grid, capacities, seeds and sampling order are specified here.
No solver, training labels, model scores, network access or seed selection.
"""
from math import floor, isqrt
from pathlib import Path
from random import Random

from build25 import OUT, f, pr
from nds_convert25 import GENERATOR, _event as event, _fingerprint

home = OUT / 'layout'
REPEATS = {'valid': 1, 'test': 4}
FAMILIES = ('R', 'C', 'RC')
SERVICES = (10, 30)
SEED = 'RouteOpt-25-layout-v1|{split}|{family}|{service}|{i}'
URL = 'https://github.com/ai4co/rl4co/blob/dbd18e7a06ef9c8e35f54ab93adf6136ceeffad0/rl4co/envs/'
req = pr.req


def design(split):
    """Return the recipe alone. No instance, old data or lock is opened."""
    req(split in REPEATS and event.VERSION == 'chen_xu_2006_event_v1' and event.SEED == 42, 'recipe')
    size = REPEATS[split] * len(SERVICES) * len(FAMILIES)
    return dict(dataset='RouteOpt-layout-v1', split=split, size=size, indices=list(range(size)),
                source=[URL+'common/distribution_utils.py', URL+'routing/cvrptw/generator.py'],
                attribution='Independent adaptation by RouteOpt, not official RL4CO instances',
                converter=f.sha(Path(__file__)), generator=f.sha(GENERATOR),
                conversion_helpers=f.sha(Path(__file__).with_name('nds_convert25.py')),
                seed_template=SEED, rng='random.Random(int(SHA256(ASCII(template)), 16)) per parent',
                repeats=REPEATS[split], families=list(FAMILIES), services=list(SERVICES),
                order='i from 0, then service, then family. No substitution',
                customers=100, capacity=50, demand=[1, 9], depot=[75, 75], horizon=480,
                layout='R 100 uniform, C clusters 34+33+33, RC 50 uniform then 50 in one cluster',
                centers=[0.2, 0.8], sigma=0.07, grid='clip to [0,1], floor(150*x+0.5), shuffle',
                windows='Per customer draw demand, then two distinct integers in [ceil(t),floor(480-t-service)] where t is distance truncated to 0.1',
                event=event.VERSION, master_seed=event.SEED, replicate=1)


def _rows(rng, family, service):
    centers = () if family == 'R' else ((34, 33, 33) if family == 'C' else (50,))
    points = [(rng.random(), rng.random()) for _ in range(100-sum(centers))]
    for n in centers:
        x, y = rng.uniform(.2, .8), rng.uniform(.2, .8)
        points.extend((rng.gauss(x, .07), rng.gauss(y, .07)) for _ in range(n))

    def grid(z):
        return floor(150*min(1., max(0., z)) + .5)

    points = [(grid(x), grid(y)) for x, y in points]
    rng.shuffle(points)
    rows = [(0, 75, 75, 0, 0, 480, 0)]
    for j, (x, y) in enumerate(points, 1):
        demand = rng.randint(1, 9)
        direct = isqrt(100*((x-75)**2+(y-75)**2))
        lo = (direct+9)//10
        hi = 480-service-lo
        ready, due = sorted(rng.sample(range(lo, hi+1), 2))
        rows.append((j, x, y, demand, ready, due, service))
    return rows


def _case(split, family, service, i, index):
    seed = f.digest(SEED.format(split=split, family=family, service=service, i=i).encode('ascii'))
    rows = _rows(Random(int(seed, 16)), family, service)
    parent = f'layout100_{split}_{family.lower()}{service}_{i}'
    stream = f.digest(f'{event.VERSION}:42:{parent}:1'.encode('ascii'))
    limits = event.bounds(rows, 50)
    header = [parent, 'VEHICLE', 'NUMBER CAPACITY', '100 50', 'CUSTOMER', event.HEADER]
    raw, n = event.render(header+[' '.join(map(str, row)) for row in rows],
                          limits, parent+'_r01', int(stream, 16))
    initial = limits[1:].count(0)
    req(n > 1 and n-1 == 100-initial, 'simultaneous disclosures, no replacement')
    return raw, dict(case=f'd{index:02d}', parent=parent, index=index, split=split, family=family,
                     service=service, i=i, seed_sha256=seed, replicate=1, capacity=50,
                     version=event.VERSION, master_seed=42, stream_sha256=stream, initial=initial,
                     planned=n-1, events_including_zero=n, sha=f.digest(raw), known_layout=False,
                     static_id=_fingerprint(rows, 6), layout_id=_fingerprint(rows, 3),
                     coordinates=_fingerprint(rows, 2))


def _used():
    # Defer imports so nds25 can use this module to construct its own plan.
    from nds25 import identities
    from legacy25 import sources
    used = identities('valid')
    base = OUT / 'nds/valid'
    nds = f.read(base / 'inputs.json')
    req(nds['design']['split'] == 'valid' and len(nds['cases']) == 8, 'need NDS validation')
    for c in nds['cases']:
        p = Path(c['file'])
        req(p.resolve() == p and p.parent == base / 'inputs' and f.sha(p) == c['sha']
            and f.identity(p) == (c['static_id'], c['layout_id'], c['planned']), 'NDS input')
        pts = f.instance(p)[1]
        coords = f.digest(f.encoded(sorted((v[0],v[1]) for k,v in pts.items() if k)))
        req(coords == c['coordinates'], 'NDS coordinates')
    for group in (nds['cases'], sources(200)['cases'].values(), sources(800)['cases'].values()):
        for c in group:
            for key in used:
                used[key].add(c[key])
    return used


def _materialize(split, check, lock=None):
    dest = home / split
    manifest = dest / 'inputs.json'
    req(manifest.resolve() == manifest, 'redirected layout panel')
    spec = design(split)
    if split == 'test':
        req(isinstance(lock, str) and len(lock) == 64, 'lock required')
        raw = (dest / 'lock.json').read_bytes()
        plan = f.read(dest / 'lock.json')
        req(f.digest(raw) == lock == (dest / 'lock.sha256').read_text('ascii').strip()
            and plan['source'] == spec and plan['mode'] == 'external', 'freeze this design first')
    used = _used()
    if split == 'test':
        for c in check_valid()['cases']:
            for key in used:
                used[key].add(c[key])
    cases, blobs = [], []
    for i in range(spec['repeats']):
        for service in SERVICES:
            for family in FAMILIES:
                raw, c = _case(split, family, service, i, len(cases))
                for key in used:
                    req(c[key] not in used[key], 'previous layout, no replacement')
                    used[key].add(c[key])
                path = dest / 'inputs' / (c['parent']+'_r01.txt')
                req(path.resolve() == path, 'redirected instance')
                c['file'] = str(path)
                cases.append(c)
                blobs.append(raw)
    req(len(set(c['seed_sha256'] for c in cases)) == spec['size'], 'seed collision')
    verify = check or manifest.exists()
    panel = dict(design=spec, cases=cases)
    for c, blob in zip(cases, blobs, strict=True):
        path = Path(c['file'])
        f.publish(path, blob, verify)
        req(f.identity(path) == (c['static_id'], c['layout_id'], c['planned']), 'conversion')
    f.publish(manifest, f.encoded(panel), verify)
    return panel


def create_valid():
    return _materialize('valid', False)


def check_valid():
    return _materialize('valid', True)


def create_test(lock):
    """Pass the label returned by nds25.write_lock(home/'test', plan)."""
    return _materialize('test', False, lock)


def check_test(lock):
    return _materialize('test', True, lock)
