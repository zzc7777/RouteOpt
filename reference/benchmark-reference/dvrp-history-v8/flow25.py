"""Independent 100-customer validation days. Python 3.11+, no test panels.

Examples from the project root (replace flow25.py with its relative path):
  python -B flow25.py plan 800 --methods A R0b4p4P R0b4p4T N0b4p4T_grow2
  python -B flow25.py run 800 --name days800 --passes 2 --methods A R0b4p4P R0b4p4T N0b4p4T_grow2
  python -B flow25.py verify 800 --name days800

Other choices: 200, nds-valid, layout-valid, half200, half800. The last two
are public GH window-3 days paired by layout with window 1. They need the
static files in build/hp25/gh3/static, but no prior cold capture. A real run
publishes missing event files using the exact halfdays25 conversion.
plan and run --dry-run never
launch a solver or publish any file. Only run launches jobs, one fresh day
per process, with capacity checks between jobs. Resume an unchanged run with
the identical command. A global build/hp25/STOP pauses before another job.

Output in build/hp25/flows/<panel>/<name>. days.csv and events.csv include
stops. summary.json first compares completions across all requested passes.
Times and distances there are sums of within-parent means over parents that
ALL arms completed on EVERY pass. dyn_s is actual positive-stage BP + copy,
not a fixed-state score or a sum of 45-second penalties. total_s includes t0.
outer_s also includes startup and logging. A different optimum may change the
next vehicle state, so compare objective values only at identical states.
"""
import argparse
from pathlib import Path
import re
import sys
from types import SimpleNamespace

sys.dont_write_bytecode = True
from build25 import HERE, OUT, BASE, EXE, f, pr, guard
import legacy25
import run25

req = pr.req
# SHA-256 of ordered (parent, input, static, layout, coordinate, count) tuples.
# Development only. The half panels also check external lock metadata for
# overlap. No held-out instances, replay states, cold solutions or downloads.
PINS = {
    '200': '8b4db0f2b01ee2717cc391e9d432962c07f788770fe9702c943f7ad3eca32ac4',
    '800': 'c6408278255a1fd6b3c8e0ab002caf876f29b34f785a328f1506006a3b706a54',
    'nds-valid': '522b6fb694d094f2520655c07d87b87eae2ee5f87418bb3a72ce8b60202e9762',
    'layout-valid': '16fb4d40f6a05a817bb68c28b187668ba3bf732d5ed71befba57b683de2e3159',
    'half200': 'af23223ea995807e9a13486f5ff780f8c33b1ead08d45c936c8d93ec8c6bfff5',
    'half800': '33f75d89c9c4cc35521b1b03323f557c995d16c5907345c20a90e4bdb2239963',
}
KEYS = ('parent', 'sha', 'static_id', 'layout_id', 'coordinates', 'planned')


def digest(path):
    req(path.resolve() == path and path.is_file(), 'missing or redirected file '+str(path))
    return f.sha(path)


def gh_cases(size):
    """Check static inputs against v2 pins and event bytes against legacy25."""
    folder, source_pins, expected = legacy25.PANELS[size]
    source = pr.ROOT / 'build/hp18' / folder
    manifest = source / 'sources.json'
    capture = OUT / 'cohorts' / f'legacy{size}' / 'capture.json'
    req(digest(manifest) == expected, 'legacy source index')
    info = f.read(manifest)
    meta = f.read(capture)
    req(meta['size'] == size and meta['manifest'] == expected and meta['rep'] == 1
        and meta['generator'] == info['event_v1_sha'] == digest(legacy25.GENERATOR),
        'legacy input version')
    pins = f.read(legacy25.V2 / source_pins)
    identities = f.HG if size == 200 else f.HG800
    cases = []
    for name, row in zip(pins, info['records'], strict=True):
        parent = 'hg_' + name.lower()
        case = meta['cases'][parent]
        path = source / 'inputs' / (parent + '_d100_r01.txt')
        req(parent == case['parent'] == case['case'] == row['parent']
            and case['static_id'] == identities[parent]
            and source / row['file'] == path and Path(case['file']) == path
            and case['sha'] == row['output_sha' if size == 200 else 'input_sha']
            and row['dynamic'] == case['planned'], 'changed validation input '+parent)
        req(pins[name] == row['input_sha' if size == 200 else 'raw_sha'] ==
            digest(source/'static'/(name+'.txt')), 'original parent '+parent)
        cases.append(dict(case, replicate=1))
    req(len(cases) == len(meta['cases']) == 6, 'expected six legacy parents')
    return cases, dict(capture=digest(capture), source=expected, generator=meta['generator'])


def synthetic_cases(panel):
    """Only the existing validation manifest and its parent inputs are used."""
    name = panel.removesuffix('-valid')
    home = OUT / name / 'valid'
    manifest = home / 'inputs.json'
    raw = f.read(manifest)
    design, rows = raw['design'], raw['cases']
    req(design['split'] == 'valid' and design['generator'] == digest(legacy25.GENERATOR),
        'wrong event recipe')
    source = dict(manifest=digest(manifest), generator=design['generator'])
    if name == 'nds':
        import nds_data25 as data
        path, _, size, blob = data.source('valid')
        req(design['release'] == data.revision and design['git_blob'] == blob
            and digest(path) == raw['digest'] == data.verify(path.read_bytes(), size, blob),
            'NDS validation tensor')
        source['static'] = raw['digest']
        req([c['index'] for c in rows] == list(range(62, 1000, 125)), 'NDS sample')
    else:
        import layout25
        req(design == layout25.design('valid'), 'layout recipe')
        for c in rows:
            body, original = layout25._case('valid', c['family'], c['service'], c['i'], c['index'])
            req(c == dict(original, file=c['file']) and f.digest(body) == c['sha'], 'layout parent')
    for j, c in enumerate(rows):
        req(c['case'] == f'd{j:02d}' and c['split'] == 'valid' and c['replicate'] == 1
            and re.fullmatch(name+r'100_valid_[a-z0-9_]+', c['parent'])
            and Path(c['file']) == home/'inputs'/(c['parent']+'_r01.txt'), 'non-validation case')
    return rows, source


def inputs(panel, generated=None):
    req(panel in PINS, 'only predeclared development panels')
    pending = {}
    if panel.startswith('half'):
        import halfdays25
        spec, pending = halfdays25.sources(int(panel[4:]))
        rows = [dict(case, replicate=1) for case in spec['cases'].values()]
        source = dict(manifest=f.digest(f.encoded(spec)), generator=spec['generator'],
                      paired_source=spec['paired_source'], window=3)
    else:
        rows, source = gh_cases(int(panel)) if panel.isdigit() else synthetic_cases(panel)
    token = f.digest(f.encoded([[c[key] for key in KEYS] for c in rows]))
    req(token == PINS[panel], 'wrong parent list, order or event version')
    cases = {}
    for case in rows:
        k, path = case['parent'], Path(case['file'])
        if path in pending and generated is not None and not path.exists():
            # Use the same full18.instance and identity checks before any I/O.
            # Verify always requires the immutable event file that was run.
            payload = pending[path]
            got, path = f.digest(payload), SimpleNamespace(read_text=payload.decode)
        else:
            got = digest(path)
        req(got == case['sha'] and f.identity(path) ==
            (case['static_id'], case['layout_id'], case['planned']), 'changed input '+k)
        _, pts, times = f.instance(path)
        req(len(pts) == 101 and len(times)-1 == sum(v[-1] > 0 for v in pts.values())
            and k not in cases and k not in pr.SPLIT, 'not an independent single-arrival input')
        cases[k] = case
    if generated is not None:
        generated.update(pending)
    return cases, dict(source, panel_id=token)


def schedule(cases, methods, passes):
    req(passes in (1, 2) and len(set(methods)) == len(methods) >= 2 and methods[0] == 'A',
        'start with A, list at least two distinct methods')
    tasks = []
    for i, parent in enumerate(cases):
        offset = i % len(methods)
        tasks.append([1, parent, methods[offset:]+methods[:offset]])
    if passes == 2:
        tasks += [[2, parent, order[::-1]] for _, parent, order in tasks[::-1]]
    return tasks


def protocol(panel, methods, passes, cases, source):
    tasks = schedule(cases, methods, passes)
    arms = {m: run25.flags(m, trace=False, day=True) for m in methods}
    req(len({f.digest(f.encoded(a)) for a in arms.values()}) == len(arms), 'equivalent method flags')
    req(all(v['HP_DAY20'] == '1' and not {'HP_TEACH','HP_CAPTURE','HP_REPLAY','HP_TRACE25'} & v.keys()
            for v in arms.values()), 'unexpected day environment')
    hashes = run25.fingerprint(arms)
    files = [Path(__file__).resolve(), Path(legacy25.__file__), HERE/'nds_convert25.py',
             pr.BENCH/'dvrp-history-v5/src/recheck21.py', Path(pr.run20.__file__)]
    if panel.startswith('half'):
        files.extend([HERE/'halfdays25.py', HERE/'holdout25.py', legacy25.GENERATOR])
    elif not panel.isdigit():
        files.append(HERE/('nds_data25.py' if panel == 'nds-valid' else 'layout25.py'))
    hashes.update({str(p): digest(p) for p in files})
    return dict(schema=1, kind='day', trace=False, panel=panel, source=source,
                args=pr.PARAMS, limit=f.LIMIT, cases=cases, arms=arms, passes=passes,
                hashes=hashes, schedule=tasks)

def show(home, spec):
    n = len(spec['arms'])
    planned = sum(c['planned'] for c in spec['cases'].values())
    print(home, flush=True)
    print(spec['panel'], 'development only, parents', len(spec['cases']),
          'independent days', len(spec['schedule'])*n,
          'maximum positive-time solves', planned*n*spec['passes'])
    print('Plan SHA256', f.digest(f.encoded(spec)))
    print('Binary SHA256', spec['hashes'][str(EXE)])
    for p, key, order in spec['schedule']:
        print(p, key, *order)


def check_plan(spec, panel, cases, source):
    req(spec['schema'] == 1 and spec['kind'] == 'day' and spec['trace'] is False
        and spec['panel'] == panel and spec['source'] == source and spec['cases'] == cases
        and spec['limit'] == f.LIMIT == 45 and spec['args'] == pr.PARAMS
        and spec['schedule'] == schedule(cases, list(spec['arms']), spec['passes']),
        'flow plan changed')
    hashes = spec['hashes']
    if panel.startswith('half'):
        req(all(str(path) in hashes for path in
                (HERE/'halfdays25.py', HERE/'holdout25.py', legacy25.GENERATOR)),
            'missing window-3 generation code')
    req(str(EXE) in hashes and str(EXE.with_name('cplex2210.dll')) in hashes
        and str(Path(__file__).resolve()) in hashes and str(BASE/'digests.json') in hashes
        and all(re.fullmatch('[0-9a-f]{64}', v) for v in hashes.values()), 'missing software identity')
    for name, flags in spec['arms'].items():
        req(re.fullmatch(r'A|[RN][0-9A-Za-z_-]+', name) and flags.get('HP_DAY20') == '1'
            and flags.get('HP_ARM10') == 'A' and flags.get('HP_METHOD') == ('cold' if name == 'A' else 'record')
            and not {'HP_TEACH','HP_CAPTURE','HP_REPLAY','HP_TRACE25'} & flags.keys(),
            'invalid day flags')
        if name != 'A':
            req(flags.get('HP_EDIT25') == ('net' if name.startswith('N') else 'rule'), 'policy class')
        if name.startswith('N'):
            req(flags['HP_MODEL25'] in hashes, 'missing model fingerprint')
        else:
            req('HP_MODEL25' not in flags, 'unintended model')


def continuous(home, spec, verify):
    """Keep the v7 continuous loop and v6 day audit, with v8 flags and counters."""
    prior = run25.prior
    pinned = spec['hashes']

    def trial(dest, key, tag, source, flags, kind, checking):
        req(kind == 'day' and checking == verify and dest.resolve() == dest,
            'unexpected replay or redirected job')
        fresh = not (dest/'receipt.json').is_file()
        if fresh:
            req(not checking, 'missing day receipt '+str(dest))
            req(not dest.exists() or not any(dest.iterdir()),
                'interrupted job without receipt, inspect its logs before restarting '+str(dest))
            # available() can wait on another experiment. Check the actual bytes
            # again *after* waiting and before committing a fresh measurement.
            req(all(digest(Path(p)) == sig for p, sig in pinned.items()), 'changed artifact during run')
        req(digest(source) == spec['cases'][key[1]]['sha'], 'input changed during run')
        folder, stages, receipt = pr.trial(dest, key, tag, source, flags, kind, checking)
        expected = {'log.txt', 'stages.csv'} | ({'edits25.csv'} if key[2] != 'A' else set())
        req(set(receipt['raw']) == expected and stages and 'HP_DAY20' in flags, 'unexpected day outputs')
        if fresh:
            req(digest(source) == spec['cases'][key[1]]['sha']
                and all(digest(Path(p)) == sig for p, sig in pinned.items()),
                'input or software changed while running')
        return folder, stages, receipt

    old = prior.OUT, prior.pr, prior.method_check
    with legacy25.exposed(spec['cases']):
        try:
            prior.OUT, prior.method_check = OUT, run25.method_check
            prior.pr = SimpleNamespace(SPLIT=pr.SPLIT, available=pr.available, trial=trial, write=pr.write)
            prior.continuous(home, spec, verify)
        finally:
            prior.OUT, prior.pr, prior.method_check = old
    summary = f.read(home/'summary.json')
    print('Common complete parents across methods and passes', summary['A']['common'])
    for arm, item in summary.items():
        print(arm, 'complete', item['complete'], '/', item['attempted'],
              'lost', item['lost_vs_A'], 'gained', item['gained_vs_A'],
              'dynamic', item['dyn_s'], 'with initial', item['total_s'], 'distance', item['distance'])


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('action', choices=('plan', 'run', 'verify'))
    p.add_argument('panel', choices=tuple(PINS))
    p.add_argument('--name', help='unique lowercase run name, digits and _ or - allowed')
    p.add_argument('--methods', nargs='+', help='ordered distinct arm tokens, starting with A')
    p.add_argument('--passes', type=int, choices=(1, 2), help='default 2 including full order reversal')
    p.add_argument('--dry-run', action='store_true', help='plan only, do not write or solve')
    a = p.parse_args()
    verify = a.action == 'verify'
    dry = a.action == 'plan' or a.dry_run
    if verify and (a.methods or a.passes or dry):
        p.error('verify uses the recorded methods and passes, takes --name only')
    if not dry and not a.name:
        p.error('run and verify require --name')
    if not verify and not a.methods:
        p.error('plan and run require --methods A ...')
    home = OUT/'flows'/a.panel/pr.checked(a.name or 'preview')
    req(home.resolve() == home and OUT.is_dir(), 'unexpected result path')
    generated = {}
    cases, source = inputs(a.panel, None if verify else generated)
    if verify:
        req((home/'summary.json').is_file(), 'no finalized flow to verify')
        spec = f.read(home/'plan.json')
        check_plan(spec, a.panel, cases, source)
        run25.archive(spec['hashes'], True)
        continuous(home, spec, True)
        return
    guard()
    spec = protocol(a.panel, a.methods, a.passes or 2, cases, source)
    check_plan(spec, a.panel, cases, source)
    show(home, spec)
    if (home/'plan.json').exists():
        f.publish(home/'plan.json', f.encoded(spec), True)
    if dry:
        print('Dry run only. No solver, jobs or files created.')
        return
    with f.exclusive(OUT):
        for path, data in generated.items():
            req(path.resolve() == path, 'redirected event file')
            f.publish(path, data)
        home.mkdir(parents=True, exist_ok=True)
        with f.exclusive(home):
            run25.archive(spec['hashes'], False)
            f.publish(home/'plan.json', f.encoded(spec))
            continuous(home, spec, False)


if __name__ == '__main__':
    main()
