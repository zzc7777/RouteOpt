"""Serial forward/bidirectional experiment; test-only, no known upper bound.

Keeps failed/interrupted runs, audits integer routes independently, records hashes.
Use a fresh output directory. Production defaults and original packages stay intact.
"""
import argparse
import ctypes
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'cuts'))
from run_lm_optimization_experiment import protected, digest, external_resources
from run_bp_cut_performance import run, fixture, check_witness, validate_group, external


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--exe', required=True)
    p.add_argument('--frozen')
    p.add_argument('--output', required=True)
    p.add_argument('--cases', default='c101:100,c201:100,r101:100,r201:100,rc101:45,rc201:50,external-resources')
    p.add_argument('--seconds', type=float, default=30)
    p.add_argument('--repeats', type=int, default=1)
    p.add_argument('--cuts', choices=('off', 'both'), default='both')
    p.add_argument('--snapshot', action='store_true')
    p.add_argument('--split', action='store_true', help='Also disable compatible backward sharing')
    a = p.parse_args()
    if not 1 < a.seconds <= 300 or a.repeats < 1:
        p.error('seconds must be in (1,300], repeats positive')
    root = Path(__file__).resolve().parents[5]
    exe = Path(a.exe).resolve()
    frozen = Path(a.frozen).resolve() if a.frozen else None
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    if os.name == 'nt':
        ctypes.windll.kernel32.SetErrorMode(0x8003)  # Child failures must not wait for WER UI.
    before = protected(root)
    rows = []
    head = subprocess.check_output(['git', '-c', f'safe.directory={root.as_posix()}', 'rev-parse', 'HEAD'], cwd=root, text=True).strip()
    metadata = dict(arguments=vars(a), head=head, executable=digest(exe), frozen=digest(frozen) if frozen else None,
                    threads=1, knownUpperBound=False, maxLabels=4000000, ng=8,
                    source={str(f.relative_to(root)): digest(f) for f in (root/'packages_dvrp').rglob('*')
                            if f.is_file() and f.suffix in ('.hpp', '.cpp', '.cmake', '.txt', '.py')})
    (out/'metadata.json').write_text(json.dumps(metadata, indent=2))
    try:
        for case in a.cases.split(','):
            if case == 'external-resources':
                inp, stage = external_resources(root, out)
            elif case == 'external20':
                inp, stage = external(out)
            else:
                inp, stage = fixture(root, case, out)
            key = case.replace(':', '-')
            (out/(key+'-stage.json')).write_text(json.dumps(stage, indent=2))
            if a.snapshot:
                command = [str(exe), 'snapshot-bidirectional', str(inp), str(a.seconds)]
                with (out/(key+'-snapshot.log')).open('w') as log:
                    child = subprocess.run(command, cwd=out, stdout=log, stderr=subprocess.STDOUT,
                                           timeout=5+19*a.seconds,
                                           creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
                if child.returncode:
                    raise RuntimeError(('snapshot failed', case, child.returncode))
                print(key, 'snapshot completed', flush=True)
                continue
            profiles = [('forward', True), ('bidirectional', True)]
            if frozen:
                profiles.insert(0, ('frozen', True))
            if a.split:
                profiles.append(('bidirectional', False))
            for repeat in range(a.repeats):
                configs = [(b, d, share) for b in ('plain', 'bucket') for d, share in profiles]
                if repeat % 2:
                    configs.reverse()
                for backend, direction, share in configs:
                    name = f'{key}-{backend}-{direction}-{share}-{repeat}'
                    command = [str(frozen if direction=='frozen' else exe),
                               'performance-cuts' if direction=='frozen' else 'performance-bidirectional',
                               str(inp), str(a.seconds-1), 'arc', backend, a.cuts, 'root', '4000000']
                    if direction != 'frozen':
                        command += [direction, 'on' if share else 'off', '0.5']
                    r, log = run(command, out, name, a.seconds)
                    r.update(case=case, backend=backend, direction=direction, sharing=share, repeat=repeat,
                             command=command, inputHash=digest(inp))
                    r['validated'] = check_witness(log, stage, r.get('ub'))
                    rows.append(r)
                    with (out/'results.jsonl').open('a') as f:
                        f.write(json.dumps(r)+'\n')
                    print(name, r['status'], round(r.get('seconds', r['wallSeconds']), 3),
                          r.get('ub'), 'audit', r['validated'], flush=True)
                    if r['status'] in ('Error', 'ProcessFailure', 'NumericalUnresolved', 'Infeasible'):
                        raise RuntimeError(r)
                    if r['status']=='Optimal' and (not r['validated'] or r['exit']):
                        raise RuntimeError(('invalid optimal result', r))
            validate_group([r for r in rows if r['case']==case])
        summary = []
        keys = sorted({(r['case'], r['backend'], r['direction'], r['sharing']) for r in rows})
        for k in keys:
            g = [r for r in rows if (r['case'],r['backend'],r['direction'],r['sharing'])==k]
            summary.append(dict(case=k[0], backend=k[1], direction=k[2], sharing=k[3],
                                statuses=[r['status'] for r in g],
                                secondsMedian=statistics.median(r.get('seconds',r['wallSeconds']) for r in g),
                                peakMiB=max(r['peakMiB'] for r in g),
                                audited=sum(r['validated'] for r in g)))
        (out/'summary.json').write_text(json.dumps(summary, indent=2))
    finally:
        after = protected(root)
        changed = sorted(k for k in before.keys() | after.keys() if before.get(k)!=after.get(k))
        (out/'integrity.json').write_text(json.dumps(dict(files=len(before), changed=changed), indent=2))
        if changed:
            raise RuntimeError(('protected files changed', changed))


if __name__ == '__main__':
    main()
