"""Previously used GH200 and GH800 subsets, six 100-customer validation days each.

Examples (from this directory, Python 3.11+):
  python -B legacy25.py inspect 200
  python -B legacy25.py capture 800
  python -B legacy25.py check 800
  python -B legacy25.py run 800 --name gh800dev --count 0 --methods A R0b4p4T N0b4p4T_grow2
  python -B legacy25.py verify 800 --name gh800dev

inspect/prepare are read-only. The two cohorts are never combined. Only capture
and run may solve, and neither downloads data. Use this entry point for verify
so that the public, previously exposed parents are checked before panel25.
"""
import argparse
from contextlib import contextmanager
import math
from pathlib import Path
from types import SimpleNamespace

from build25 import OUT, HERE, f, pr, guard
from holdout25 import metadata
from nds_convert25 import GENERATOR, _event as event

req = pr.req
V2 = HERE.parent / 'dvrp-history-v2/src'
PANELS = {
    200: ('hg100', 'hg18.json', '5ac13802b8502fc105bfe22c17407c67e44b24b213dc878334d4507551203bdf'),
    800: ('gh800', 'check800.json', '3dd903212454106f58eb42bdb55bd48546749fdca90cd735d03bf8df5b46b0e1'),
}
ORIGIN = 'previously exposed GH subset, development only'


def sources(size):
    """Verify raw data, original selection, event_v1 conversion, and v2 identities."""
    folder, pinfile, sha = PANELS[size]
    root = pr.ROOT / 'build/hp18' / folder
    manifest = root / 'sources.json'
    req(manifest.resolve() == manifest and f.sha(manifest) == sha, 'unexpected legacy manifest')
    data = f.read(manifest)
    pins = f.read(V2 / pinfile)
    expected = f.HG if size == 200 else f.HG800
    req(data['event_v1_sha'] == f.sha(GENERATOR) and event.SEED == 42, 'changed event generator')
    ids = [0] + sorted(sorted(range(1, size + 1),
                               key=lambda j: f.digest(f'HG{size}:181229:{j}'.encode()))[:100])
    # Use only the legacy lock metadata. Do not follow any of its instance paths.
    sealed = metadata()[0]
    cases = {}
    for r, name in zip(data['records'], pins, strict=True):
        parent = 'hg_' + name.lower()
        label = parent + '_d100_r01'
        source = root / 'static' / (name + '.txt')
        path = root / 'inputs' / (label + '.txt')
        req(name.endswith(f'_{size // 100}_1') and parent == r['parent'] and parent not in pr.SPLIT
            and source.resolve() == source and path.resolve() == path and root / r['file'] == path
            and r.get('ids', data.get('ids')) == ids, 'unexpected legacy input')
        raw = source.read_bytes()
        req(f.digest(raw) == pins[name] == r['input_sha' if size == 200 else 'raw_sha'], 'static SHA')
        text = raw.decode('ascii').split()
        cap = int(text[text.index('CAPACITY') + 2])
        cells = list(map(int, text[-7 * (size + 1):]))
        req(text[0].upper() == name and cells[::7] == list(range(size + 1)), 'static customer IDs')
        rows = [(j, *cells[7*i+1:7*i+7]) for j, i in enumerate(ids)]
        key = f.digest(f'{event.VERSION}:42:{parent}:1'.encode())
        header = [label, 'VEHICLE', 'NUMBER CAPACITY', f'100 {cap}', 'CUSTOMER', event.HEADER]
        limits = event.bounds(rows, cap)
        converted, events = event.render(header + [' '.join(map(str, z)) for z in rows],
                                         limits, label, int(key, 16))
        req(key == r['stream_sha'] and path.read_bytes() == converted and
            f.digest(converted) == r['output_sha' if size == 200 else 'input_sha'], 'event_v1 mismatch')
        static, layout, planned = f.identity(path)
        coords = f.digest(f.encoded(sorted(tuple(float(v) for v in z[1:3]) for z in rows[1:])))
        req(planned == events - 1 == r['dynamic'] == 100 - limits[1:].count(0)
            and static == expected[parent], 'different parent or simultaneous disclosures')
        if size == 800:
            req((r['static'], r['layout']) == (static, layout) and
                r['coordinates'] == f.digest(f.encoded(sorted(z[1:3] for z in rows[1:]))), 'v2 layout')
        case = dict(parent=parent, case=parent, file=str(path), source=r['source'], sha=f.digest(converted),
                    static_id=static, layout_id=layout, coordinates=coords, planned=planned, known_layout=True)
        for field in ('parent', 'sha', 'static_id', 'layout_id', 'coordinates'):
            req(all(case[field] != other[field] for other in sealed), 'overlap with sealed panel')
        cases[parent] = case
    req(cases.keys() == expected.keys() and len(cases) == 6, 'incomplete historical sample')
    print(ORIGIN, size, 'parents', len(cases), 'layouts', len({c['coordinates'] for c in cases.values()}),
          'planned', sum(c['planned'] for c in cases.values()), 'source SHA', sha, flush=True)
    return dict(origin=ORIGIN, size=size, cases=cases, manifest=sha, generator=data['event_v1_sha'])


@contextmanager
def exposed(cases):
    # panel25 and audit25 both check the v1 validation map. Scope this extension
    # to the six exact pinned inputs in this process. The v1 file stays intact.
    old = pr.SPLIT
    req(not old.keys() & cases.keys(), 'collision with existing parent')
    pr.SPLIT = dict(old, **dict.fromkeys(cases, 'val'))
    try:
        yield
    finally:
        pr.SPLIT = old


def anchors(n, count):
    """Quantiles of planned events; an unreached event has no replacement."""
    k = min(count or n, n)
    return {1 + (2*i+1)*n // (2*k) for i in range(k)}


def selected(home, cases, count):
    import panel25
    expected = {name: anchors(c['planned'], count) for name, c in cases.items()}
    states = {k: v for k, v in panel25.panel(home, 0).items() if v['stage'] in expected[v['parent']]}
    req(states, 'no selected event reached')
    return states, sum(map(len, expected.values()))


def hashes(artifacts):
    import panel25
    files = [Path(__file__).resolve(), Path(panel25.__file__), HERE/'audit25.py', HERE/'holdout25.py',
             HERE/'nds_convert25.py', HERE/'join25.inc', GENERATOR]
    return {**artifacts, **{str(p): f.sha(p) for p in files}}


def plan_for(home, spec, args):
    import panel25
    # Retain panel25's interleaving and order reversal. Filter entire packs in
    # place so that a timeout never changes which quantiles were requested.
    plan = panel25.controls(home, SimpleNamespace(**{**vars(args), 'count': 0}))
    sel, declared = selected(home, spec['cases'], args.count)
    schedule = []
    for p, keys, order in plan['schedule']:
        keep = [k for k in keys if k in sel]
        if keep:
            schedule.append([p, keep, order])
    plan.update(origin=ORIGIN, size=spec['size'], hashes=hashes(plan['hashes']), states=sel,
                count=args.count, pack=args.pack, declared=declared, schedule=schedule)
    return plan


def report(home, run, spec, plan, days, verify):
    """Verify archived receipts, scores, optima and stored summaries independently."""
    import audit25
    rows, checked = audit25.validate(run.name)
    req(checked == plan, 'changed run')
    bounds = f.read(home / 'verified_bounds.json')
    summary = f.read(run / 'summary.json')
    req(summary.keys() == plan['arms'].keys(), 'incomplete summary')
    base = {(t['block'], t['pass_id']): t for t in rows if t['arm'] == 'A'}
    req(set(base) == {(k, str(p)) for k in plan['states'] for p in range(1, plan['passes']+1)},
        'missing or repeated pass')
    metrics = {}
    for arm, z in summary.items():
        part = [t for t in rows if t['arm'] == arm]
        lost = gained = 0
        for t in part:
            ok = t['status'] == 'Optimal'
            ref = base[t['block'], t['pass_id']]['status'] == 'Optimal'
            lost += ref and not ok
            gained += ok and not ref
            if t['block'] in bounds and ok:
                f.close(t['ub'], bounds[t['block']])
        total = math.fsum(float(t['score']) for t in part)
        f.close(total, z['score'])
        f.close(z['saving'], 100*(1-total/summary['A']['score']))
        req(len(part) == z['count'] == len(base) and z['optimal'] == sum(t['status']=='Optimal' for t in part)
            and lost == z['lost'] and gained == z['gained'], 'proof counts')
        metrics[arm] = dict(mean_pass_score45_s=total/plan['passes'], saving_pct=z['saving'],
                            optimal=z['optimal'], lost=lost, gained=gained)
    result = dict(origin=ORIGIN, cohort=home.name, name=run.name, passes=plan['passes'],
                  planned=sum(c['planned'] for c in spec['cases'].values()),
                  reached=sum(d['reached'] for d in days), completed=sum(d['complete'] for d in days),
                  declared=plan['declared'], selected=len(plan['states']), arms=metrics,
                  files={n: f.sha(run / n) for n in ('plan.json', 'trials.csv', 'summary.json')})
    f.publish(home / 'reports' / (run.name + '.json'), f.encoded(result), verify)
    print('Validation events', result['selected'], '/', result['declared'], 'cold days',
          result['completed'], '/', len(days), 'passes', plan['passes'], flush=True)
    for m, metric in metrics.items():
        print(m, 'mean pass %.4f s, saving %.2f%%, lost' % (metric['mean_pass_score45_s'],
              metric['saving_pct']), metric['lost'])
    print('Detailed audit below sums both passes when repeated.')
    audit25.summarize([(rows, checked)])


def execute(home, spec, args):
    import panel25
    import run25
    capture = home / 'capture.json'
    spec.update(environment=panel25.RECORD, rep=1, limit=f.LIMIT, args=pr.PARAMS)
    if args.action == 'capture':
        archives = hashes(run25.fingerprint({'A': run25.flags('A')}))
        run25.archive(archives, False)
        f.publish(capture, f.encoded(dict(spec, hashes=archives)))
        panel25.capture(home, spec, False)
        return
    locked = f.read(capture)
    req(locked == dict(spec, hashes=locked['hashes']), 'changed historical inputs')
    run25.archive(locked['hashes'], True)
    days = panel25.capture(home, locked, True)
    if args.action == 'check':
        return
    req(args.name, '--name required')
    run = OUT / 'runs' / pr.checked(args.name)
    req(run.resolve() == run, 'redirected run')
    verify = args.action == 'verify'
    if verify:
        plan = f.read(run / 'plan.json')
        req(plan['origin'] == ORIGIN and plan['cohort'] == home.name and plan['size'] == spec['size']
            and plan['kind'] == 'validation' and plan['capture'] == f.sha(capture)
            and plan['source'] == f.sha(home / 'states.json'), 'wrong cohort')
        selected_states, declared = selected(home, spec['cases'], plan['count'])
        req(plan['states'] == selected_states and plan['declared'] == declared, 'wrong selection')
        for key, requested in vars(args).items():
            if key in ('count', 'pack', 'passes', 'methods') and requested is not None:
                req((list(plan['arms']) if key == 'methods' else plan[key]) == requested, 'changed ' + key)
        run25.archive(plan['hashes'], True)
    else:
        plan = plan_for(home, spec, args)
        run25.archive(plan['hashes'], False)
        f.publish(run / 'plan.json', f.encoded(plan))
        run25.fixed(run, plan, False)
    report(home, run, spec, plan, days, verify)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', choices=('inspect', 'prepare', 'capture', 'check', 'run', 'verify'))
    cli.add_argument('panel', choices=('200', '800', 'legacy200', 'legacy800'))
    cli.add_argument('--name')
    cli.add_argument('--count', type=int, choices=range(101), metavar='0..100',
                     help='per parent planned event quantiles, 0 for all reached (default)')
    cli.add_argument('--pack', type=int, choices=range(1,41), metavar='1..40')
    cli.add_argument('--passes', type=int, choices=(1,2))
    cli.add_argument('--methods', nargs='+')
    args = cli.parse_args()
    size = int(args.panel.removeprefix('legacy'))
    if args.action == 'run':
        if not args.methods or not args.name:
            cli.error('run requires --name and --methods A ...')
        args.count = args.count or 0
        args.pack = args.pack or 12
        args.passes = args.passes or 2
    if args.action == 'verify' and not args.name:
        cli.error('verify requires --name')
    spec = sources(size)
    if args.action in ('inspect', 'prepare'):
        return
    home = OUT / 'cohorts' / f'legacy{size}'
    req(home.resolve() == home, 'redirected validation cohort')
    with f.exclusive(OUT), exposed(spec['cases']):
        guard(args.action in ('capture', 'run'))
        execute(home, spec, args)


if __name__ == '__main__':
    main()
