"""Read-only original RouteOpt comparison, with optional instrumented-copy ablations.

The copy differs only by documented environment switches in generated build/ files.
This driver never writes into packages/ and checks protected file hashes on exit.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import Memory, fixture, check_witness


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--cases', required=True)
    p.add_argument('--profiles', default='original,default,fixed,full')
    p.add_argument('--seconds', type=float, default=30)
    p.add_argument('--repeats', type=int, default=1)
    p.add_argument('--copy-source', default='build/routeopt-comparison-20261028/original')
    p.add_argument('--copy-exe', default='build/routeopt-comparison-20261028/compile/bin/Release/cvrp.exe')
    a = p.parse_args()
    root = Path.cwd().resolve(); out = (root / a.output).resolve()
    assert out.is_relative_to(root / 'build') and not out.exists() and 0 < a.seconds <= 300
    out.mkdir(parents=True)
    original = root / 'packages/application/cvrp/bin/Release/cvrp.exe'
    copy = (root / a.copy_exe).resolve()
    source = (root / a.copy_source).resolve()
    assert source.is_relative_to(root / 'build') and copy.is_relative_to(root / 'build')
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    paths = subprocess.check_output(git + ['ls-files', '-z', '--', 'packages', 'reference/dvrp',
        'reference/instance', 'packages_dvrp/application/dvrp/instance']).decode().strip('\0').split('\0')
    digest = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    before = {f: digest(root / f) for f in paths if (root / f).is_file()}
    (out / 'protected-before.json').write_text(json.dumps(before))
    diffs = {}
    for f in paths:
        if f.startswith('packages/') and (Path(f).suffix in ('.hpp', '.h', '.cpp', '.cmake') or Path(f).name == 'CMakeLists.txt'):
            if not (source / f).is_file() or digest(source / f) != before[f]:
                diffs[f] = digest(source / f) if (source / f).is_file() else None
    expected = {'packages/application/cvrp/' + x for x in (
        'CMakeLists.txt', 'src/main.cpp', 'src/main/src/call_dynamic_ng.cpp',
        'src/main/src/cg.cpp', 'src/pricing/src/initialize.cpp')}
    if any(profile.startswith('status-') for profile in a.profiles.split(',')):
        expected.add('packages/application/cvrp/src/main/src/solve_mip.cpp')
    assert set(diffs) == expected, diffs
    for f in diffs:
        dest = out / 'copy-changes' / Path(f).relative_to('packages/application/cvrp')
        dest.parent.mkdir(parents=True, exist_ok=True); shutil.copy2(source / f, dest)
    runtime = out / 'runtime'; runtime.mkdir()
    shutil.copy2(original, runtime / 'original.exe'); shutil.copy2(copy, runtime / 'copy.exe')
    for lib in original.parent.glob('*.dll'): shutil.copy2(lib, runtime / lib.name)
    shutil.copytree(root / 'packages/application/cvrp/model', runtime / 'model')
    cases = {}
    for c in a.cases.split(','):
        inp, stage = fixture(root, c, out)
        # Keep original Solomon header/layout. Only take requested customer prefix.
        name, n = c.split(':'); lines = (root / f'reference/instance/solomon-100/In/{name}.txt').read_text().splitlines()
        first = next(i for i, line in enumerate(lines) if len(line.split()) == 7 and line.split()[0] == '0')
        original_input = out / (name + '-' + n + '-7.txt')
        original_input.write_text('\n'.join(lines[:first] + [l for l in lines[first:] if len(l.split()) == 7][:int(n)+1]) + '\n')
        cases[c] = (original_input, stage)
    (out / 'metadata.json').write_text(json.dumps(dict(arguments=vars(a), originalHash=digest(original),
        copyHash=digest(copy), copySourceDiffs=diffs, threads=1, knownUpperBound=False, serial=True,
        cpu=os.environ.get('PROCESSOR_IDENTIFIER'), inputs={c: digest(v[0]) for c, v in cases.items()}), indent=2))
    results = []
    try:
        for case, (inp, stage) in cases.items():
            for rep in range(1, a.repeats + 1):
                profiles = a.profiles.split(',')
                for profile in (profiles if rep % 2 else profiles[::-1]):
                    assert profile in ('original', 'default', 'fixed', 'full', 'nostab', 'noheur',
                                       'status-observe', 'status-accept', 'status-fixed')
                    env = os.environ.copy()
                    for x in ('FULL_NG', 'NO_HEUR', 'NO_STAB', 'SKIP_DYNAMIC_NG', 'ACCEPT_CPLEX_MIP_OPTIMAL'):
                        env.pop('ROUTEOPT_TEST_' + x, None)
                    flag = {'fixed': 'SKIP_DYNAMIC_NG', 'full': 'FULL_NG', 'nostab': 'NO_STAB', 'noheur': 'NO_HEUR',
                            'status-accept': 'ACCEPT_CPLEX_MIP_OPTIMAL', 'status-fixed': 'SKIP_DYNAMIC_NG'}.get(profile)
                    if flag: env['ROUTEOPT_TEST_' + flag] = '1'
                    key = f'{case.replace(":", "-")}-{profile}-{rep}'
                    exe = runtime / ('original.exe' if profile == 'original' else 'copy.exe')
                    began = time.perf_counter(); peak = 0; reason = None
                    with (out / (key + '.log')).open('w') as stdout, (out / (key + '.err')).open('w') as stderr:
                        process = subprocess.Popen([str(exe), str(inp)], stdout=stdout, stderr=stderr,
                            cwd=runtime, env=env, creationflags=subprocess.CREATE_NO_WINDOW)
                        (out / 'active.json').write_text(json.dumps(dict(key=key, pid=process.pid)))
                        try:
                            while process.poll() is None:
                                mem = Memory(); mem.cb = ctypes.sizeof(mem)
                                if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(process._handle), ctypes.byref(mem), mem.cb):
                                    peak = max(peak, mem.PeakWorkingSetSize)
                                if time.perf_counter() - began >= a.seconds or peak > 6 * 1024**3:
                                    reason = 'ExternalTimeLimit' if peak <= 6 * 1024**3 else 'MemoryProtection'
                                    process.kill(); break
                                time.sleep(.02)
                            process.wait()
                        finally:
                            if process.poll() is None: process.kill(); process.wait()
                    text = re.sub(r'\x1b\[[0-9;]*m', '', (out / (key + '.log')).read_text(errors='replace'))
                    r = dict(case=case, profile=profile, repeat=rep, wallSeconds=time.perf_counter()-began,
                             exit=process.returncode, peakMiB=peak/1048576, validated=False)
                    for k, label in (('ub', 'UB'), ('lb', 'LB'), ('seconds', 'Elapsed Time'), ('nodes', 'Nodes Explored')):
                        match = re.search('<' + label + r'=\s*([^>]+)>', text)
                        if match: r[k] = float(match[1])
                    r['status'] = reason or ('Optimal' if r.get('ub') is not None and r.get('lb') is not None and abs(r['ub']-r['lb']) < 1e-5 else 'Incomplete')
                    body = re.search(r'(?s)<Solution>\s*(.*?)<UB=', text)
                    routes = [] if not body else re.findall(r'^\s*(\d+(?:-\d+)*)\s*$', body[1], re.M)
                    if routes:
                        audit = '\n'.join('ROUTE start=0 customers=[' + route.strip().replace('-', ',') + ']' for route in routes)
                        r['validated'] = check_witness(audit, stage, r.get('ub'))
                    r['dssrRounds'] = len(re.findall(r'DSSR: ', text))
                    r['ngAugmentationEntries'] = len(re.findall(r'NG Augmentation: \d+', text))
                    r['rollbackMessages'] = text.count('too time consuming, rollback')
                    r['skipDynamicObserved'] = 'skip_dynamic_ng=1' in text
                    r['mipDiagnostics'] = [dict((k, float(v)) for k, v in re.findall(r'(\w+)=([^\s]+)', line))
                                           for line in text.splitlines() if line.startswith('MIP_DIAG ')]
                    mip_routes = re.findall(r'^MIP_DIAG_ROUTE x=([^\s]+) customers=([\d,]+)$', text, re.M)
                    if mip_routes:
                        assert len(r['mipDiagnostics']) == 1, 'Multiple MIP calls require separate route groups'
                        assert all(abs(float(x)-1) < 1e-6 for x, _ in mip_routes)
                        mip_audit = '\n'.join('ROUTE start=0 customers=[' + seq.rstrip(',') + ']' for _, seq in mip_routes)
                        r['mipWitnessValidated'] = check_witness(mip_audit, stage, r['mipDiagnostics'][0]['solver_objective'])
                        assert r['mipWitnessValidated']
                    results.append(r)
                    with (out / 'results.jsonl').open('a') as f: f.write(json.dumps(r) + '\n')
                    print(key, r['status'], r.get('seconds'), r.get('ub'), flush=True)
                    assert r['status'] != 'Optimal' or r['validated'] and r['exit'] == 0
                    assert reason or r['exit'] == 0, (key, text[-1500:])
            opt = [r['ub'] for r in results if r['case'] == case and r['status'] == 'Optimal']
            if opt and max(opt) - min(opt) >= 1e-5:
                (out / 'objective-conflict.json').write_text(json.dumps(dict(case=case, claimedOptima=opt,
                    records=[r for r in results if r['case'] == case]), indent=2))
                raise AssertionError((case, opt))  # Do NOT relabel contradictory claims as successful validation.
    finally:
        changed = [f for f, h in before.items() if not (root / f).is_file() or digest(root / f) != h]
        (out / 'protected-check.json').write_text(json.dumps(dict(files=len(before), changed=changed)))
        assert not changed, changed


if __name__ == '__main__':
    main()
