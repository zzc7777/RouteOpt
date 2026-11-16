"""Serial, test-only ng ablation. No production default or original input changes.

fixed8 disables ordinary augmentation, NOT mandatory correctness refinement.
All returned integer witnesses are audited independently by run_arc_performance.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import fixture, run, check_witness


def make_fixture(root, case, out):
    if case == 'external20':
        rows = [[0, 0, 0, 0, 0, 100, 0]] + [[100+2*i, 1, 0, 1, 0, 90, 0] for i in range(20)]
        starts = {0: [0, 0, 0, 1], **{200+k: [0, 0, 10, 0] for k in range(6)}}
        stage = dict(customers={int(r[0]): r[1:] for r in rows[1:]}, starts=starts, depot=[0, 0, 100])
        path = out / 'external20.txt'
        lines = ['external20', 'VEHICLE', 'NUMBER CAPACITY', '25 1', 'CUSTOMER',
                 'CUST NO. XCOORD YCOORD DEMAND READY TIME DUE DATE SERVICE TIME DISCLOSURE_TIME']
        lines += [' '.join(map(str, r)) + ' 0' for r in rows]
        lines += [f'START {k} {900+k} ' + ' '.join(map(str, v)) for k, v in starts.items() if k]
        path.write_text('\n'.join(lines) + '\n')
        return path, stage
    # Multi-start controlled snapshots: Solomon rows/resources, plus two distinct
    # vehicle starts. Not a claim that these are reached by a dynamic simulation.
    if case.startswith('ext-'):
        inp, stage = fixture(root, case[4:], out)
        ids = list(stage['customers'])
        rows = inp.read_text().splitlines()
        for key, idx, fraction in ((501, ids[0], .75), (502, ids[-1], .5)):
            c = stage['customers'].pop(idx)
            v = [c[0], c[1], c[3] + c[5], stage['starts'][0][3] * fraction]
            stage['starts'][key] = v
            rows = [line for line in rows if not (len(line.split()) == 8 and line.split()[0] == str(float(idx)))]
            rows.append(f'START {key} {idx} ' + ' '.join(map(str, v)))
        target = out / (case.replace(':', '-') + '.txt')
        target.write_text('\n'.join(rows) + '\n')
        return target, stage
    return fixture(root, case, out)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--cases', required=True)
    p.add_argument('--profiles', default='none,ng8')
    p.add_argument('--strategies', default='arc')
    p.add_argument('--backends', default='plain,bucket')
    p.add_argument('--seconds', type=float, default=15)
    p.add_argument('--wall-seconds', type=float, help='Optional external process deadline, at most 300 seconds')
    p.add_argument('--memory-mib', type=float, help='Optional external peak working-set protection')
    p.add_argument('--repeats', type=int, default=1)
    p.add_argument('--exe', default='build/dvrp-refactor/Release/dvrp_refactor_test.exe')
    p.add_argument('--compare-exe', help='Optional unmodified frozen baseline; same inputs and budgets')
    p.add_argument('--observed-exe', help='Optional instrumentation-only binary; reported separately')
    a = p.parse_args()
    root = Path.cwd().resolve(); out = (root / a.output).resolve()
    assert out.is_relative_to(root / 'build') and not out.exists()
    assert 0 < a.seconds <= 300 and a.repeats > 0
    assert a.wall_seconds is None or a.seconds <= a.wall_seconds <= 300
    assert a.memory_mib is None or a.memory_mib > 0
    out.mkdir(parents=True)
    exe = (root / a.exe).resolve()
    assert exe.is_relative_to(root / 'build')
    executables = {'current': exe}
    for label, value in (('baseline', a.compare_exe), ('observed', a.observed_exe)):
        if value:
            target = (root / value).resolve()
            assert target.is_relative_to(root / 'build') and target.is_file()
            executables[label] = target
    digest = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    paths = subprocess.check_output(git + ['ls-files', '-z', '--', 'packages', 'reference/dvrp',
        'reference/instance', 'packages_dvrp/application/dvrp/instance']).decode().strip('\0').split('\0')
    before = {f: digest(root / f) for f in paths if (root / f).is_file()}
    (out / 'protected-before.json').write_text(json.dumps(before))
    cases = {c: make_fixture(root, c, out) for c in a.cases.split(',')}
    profiles = {'none': (None, ()), 'full': ('full', ()), 'ng8': ('ng', ()),
                'fixed8': ('ng', (8, 0, 'on', .2)),
                'ng1': ('ng', (1, 3, 'on', .2)), 'ng4': ('ng', (4, 3, 'on', .2)),
                'ng16': ('ng', (16, 3, 'on', .2)),
                'exact8': ('ng', (8, 3, 'off', .2)),
                'eager8': ('ng', (8, 10, 'on', 1)),
                'fixed1': ('ng', (1, 0, 'on', .2))}
    selected = a.profiles.split(',')
    assert all(x in profiles for x in selected)
    (out / 'metadata.json').write_text(json.dumps(dict(arguments=vars(a), head=subprocess.check_output(
        git + ['rev-parse', 'HEAD']).decode().strip(), binaryHash=digest(exe), knownUpperBound=False,
        threads=1, maxLabels=200000, batch=16, serial=True, profiles={k: profiles[k] for k in selected},
        binaries={k: dict(path=str(v), sha256=digest(v)) for k, v in executables.items()},
        cpu=os.environ.get('PROCESSOR_IDENTIFIER'), inputs={c: digest(v[0]) for c, v in cases.items()},
        productionSourceHashes={f.relative_to(root).as_posix(): digest(f)
            for f in (root/'packages_dvrp').rglob('*') if f.is_file() and
            (f.suffix in ('.cpp', '.hpp', '.h', '.cmake') or f.name == 'CMakeLists.txt') and
            'test' not in f.relative_to(root/'packages_dvrp').parts}), indent=2))
    results = []
    try:
        for case, (inp, stage) in cases.items():
            configs = [(v, s, b, m) for s in a.strategies.split(',') for b in a.backends.split(',') for m in selected for v in executables]
            for rep in range(1, a.repeats + 1):
                for version, strategy, backend, mode in (configs if rep % 2 else configs[::-1]):
                    key = f'{case.replace(":", "-")}-{strategy}-{backend}-{mode}-{rep}-{version}'
                    profile, extra = profiles[mode]
                    r, log = run(executables[version], inp, strategy, backend, a.seconds, out, key, profile, extra,
                                 wall_limit=a.wall_seconds, memory_limit_mib=a.memory_mib)
                    r.update(case=case, strategy=strategy, backend=backend, profile=mode, repeat=rep, version=version)
                    try:
                        r['validated'] = check_witness(log, stage, r.get('ub'))
                    except Exception as e:
                        r['validationError'] = repr(e)
                        raise
                    finally:
                        results.append(r)
                        with (out / 'results.jsonl').open('a') as f: f.write(json.dumps(r) + '\n')
                    print(key, r['status'], r.get('seconds'), 'UB', r.get('ub'), 'LB', r.get('lb'),
                          'aug', r.get('ng_augmentations'), 'mandatory', r.get('ng_mandatory'), flush=True)
                    assert r['status'] not in ('Error', 'NumericalUnresolved', 'ProcessFailure'), (key, log[-2000:])
                    if r['status'] == 'Optimal':
                        assert r['validated'] and r['exit'] == 0 and abs(r['ub'] - r['lb']) < 1e-5
            group = [r for r in results if r['case'] == case]
            opt = [r['ub'] for r in group if r['status'] == 'Optimal']
            if opt:
                assert max(opt) - min(opt) < 1e-5, (case, 'optima disagree')
                for r in group:
                    assert r.get('lb') is None or r['lb'] <= opt[0] + 1e-5
                    assert not r.get('validated') or r['ub'] >= opt[0] - 1e-5
        (out / 'summary.json').write_text(json.dumps(dict(runs=len(results), validated=sum(r.get('validated', False) for r in results))))
    finally:
        changed = [f for f, h in before.items() if not (root / f).is_file() or digest(root / f) != h]
        (out / 'protected-check.json').write_text(json.dumps(dict(files=len(before), changed=changed)))
        assert not changed, changed


if __name__ == '__main__':
    main()
