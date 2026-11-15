"""Three-way serial comparison; uses independent witness audit and protected hashes.

No production CLI changes; all generated inputs and logs stay below build/.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True  # Keep generated artifacts out of the source tree.
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import fixture, run, check_witness


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--seconds', type=float, default=10)
    p.add_argument('--repeats', type=int, default=3)
    p.add_argument('--cases', default='c101:20,c101:25,c201:15,r101:50,rc101:20,multi:6,multi:12')
    args = p.parse_args()
    root = Path.cwd().resolve(); out = (root / args.output).resolve()
    assert out.is_relative_to(root / 'build') and not out.exists()
    assert 0 < args.seconds <= 300 and args.repeats > 0
    out.mkdir(parents=True)
    current = root / 'build/dvrp-refactor/Release/dvrp_refactor_test.exe'
    frozen = root / 'build/ng-route/baseline/Release/dvrp_refactor_test.exe'
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    paths = subprocess.check_output(git + ['ls-files', '-z', '--', 'packages', 'reference/dvrp', 'reference/instance',
                                          'packages_dvrp/application/dvrp/instance']).decode().strip('\0').split('\0')
    digest = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    before = {f: digest(root / f) for f in paths if (root / f).is_file()}
    (out / 'protected-before.json').write_text(json.dumps(before))
    fixtures = {case: fixture(root, case, out) for case in args.cases.split(',')}
    (out / 'metadata.json').write_text(json.dumps(dict(arguments=vars(args), baseline='93f0c08',
        currentHash=digest(current), frozenHash=digest(frozen), seed=20261114, knownUpperBound=False,
        threads=1, initialNg=8, softMaxNg=16, maxLabels=200000, batch=16,
        cpu=os.environ.get('PROCESSOR_IDENTIFIER'), inputs={c: digest(f[0]) for c, f in fixtures.items()}), indent=2))
    results = []
    try:
        for case, (inp, stage) in fixtures.items():
            profiles = [(s, b, mode) for s in ('arc', 'arc-undirected', 'arc-aggregate', 'arc-undirected-aggregate')
                        for b in ('plain', 'bucket') for mode in ('frozen', 'full', 'ng')]
            for rep in range(1, args.repeats + 1):
                for strategy, backend, mode in (profiles if rep % 2 else profiles[::-1]):
                    key = f'{case.replace(":", "-")}-{strategy}-{backend}-{mode}-{rep}'
                    r, log = run(frozen if mode == 'frozen' else current, inp, strategy, backend, args.seconds,
                                 out, key, None if mode == 'frozen' else mode)
                    r.update(case=case, strategy=strategy, backend=backend, profile=mode, repeat=rep)
                    r['validated'] = check_witness(log, stage, r.get('ub'))
                    # Keep failing evidence before stopping; do not hide errors in the summary.
                    results.append(r)
                    with (out / 'results.jsonl').open('a') as f: f.write(json.dumps(r) + '\n')
                    print(key, r['status'], r.get('seconds'), r.get('ub'), flush=True)
                    assert r['status'] not in ('Error', 'NumericalUnresolved', 'ProcessFailure'), (key, log[-1500:])
                    if r['status'] == 'Optimal':
                        assert r['validated'] and abs(r['ub'] - r['lb']) < 1e-5
            group = [r for r in results if r['case'] == case]
            opt = [r['ub'] for r in group if r['status'] == 'Optimal']
            if opt:
                assert max(opt) - min(opt) < 1e-5
                for r in group:
                    assert r.get('lb') is None or r['lb'] <= opt[0] + 1e-5
                    assert not r['validated'] or r['ub'] >= opt[0] - 1e-5
        (out / 'summary.json').write_text(json.dumps(dict(runs=len(results), validated=sum(r['validated'] for r in results))))
    finally:
        changed = [f for f, h in before.items() if not (root / f).is_file() or digest(root / f) != h]
        (out / 'protected-check.json').write_text(json.dumps(dict(files=len(before), changed=changed)))
        assert not changed, changed


if __name__ == '__main__':
    main()
