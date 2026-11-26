"""Old/new lm optimization BP comparison with independent route audit; test-only.

Also records protected files and source/binary/input hashes. Requires explicit old
and new binaries built from the frozen and working trees. No known upper bound.
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import subprocess
import sys

sys.dont_write_bytecode = True
from run_bp_cut_performance import run, fixture, check_witness, validate_group, external


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_runtime_profile(result, labels, base_size=None, memory=True):
    """A killed child may never flush SOLVE; absence is not a verified profile."""
    if result['status'] == 'ExternalTimeLimit' and result.get('max_labels') is None:
        return False
    if result.get('max_labels') != labels:
        raise RuntimeError(('runtime label budget mismatch', result))
    if base_size is not None and (result.get('rank1_max_base') != base_size or
                                 result.get('rank1_memory_selection') != memory):
        raise RuntimeError(('runtime Rank-1 profile mismatch', result))
    return True


def protected(root):
    return {str(f.relative_to(root)): digest(f)
            for folder in ('packages', 'reference/dvrp', 'reference/instance',
                           'packages_dvrp/application/dvrp/instance')
            for f in (root / folder).rglob('*') if f.is_file()}


def external_resources(root, out):
    """Synthetic feasible stage, not a claim of a particular dynamic trajectory.

    Three real-resource external starts at customer coordinates (distinct logical
    origins), unlike external20 whose zero-capacity sources only test empty routes.
    """
    path, stage = fixture(root, 'rc101:20', out)
    lines = path.read_text().splitlines()
    for key, customer, time, capacity in ((901, 1, 10, 60), (902, 8, 20, 90), (903, 15, 35, 40)):
        x, y = stage['customers'][customer][:2]
        stage['starts'][key] = [x, y, time, capacity]
        lines.append(f'START {key} {key+1000} {x} {y} {time} {capacity}')
    path = out / 'external-rc10120.txt'
    path.write_text('\n'.join(lines) + '\n')
    return path, stage


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--old', required=True)
    p.add_argument('--new', required=True)
    p.add_argument('--output', required=True)
    p.add_argument('--cases', default='c101:100,c201:100,r101:100,r201:100,rc101:100,rc201:100,external20')
    p.add_argument('--seconds', type=int, default=30)
    p.add_argument('--repeats', type=int, default=3)
    p.add_argument('--modes', default='off,both')
    p.add_argument('--backends', default='plain,bucket')
    p.add_argument('--max-labels', type=int, default=4000000)
    p.add_argument('--baseline-label', default='b9a032e')
    p.add_argument('--new-base-size', type=int, choices=(3, 4, 5))
    p.add_argument('--new-memory', choices=('off', 'on'), default='on')
    args = p.parse_args()
    root = Path.cwd().resolve()
    out = (root / args.output).resolve()
    if not out.is_relative_to(root / 'build') or out.exists():
        p.error('use a NEW output directory under build/')
    if not 1 < args.seconds <= 300 or args.repeats < 1:
        p.error('time must be 2..300 and repeats positive')
    if not 0 < args.max_labels <= 4000000:
        p.error('label budget must be 1..4000000')
    if args.new_memory == 'off' and args.new_base_size is None:
        p.error('--new-memory off requires explicit --new-base-size')
    binaries = {'old': (root / args.old).resolve(), 'new': (root / args.new).resolve()}
    modes, backends = args.modes.split(','), args.backends.split(',')
    if not set(modes) <= {'off', 'rcc', 'lm', 'both'} or not set(backends) <= {'plain', 'bucket'}:
        p.error('invalid mode/backend')
    out.mkdir(parents=True)
    before = protected(root)
    (out / 'protected-before.json').write_text(json.dumps(before, ensure_ascii=False, indent=2), encoding='utf-8')
    inputs = {c: (external(out) if c == 'external20' else external_resources(root,out) if c == 'external-rc10120' else fixture(root, c, out)) for c in args.cases.split(',')}
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    metadata = dict(arguments=vars(args), frozenBaseline=args.baseline_label, threads=1, knownUpperBound=False,
                    binaryHashes={k: digest(v) for k, v in binaries.items()},
                    inputHashes={k: digest(v[0]) for k, v in inputs.items()},
                    head=subprocess.check_output(git + ['rev-parse', 'HEAD'], text=True).strip())
    (out / 'metadata.json').write_text(json.dumps(metadata, indent=2), encoding='utf-8')
    # Preserve the exact uncommitted implementation used, rather than attributing it to HEAD.
    (out / 'working-tree.patch').write_bytes(subprocess.check_output(git + ['diff', '--', 'packages_dvrp']))
    rows = []
    try:
        for case, (inp, stage) in inputs.items():
            profiles = [(v, b, m) for b in backends for m in modes for v in binaries]
            for repeat in range(1, args.repeats + 1):
                for version, backend, mode in (profiles if repeat % 2 else profiles[::-1]):
                    key = f'{case.replace(":", "-")}-{version}-{backend}-{mode}-{repeat}'
                    command = [str(binaries[version]), 'performance-cuts', str(inp), str(args.seconds-1),
                               'arc', backend, mode, 'root', str(args.max_labels)]
                    if version == 'new' and args.new_base_size is not None:
                        command += [str(args.new_base_size), args.new_memory]
                    result, log = run(command, out, key, args.seconds)
                    result.update(case=case, version=version, backend=backend, mode=mode, repeat=repeat,
                                  command=command)
                    result['validated'] = check_witness(log, stage, result.get('ub'))
                    result['runtimeProfileVerified'] = verify_runtime_profile(
                        result, args.max_labels, args.new_base_size if version == 'new' else None,
                        args.new_memory == 'on')
                    result['timingValid'] = result['wallSeconds'] <= args.seconds + 5
                    rows.append(result)
                    with (out / 'results.jsonl').open('a', encoding='utf-8') as stream:
                        stream.write(json.dumps(result) + '\n')
                    print(key, result['status'], round(result['wallSeconds'], 3), 'UB', result.get('ub'),
                          'LB', result.get('lb'), 'rcc/lm', result.get('cut_rcc'), result.get('cut_lm'), flush=True)
                    if not result['timingValid']:
                        raise RuntimeError(('timing discontinuity; preserve logs and rerun in a new directory', result))
                    if result['status'] in ('Error', 'ProcessFailure', 'NumericalUnresolved', 'Infeasible'):
                        raise RuntimeError(result)
                    if result['status'] == 'Optimal' and (not result['validated'] or result['exit'] != 0):
                        raise RuntimeError(('optimal witness failed', result))
            validate_group([r for r in rows if r['case'] == case])
        summary = []
        for case in inputs:
            for version, backend, mode in profiles:
                group = [r for r in rows if (r['case'], r['version'], r['backend'], r['mode']) == (case, version, backend, mode)]
                summary.append(dict(case=case, version=version, backend=backend, mode=mode,
                                    statuses=[r['status'] for r in group],
                                    medianSeconds=statistics.median(r['wallSeconds'] for r in group),
                                    rootLp=[r.get('root_lp') for r in group]))
        (out / 'summary.json').write_text(json.dumps(summary, indent=2), encoding='utf-8')
    finally:
        after = protected(root)
        changed = [name for name in before.keys() | after.keys() if before.get(name) != after.get(name)]
        (out / 'integrity.json').write_text(json.dumps(dict(files=len(before), changed=changed)), encoding='utf-8')
        if changed:
            raise RuntimeError(('protected files changed', changed))


if __name__ == '__main__':
    main()
