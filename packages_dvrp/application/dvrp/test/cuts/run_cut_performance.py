"""Serial C1 root LP/cut overhead experiment, not a full branch-and-cut-and-price run.

The only generated inputs, reports and raw logs are beneath build/. Independent
Python route/row checks do not call production cut or resource validators.
"""
import argparse
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import fixture, distance, fields, Memory


def ids(value):
    return [int(x) for x in value.strip('[]').split(',') if x]


def audit(log, stage):
    rounds = {int(f['index']): f for f in map(fields, re.findall(r'^ROUND .*$', log, re.M))}
    columns, cuts = {}, {}
    for f in map(fields, re.findall(r'^COLUMN .*$', log, re.M)):
        columns.setdefault(int(f['round']), []).append(f)
    for f in map(fields, re.findall(r'^CUT .*$', log, re.M)):
        cuts.setdefault(int(f['round']), []).append(f)
    validated, previous = 0, None
    for r, info in rounds.items():
        if info['status'] != 'LpConverged':
            continue
        coverage = {i: 0. for i in stage['customers']}
        external = {k: 0. for k in stage['starts'] if k}
        objective = 0.
        for c in columns.get(r, []):
            w, k, seq = float(c['weight']), int(c['start']), ids(c['customers'])
            assert math.isfinite(w) and w >= -1e-6 and k in stage['starts']
            assert k or seq
            assert len(seq) <= len(coverage)
            if k:
                external[k] += w
            start = stage['starts'][k]
            location, now, load, cost = start[:2], start[2], 0., 0.
            for i in seq:
                assert i in coverage
                coverage[i] += w
                x, y, demand, ready, due, service = stage['customers'][i]
                d = distance(location, (x, y)); cost += d
                now = max(now + d, ready); load += demand
                assert now <= due + 1e-6 and load <= start[3] + 1e-6
                now += service; location = (x, y)
            d = distance(location, stage['depot'][:2]); cost += d
            assert now + d <= stage['depot'][2] + 1e-6
            assert abs(cost-float(c['cost'])) <= 1e-5
            objective += w*cost
        assert all(abs(v-1) <= 1e-6 for v in coverage.values())
        assert all(abs(v-1) <= 1e-6 for v in external.values())
        assert abs(objective-float(info['lp'])) <= 1e-5
        assert previous is None or objective >= previous-1e-5
        previous = objective
        for cut in cuts.get(r, []):
            members = set(ids(cut['customers']))
            demand = sum(stage['customers'][i][2] for i in members)
            rhs = len(members)-math.ceil(demand/stage['starts'][0][3])
            assert rhs == int(cut['rhs'])
            lhs = sum(float(c['weight'])*sum(a in members and b in members
                for a, b in zip(ids(c['customers']), ids(c['customers'])[1:])) for c in columns.get(r, []))
            assert lhs <= rhs+1e-6
        validated += 1
    for cut in map(fields, re.findall(r'^NEWCUT .*$', log, re.M)):
        r, members = int(cut['round']), set(ids(cut['customers']))
        rhs = len(members)-math.ceil(sum(stage['customers'][i][2] for i in members)/stage['starts'][0][3])
        lhs = sum(float(c['weight'])*sum(a in members and b in members
            for a, b in zip(ids(c['customers']), ids(c['customers'])[1:])) for c in columns[r])
        assert rhs == int(cut['rhs']) and lhs-rhs > 1e-6
        assert abs(lhs-rhs-float(cut['violation'])) <= 1e-6
    return validated


def run(exe, inp, seconds, backend, mode, out, key, stage, ng_mode):
    command = [str(exe), str(inp), str(seconds), backend, mode, ng_mode]
    begin, peak, stop = time.perf_counter(), 0, None
    with (out/f'{key}.log').open('w') as stdout, (out/f'{key}.err').open('w') as stderr:
        p = subprocess.Popen(command, stdout=stdout, stderr=stderr, cwd=out,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        (out/'active.json').write_text(json.dumps(dict(pid=p.pid, key=key, command=command)))
        try:
            while p.poll() is None:
                if os.name == 'nt':
                    memory = Memory(); memory.cb = ctypes.sizeof(memory)
                    if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(p._handle), ctypes.byref(memory), memory.cb):
                        peak = max(peak, memory.PeakWorkingSetSize)
                if time.perf_counter()-begin > seconds+3:
                    stop = 'ExternalTimeLimit'; p.kill(); break
                time.sleep(.01)
            p.wait()
        finally:
            if p.poll() is None:
                p.kill(); p.wait()
    log = (out/f'{key}.log').read_text(errors='replace')
    match = re.search(r'^RESULT .*$', log, re.M)
    f = fields(match[0]) if match else {}
    r = dict(status=stop or f.get('status', 'ProcessFailure'), exit=p.returncode,
             wallSeconds=time.perf_counter()-begin, peakMiB=peak/1048576, log=f'{key}.log')
    for k, v in f.items():
        if k == 'status':
            continue
        r[k] = v if k in ('message', 'stop') else (None if v == 'null' else float(v))
    try:
        r['validatedSnapshots'] = audit(log, stage)
    except Exception:
        (out/f'{key}-audit-failure.json').write_text(json.dumps(stage, indent=2))
        raise
    return r


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--exe', default='build/cuts-c1-20261118/full/Release/dvrp_cut_performance.exe')
    p.add_argument('--seconds', type=float, default=30)
    p.add_argument('--repeats', type=int, default=3)
    p.add_argument('--ng-mode', choices=('fixed','dynamic-first'), default='fixed')
    p.add_argument('--cases', default='triangle:3,multi:6,multi:12,c101:50,c101:100,c201:50,r101:100,r201:50,rc101:20,rc101:40,rc201:50')
    args = p.parse_args(); root = Path.cwd().resolve(); out = (root/args.output).resolve(); exe = (root/args.exe).resolve()
    assert out.is_relative_to(root/'build') and not out.exists() and exe.is_file()
    assert 0 < args.seconds <= 297 and args.repeats >= 1
    out.mkdir(parents=True)
    digest = lambda file: hashlib.sha256(file.read_bytes()).hexdigest()
    protected_dirs = ['packages', 'reference/dvrp', 'reference/instance', 'packages_dvrp/application/dvrp/instance',
        'packages_dvrp/application/dvrp/src', 'packages_dvrp/common', 'packages_dvrp/external',
        'packages_dvrp/rounded_cap_cuts', 'packages_dvrp/branching']
    before = {str(f.relative_to(root)): digest(f) for d in protected_dirs for f in (root/d).rglob('*') if f.is_file()}
    (out/'protected-before.json').write_text(json.dumps(before))
    fixtures = {}
    for case in args.cases.split(','):
        inp, stage = fixture(root, 'multi:3' if case == 'triangle:3' else case, out)
        if case == 'triangle:3':
            text = inp.read_text(); inp = out/'triangle-3.txt'
            inp.write_text('\n'.join(x for x in text.splitlines() if not x.startswith('START '))+'\n')
            stage['starts'] = {0: stage['starts'][0]}
        fixtures[case] = inp, stage
    (out/'metadata.json').write_text(json.dumps(dict(arguments=vars(args), executableHash=digest(exe),
        head=subprocess.check_output(['git','-c',f'safe.directory={root.as_posix()}','rev-parse','HEAD']).decode().strip(),
        modifiedC1=True, threads=1, ngInitial=8, ngAugmentationRounds=3 if args.ng_mode=='dynamic-first' else 0,
        ngAfterCutAugmentationRounds=0, branchContext='None',
        heuristicPricing=True, batch=16, maxLabels=200000, maxCutRounds=3, maxCutsPerRound=8,
        maxActiveCuts=32, separationWork=2000000, knownUpperBound=False,
        cpu=os.environ.get('PROCESSOR_IDENTIFIER'), inputs={k:digest(v[0]) for k,v in fixtures.items()}), indent=2))
    results = []
    try:
        for case, (inp, stage) in fixtures.items():
            for repeat in range(1, args.repeats+1):
                profiles = [(b,m) for b in ('plain','bucket') for m in ('off','rcc')]
                for backend, mode in (profiles if repeat%2 else profiles[::-1]):
                    key = f'{case.replace(":","-")}-{backend}-{mode}-{repeat}'
                    r = run(exe, inp, args.seconds, backend, mode, out, key, stage, args.ng_mode)
                    r.update(case=case, repeat=repeat, backend=backend, mode=mode)
                    results.append(r)
                    with (out/'results.jsonl').open('a') as f: f.write(json.dumps(r)+'\n')
                    print(key, r['status'], round(r.get('seconds',r['wallSeconds']),4),
                          r.get('lp_initial'), r.get('lp_final'), 'cuts',r.get('cuts'), flush=True)
                    assert r['status'] not in ('Error','ProcessFailure','NumericalUnresolved','LpInfeasible'), (key,r)
                    if r.get('lp_initial') is not None and args.ng_mode=='fixed':
                        values = [x['lp_initial'] for x in results if x['case']==case and x.get('lp_initial') is not None]
                        assert max(values)-min(values)<1e-5, ('base LP disagreement',case,values)
                    if case == 'triangle:3':
                        assert r['status']=='LpConverged' and abs(r['lp_final']-(30 if mode=='off' else 40))<1e-5
        summary = []
        for case in fixtures:
            for backend in ('plain','bucket'):
                groups = {mode:[r for r in results if r['case']==case and r['backend']==backend and r['mode']==mode] for mode in ('off','rcc')}
                summary.append(dict(case=case,backend=backend,groups={mode:dict(
                    completed=sum(x['status']=='LpConverged' for x in rows), runs=len(rows),
                    secondsMedian=statistics.median(x.get('seconds',x['wallSeconds']) for x in rows),
                    lpInitial=[x.get('lp_initial') for x in rows], lpFinal=[x.get('lp_final') for x in rows],
                    cuts=[x.get('cuts') for x in rows], statuses=[x['status'] for x in rows],
                    separationMedian=statistics.median(x.get('separation_seconds',0) for x in rows)) for mode,rows in groups.items()}))
        (out/'summary.json').write_text(json.dumps(summary, indent=2))
    finally:
        changed = [p for p,h in before.items() if not (root/p).is_file() or digest(root/p)!=h]
        (out/'integrity.json').write_text(json.dumps(dict(files=len(before),changed=changed)))
        assert not changed, changed


if __name__ == '__main__':
    main()
