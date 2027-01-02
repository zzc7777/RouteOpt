"""RouteOpt windows v1, a supplemental robustness check, never a replacement panel.

Run "python -B windows25.py" for an in-memory validation preview. Only nds25's
explicit actions should publish inputs. No solver calls or downloads here.

New layouts use layout25's RL4CO-inspired coordinates. The timing recipe adapts
Uchoa et al., Generation of the XTW and XLTW Instances, sections 3.1 to 3.3.
These are independent project instances. They use neither official X/XL base
data nor the capacity rule of section 3.4. Stage travel and disclosure use
RouteOpt's existing tenth-unit distance and event_v1.
"""
from math import ceil, floor, hypot
from pathlib import Path
from random import Random
import sys

sys.dont_write_bytecode = True
import layout25
from build25 import HERE, OUT, pr, f
from nds_convert25 import GENERATOR, _event as event, _fingerprint

home = OUT / 'windows'
req = pr.req
REPEATS = {'valid': 1, 'test': 2}
FAMILIES = layout25.FAMILIES
ETAS = (1.6, 3)
WIDTHS = {'Narrow': (.05, .10), 'Medium': (.10, .30)}
SEED = 'RouteOpt-25-windows-v1|{split}|{family}|{eta}|{width}|{i}'
PAPER = 'https://galgos.inf.puc-rio.br/cvrplib/uploads/files/vrptw_challenge/instances.pdf#page=4'
KEYS = ('static_id', 'layout_id', 'coordinates')


def design(split):
    """Recipe only. Does not open or generate any instance."""
    req(split in REPEATS and FAMILIES == ('R', 'C', 'RC') and
        event.VERSION == 'chen_xu_2006_event_v1' and event.SEED == 42, 'recipe')
    size = len(FAMILIES) * len(ETAS) * len(WIDTHS) * REPEATS[split]
    return dict(dataset='RouteOpt-windows-v1', split=split, size=size, indices=list(range(size)),
                role='supplementary robustness analysis only, no replacement of a prior evaluation',
                source=[PAPER, layout25.URL+'common/distribution_utils.py'],
                attribution='RouteOpt adaptation of XTW sections 3.1-3.3 and RL4CO, unofficial',
                converter=f.sha(Path(__file__)), generator=f.sha(GENERATOR),
                conversion_helpers=f.sha(HERE/'nds_convert25.py'), layout_code=f.sha(HERE/'layout25.py'),
                repeats=REPEATS[split], families=list(FAMILIES), etas=list(ETAS),
                widths={k: list(v) for k, v in WIDTHS.items()}, density=1,
                order='i, eta, width (Narrow then Medium), family. No rejection or replacement',
                seed_template=SEED, rng='Random(int(SHA256(ASCII(template + "|" + component)),16))',
                components=['layout','demand','width','center','service'],
                customers=100, capacity=50, demand=[1, 9], depot=[75, 75],
                layout='Use only shuffled coordinates from layout25._rows with service argument 10',
                distance='unrounded Euclidean for generation only',
                horizon='round(eta * (2*dmax + 1))', center='continuous uniform [d,H-d-1]',
                rounding='nearest, ties up. Window endpoints floor and ceil then clip to [0,H]',
                service='Large, round(U[0.02H,0.05H]) then shrink if necessary using equation 3',
                event=event.VERSION, master_seed=42, replicate=1)


def _authorize(lock, spec):
    """Check the exact frozen manifest before constructing any test layout."""
    req(isinstance(lock, str) and len(lock) == 64, 'test needs a frozen windows policy')
    path = home/'test'/'lock.json'
    seal = path.with_suffix('.sha256')
    req(path.resolve() == path and seal.resolve() == seal and
        f.sha(path) == lock == seal.read_text('ascii').strip(), 'invalid windows lock')
    plan = f.read(path)
    req(plan['mode'] == 'external' and plan['source'] == spec and
        plan['count'] == 0 and plan['passes'] == 2 and list(plan['arms']) ==
        ['A', 'R0b4p4P', plan['rule'], plan['candidate']], 'wrong external design')
    for file in (Path(__file__).resolve(), HERE/'layout25.py', GENERATOR, home/'valid'/'inputs.json'):
        req(plan['files'][str(file)] == f.sha(file), 'unpinned source or validation panel')


def _rows(seed, family, eta, width):
    def stream(component):
        return Random(int(f.digest((seed+'|'+component).encode('ascii')), 16))

    # Ignore the old demand and temporal fields, including every old window.
    xy = [r[1:3] for r in layout25._rows(stream('layout'), family, 10)[1:]]
    ds = [hypot(x-75, y-75) for x, y in xy]
    horizon = floor(eta * (2*max(ds)+1) + .5)
    lo, hi = WIDTHS[width]
    demand, widths, centers, services = map(stream, ('demand','width','center','service'))
    windows = []
    for d in ds:
        w = widths.uniform(lo*horizon, hi*horizon)
        # The Random center already satisfies equation 2, no shift is needed.
        c = centers.uniform(d, horizon-d-1)
        windows.append((max(0, floor(c-w/2)), min(horizon, ceil(c+w/2))))
    rows = [(0, 75, 75, 0, 0, horizon, 0)]
    repairs = 0
    for j, ((x,y), d, (e,l)) in enumerate(zip(xy, ds, windows, strict=True), 1):
        s = floor(services.uniform(.02*horizon, .05*horizon)+.5)
        earliest = max(e, d)
        if earliest + s + d > horizon:
            s = floor(horizon-earliest-d)
            repairs += 1
        req(0 <= e < l <= horizon and earliest <= l and s > 0 and
            earliest+s+d <= horizon+1.e-10, 'impossible direct customer trip')
        rows.append((j,x,y,demand.randint(1,9),e,l,s))
    return rows, repairs


def _case(split, family, eta, width, i, index, lock=None):
    req(split in REPEATS and family in FAMILIES and eta in ETAS and width in WIDTHS
        and i in range(REPEATS[split]), 'undeclared stratum')
    if split == 'test':
        _authorize(lock, design(split))
    slot = (i*len(ETAS)+ETAS.index(eta))*len(WIDTHS)+tuple(WIDTHS).index(width)
    req(index == slot*len(FAMILIES)+FAMILIES.index(family), 'unexpected stratum order')
    seed = SEED.format(split=split, family=family, eta=eta, width=width, i=i)
    rows, repairs = _rows(seed, family, eta, width)
    parent = f'windows100_{split}_{family.lower()}_e{int(10*eta)}_{width.lower()}_{i}'
    limits = event.bounds(rows, 50)
    stream = f.digest(f'{event.VERSION}:42:{parent}:1'.encode('ascii'))
    lines = [parent, 'VEHICLE', 'NUMBER CAPACITY', '100 50', 'CUSTOMER', event.HEADER]
    raw, n = event.render(lines+[' '.join(map(str, row)) for row in rows], limits,
                          parent+'_r01', int(stream, 16))
    initial = limits[1:].count(0)
    req(n > 1 and n-1 == 100-initial, 'simultaneous positive disclosure, no replacement')
    return raw, dict(case=f'd{index:02d}', parent=parent, index=index, split=split, family=family,
                     eta=eta, width=width, i=i, seed_sha256=f.digest(seed.encode('ascii')),
                     service='Large', service_repairs=repairs, horizon=rows[0][5], capacity=50,
                     replicate=1, version=event.VERSION, master_seed=42, stream_sha256=stream,
                     initial=initial, planned=n-1, events_including_zero=n, sha=f.digest(raw),
                     known_layout=False, static_id=_fingerprint(rows, 6),
                     layout_id=_fingerprint(rows, 3), coordinates=_fingerprint(rows, 2))


def assert_disjoint(cases, others):
    """Also invoke when a previously unopened panel later publishes its identity metadata."""
    others = list(others)
    for key in KEYS:
        previous = {c[key] for c in others}
        for c in cases:
            req(c[key] not in previous, 'repeated '+key+', no seed substitution')
            previous.add(c[key])


def _development():
    """Use validation cases and old identity metadata only. No Solomon test file."""
    from legacy25 import sources, metadata
    # All four Solomon coordinate sets occur in these eight validation parents.
    cases = list(pr.case_list(pr.MAIN + pr.EXT, 1).values())
    for c in cases:
        p = Path(c['file'])
        c['layout_id'] = f.identity(p)[1]
        c['coordinates'] = _coords(p)
    req(len({c['coordinates'] for c in cases}) == 4, 'incomplete Solomon layout check')
    for name, n in (('layout', 6), ('nds', 8)):
        directory = OUT/name/'valid'
        manifest = directory/'inputs.json'
        req(manifest.resolve() == manifest, 'redirected validation manifest')
        panel = f.read(manifest)
        req(panel['design']['split'] == 'valid' and len(panel['cases']) == n, 'validation manifest')
        for c in panel['cases']:
            p = Path(c['file'])
            req(c['split'] == 'valid' and p.resolve() == p and p.parent == directory/'inputs'
                and f.sha(p) == c['sha'] and _coords(p) == c['coordinates']
                and f.identity(p) == (c['static_id'], c['layout_id'], c['planned']), 'validation input')
            cases.append(c)
    # GH window-3 development days are paired by the same coordinates.
    for size in (200, 800):
        cases.extend(sources(size)['cases'].values())
    cases.extend(metadata()[0])  # v2/v3 lock metadata only
    return cases


def _coords(path):
    points = f.instance(path)[1]
    return f.digest(f.encoded(sorted((v[0],v[1]) for k,v in points.items() if k)))


def _build(split, lock=None):
    spec = design(split)
    if split == 'test':
        _authorize(lock, spec)
    prior = _development()
    if split == 'test':
        validation = check_valid()['cases']
        prior.extend(validation)
        # Other external cohorts may still be unopened. Never generate or open
        # their instances. Check only metadata they have already published.
        for name in ('nds', 'layout'):
            manifest = OUT/name/'test'/'inputs.json'
            if manifest.exists():
                req(manifest.resolve() == manifest, 'redirected metadata')
                published = f.read(manifest)
                req(published['design']['split'] == 'test', 'foreign panel')
                assert_disjoint(validation, published['cases'])
                prior.extend(published['cases'])
    cases, blobs = [], []
    for i in range(REPEATS[split]):
        for eta in ETAS:
            for width in WIDTHS:
                for family in FAMILIES:
                    body, c = _case(split, family, eta, width, i, len(cases), lock)
                    path = home/split/'inputs'/(c['parent']+'_r01.txt')
                    req(path.resolve() == path, 'redirected destination')
                    cases.append(dict(c, file=str(path)))
                    blobs.append(body)
    req(len({c['seed_sha256'] for c in cases}) == spec['size'], 'reused seed')
    assert_disjoint(cases, prior)
    known = f.read(HERE.parent/'dvrp-history-v3/src/hold19.json').values()
    req(not {c['static_id'] for c in cases} & (set(f.PILOT.values()) | {c['static'] for c in known})
        and not {c['layout_id'] for c in cases} & {c['layout'] for c in known}, 'known pilot input')
    return dict(design=spec, cases=cases), blobs


def _materialize(split, check, lock=None):
    manifest = home/split/'inputs.json'
    req(manifest.resolve() == manifest, 'unexpected path')
    panel, blobs = _build(split, lock)
    verify = check or manifest.exists()
    for c, body in zip(panel['cases'], blobs, strict=True):
        p = Path(c['file'])
        f.publish(p, body, verify)
        req(f.identity(p) == (c['static_id'],c['layout_id'],c['planned']), 'event identity')
    f.publish(manifest, f.encoded(panel), verify)
    return panel


def preview_valid():
    return _build('valid')[0]


def create_valid():
    return _materialize('valid', False)


def check_valid():
    return _materialize('valid', True)


def create_test(lock):
    return _materialize('test', False, lock)


def check_test(lock):
    return _materialize('test', True, lock)


if __name__ == '__main__':
    cases = preview_valid()['cases']
    for c in cases:
        print(c['parent'], 'H', c['horizon'], 'initial', c['initial'], 'dynamic', c['planned'],
              'service repairs', c['service_repairs'])
    print('Read-only validation preview', len(cases), 'parents', sum(c['planned'] for c in cases), 'events')
