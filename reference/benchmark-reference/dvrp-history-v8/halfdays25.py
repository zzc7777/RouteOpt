"""Development only. Compare public GH200/800 window 3 with legacy window 1.

From reference/benchmark-reference/dvrp-history-v8:
  python -B halfdays25.py dry-run 800
  python -B halfdays25.py capture 800
  python -B halfdays25.py check 800
  python -B halfdays25.py run 800 --name half800a --methods A R0b4p4T N0b4p4T_grow2
  python -B halfdays25.py verify 800 --name half800a

The v2 reserve18.py sampling and event_v1 rules are unchanged. GH window 3
itself determines the initially known customers. Never force an exact 50%.
Group these days with their window-1 development layouts for sensitivity
analysis. A separate cohort per size, no training, no pooled test claim.

No downloads. Local original files are research inputs only, see
https://galgos.inf.puc-rio.br/cvrplib/en/register/terms . Only capture can
create event files. Only capture and run may solve. The score is for reached
dynamic states after t=0. Inspect days.csv for incomplete or initial stops.
"""
import argparse
from contextlib import contextmanager
from pathlib import Path
import sys

sys.dont_write_bytecode = True
import legacy25 as legacy
from legacy25 import OUT, f, pr, event, req, guard, metadata

ROOT = OUT / 'gh3'
SOURCE = 'https://galgos.inf.puc-rio.br/cvrplib/en/download/instance/'
ORIGIN = 'GH window 3, paired development layout sensitivity only'
CLASSES = ('C1', 'C2', 'R1', 'R2', 'RC1', 'RC2')
# Local static bytes, in the same class order as v2 reserve18.py.
PINS = {
    200: (
        'd5b515c3bc1b94289529038e1ca10e1cb9f0f23f584f7d5cab6dc496f1f098c4',
        '90c487ca3bbfeba5f626f2c5689d3842014846fa8da239b60cfe970a693395b2',
        'cfe68c653e035d8426562e50849c1d7979f1dbe137c0a34376be9ed41c7d6d9a',
        'cd550b32e172be7c0217a72489ddde14ca7855b4497afc1bf9331b2916d4696f',
        '2d3fa60ffc306590d1dd87c1487e20667bf08478f97c91d491c9e581b7918c61',
        '494fd516b725bb707833068799ee48419dfde5be7e110a464b93881fae0392db',
    ),
    800: (
        'd1c9a6d438c97dc4f4ddb48429b44d39dce95019ba311fedf8581ad163c7a90e',
        '7107b93b26082b51562cf4a0f714a05e06a7f777b6444ab3b3a5a728e0b80094',
        'aebe71e1be50c57e7df907ddac28d374708a8343cf9faccd76055eb26f4e5466',
        '4df4506cb9d2b85199302c5d367758c207a505f3008b6641800312c3d21b9e18',
        '3b37f5d7a0b16e1f9a3ad39e07e9447b66f8b323930621131431bc39de381bc7',
        '96f323346a53d44850cb629a90ff58cee96e7dfaa2f1c47d26fd87b0785fcbd3',
    ),
}


def sources(size):
    """Compute the whole cohort in memory. Only read the old panel's lock metadata."""
    prior = legacy.sources(size)
    sealed = metadata()[0]
    req(OUT.resolve() == OUT and ROOT.resolve() == ROOT and
        event.VERSION == 'chen_xu_2006_event_v1' and event.SEED == 42, 'unexpected source or generator')
    ids = [0] + sorted(sorted(range(1, size+1),
                              key=lambda j: f.digest(f'HG{size}:181229:{j}'.encode()))[:100])
    cases, rendered = {}, {}
    for j, (group, pin) in enumerate(zip(CLASSES, PINS[size], strict=True)):
        name = f'{group}_{size//100}_3'
        parent = 'hg_' + name.lower()
        paired = prior['cases'][parent[:-1]+'1']
        raw = ROOT / 'static' / (name+'.txt')
        label = parent + '_d100_r01'   # v2 name denotes 100 selected customers
        path = ROOT / 'inputs' / (label+'.txt')
        req(raw.resolve() == raw and path.resolve() == path and parent not in pr.SPLIT, 'source or split')
        data = raw.read_bytes()
        req(f.digest(data) == pin, 'check raw static SHA for '+name)
        fields = data.decode('ascii').split()
        start = fields.index('CAPACITY')
        cap = int(fields[start+2])
        cells = list(map(int, fields[-7*(size+1):]))
        req(fields[0].upper() == name and cells[::7] == list(range(size+1)), 'wrong name or node IDs')
        rows = [(i, *cells[7*k+1:7*k+7]) for i, k in enumerate(ids)]
        header = [label, 'VEHICLE', 'NUMBER CAPACITY', f'100 {cap}', 'CUSTOMER', event.HEADER]
        stream = f.digest(f'{event.VERSION}:42:{parent}:1'.encode())
        limits = event.bounds(rows, cap)
        content, total = event.render(header + [' '.join(map(str, r)) for r in rows],
                                      limits, label, int(stream, 16))
        initial = limits[1:].count(0)
        planned = total-1
        req(0 < initial < 100 and planned == 100-initial, 'expected mixed, single disclosure days')
        # Match full18.identity in memory. Check the actual file again before capture or replay.
        def identity(length):
            return f.digest(f.encoded(sorted(tuple(map(float, z[1:1+length])) for z in rows[1:])))
        case = dict(parent=parent, case=parent, file=str(path), source=SOURCE+str({200:438,800:618}[size]+10*j),
                    raw_sha=pin, stream_sha=stream, sha=f.digest(content), static_id=identity(6),
                    layout_id=identity(3), coordinates=identity(2), initial=initial, planned=planned,
                    paired=paired['parent'], known_layout=identity(2)==paired['coordinates'])
        req(case['known_layout'], 'different development coordinates from window 1')
        for key in ('parent', 'sha', 'static_id', 'layout_id', 'coordinates'):
            req(all(case[key] != other[key] for other in sealed), 'overlap with sealed panel')
        req(all(case['static_id'] != other['static_id'] for other in prior['cases'].values())
            and case['static_id'] not in f.PILOT.values(), 'duplicate static parent')
        cases[parent] = case
        rendered[path] = content
        print(name, 'initial', initial, 'dynamic', planned, 'shared coordinates with', paired['parent'],
              case['known_layout'], flush=True)
    req(len(cases) == len(set(c['static_id'] for c in cases.values())) == 6, 'incomplete group')
    spec = dict(origin=ORIGIN, size=size, cases=cases, generator=prior['generator'], selection_seed=181229,
                ids=ids, paired_source=prior['manifest'], window=3, master_seed=event.SEED)
    print(ORIGIN, size, 'parents', len(cases), 'layouts', len(set(c['coordinates'] for c in cases.values())),
          'planned', sum(c['planned'] for c in cases.values()), 'SHA', f.digest(f.encoded(spec)), flush=True)
    return spec, rendered


@contextmanager
def development(cases):
    """Keep the legacy driver and all receipts intact. Scope the new provenance to this call."""
    original, hashes = legacy.ORIGIN, legacy.hashes
    script = Path(__file__).resolve()

    def artifacts(files):
        return {**hashes(files), str(script): f.sha(script)}

    with legacy.exposed(cases):
        try:
            legacy.ORIGIN, legacy.hashes = ORIGIN, artifacts
            yield
        finally:
            legacy.ORIGIN, legacy.hashes = original, hashes


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument('action', choices=('dry-run', 'capture', 'check', 'run', 'verify'))
    cli.add_argument('panel', choices=('200', '800'))
    cli.add_argument('--name')
    cli.add_argument('--count', type=int, choices=range(101), metavar='0..100',
                     help='planned quantiles per day, 0 for all reached (default)')
    cli.add_argument('--pack', type=int, choices=range(1,41), metavar='1..40')
    cli.add_argument('--passes', type=int, choices=(1,2))
    cli.add_argument('--methods', nargs='+')
    args = cli.parse_args()
    if args.action in ('run', 'verify') and not args.name:
        cli.error('run and verify require --name')
    if args.action == 'run':
        if (not args.methods or args.methods[0] != 'A' or
                len(set(args.methods)) != len(args.methods) or len(args.methods) < 2):
            cli.error('use --methods A ... and distinct methods')
        args.count, args.pack, args.passes = args.count or 0, args.pack or 12, args.passes or 2
    size = int(args.panel)
    home = OUT / 'cohorts' / f'half{size}'
    req(home.resolve() == home, 'redirected development cohort')
    spec, rendered = sources(size)
    if args.action == 'dry-run':
        declared = sum(len(legacy.anchors(c['planned'], args.count or 0)) for c in spec['cases'].values())
        print('Read-only. Planned quantiles', declared, 'cohort', home.name)
        return
    with f.exclusive(OUT), development(spec['cases']):
        if args.name:
            run = OUT / 'runs' / pr.checked(args.name)
            req(run.resolve() == run, 'redirected run')
            if run.exists():
                req(f.read(run/'plan.json')['cohort'] == home.name, 'run name belongs to another cohort')
        guard(args.action in ('capture', 'run'))
        for c in spec['cases'].values():
            path = Path(c['file'])
            f.publish(path, rendered[path], args.action != 'capture')
            req(f.identity(path) == (c['static_id'], c['layout_id'], c['planned']), 'converted input identity')
        legacy.execute(home, spec, args)


if __name__ == '__main__':
    main()
