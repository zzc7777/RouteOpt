"""Serial four-arc experiment. Generated inputs/logs stay under build/.

The optional START records are consumed only by the test executable, not the reader.
No enumeration supplies columns. Every returned integer witness is checked here
using independently propagated resources and the documented float distance rule.
"""
import argparse
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import time


def f32(x):
    return struct.unpack("f", struct.pack("f", x))[0]


def distance(a, b):
    x, y = a[0] - b[0], a[1] - b[1]
    return math.floor(10 * (f32(math.sqrt(f32(x*x + y*y))) + 1e-6)) / 10


def fields(line):
    return dict(re.findall(r'(\w+)=("(?:\\.|[^"\\])*"|\S+)', line))


def check_witness(log, stage, ub):
    routes = re.findall(r'^ROUTE .*$', log, re.M)
    if not routes:
        return False
    seen, external, cost = set(), set(), 0.0
    for line in routes:
        f = fields(line)
        k = int(f['start'])
        assert k in stage['starts'], 'unknown start'
        start = stage['starts'][k]
        ids = [int(i) for i in f['customers'].strip('[]').split(',') if i]
        if k == 0:
            assert ids, 'empty origin route'
        else:
            assert k not in external, 'external start used twice'
            external.add(k)
        location, t, load = start[:2], start[2], 0.0
        for i in ids:
            assert i in stage['customers'] and i not in seen, 'customer coverage'
            seen.add(i)
            x, y, q, ready, due, service = stage['customers'][i]
            d = distance(location, (x, y))
            cost += d
            t = max(t + d, ready)
            load += q
            assert t <= due + 1e-6 and load <= start[3] + 1e-6, 'route resources'
            t += service
            location = (x, y)
        d = distance(location, stage['depot'][:2])
        cost += d
        assert t + d <= stage['depot'][2] + 1e-6, 'return deadline'
    assert seen == set(stage['customers']) and external == set(stage['starts']) - {0}, 'missing rows'
    assert ub is not None and abs(cost - ub) <= 1e-5, f'cost {cost} != {ub}'
    return True


def fixture(root, case, out):
    name, n = case.split(':')
    n = int(n)
    if name == 'multi':
        assert n % 3 == 0
        rows = [[0, 0, 0, 0, 0, 1000, 0]]
        rows += [[i, 10*((i-1)//3+1), 0, 1, 0, 900, 0] for i in range(1, n+1)]
        cap = 2
        starts = {0: [0, 0, 0, cap], 3: [9, 0, 5, 1], 42: [21, 0, 10, 2]}
    else:
        source = root / f'reference/instance/solomon-100/In/{name}.txt'
        rows, cap = [], None
        for line in source.read_text().splitlines():
            p = line.split()
            if len(p) == 7 and p[0].isdigit():
                rows.append(list(map(float, p)))
            elif len(p) == 2 and p[0].isdigit() and not rows:
                cap = float(p[1])
        assert len(rows) == 101 and cap and 0 < n <= 100
        rows = rows[:n+1]
        starts = {0: [rows[0][1], rows[0][2], 0, cap]}
    stage = dict(customers={int(r[0]): r[1:] for r in rows[1:]},
                 starts=starts, depot=[rows[0][1], rows[0][2], rows[0][5]])
    path = out / f'{name}-{n}.txt'
    text = [case, 'VEHICLE', 'NUMBER CAPACITY', f'25 {cap}', 'CUSTOMER',
            'CUST NO. XCOORD YCOORD DEMAND READY TIME DUE DATE SERVICE TIME DISCLOSURE_TIME']
    text += [' '.join(map(str, r)) + ' 0' for r in rows]
    text += [f'START {k} {900+k} ' + ' '.join(map(str, v)) for k, v in starts.items() if k]
    path.write_text('\n'.join(text) + '\n')
    return path, stage


class Memory(ctypes.Structure):
    _fields_ = [('cb', ctypes.c_ulong), ('PageFaultCount', ctypes.c_ulong)] + [
        (name, ctypes.c_size_t) for name in ('PeakWorkingSetSize', 'WorkingSetSize',
        'QuotaPeakPagedPoolUsage', 'QuotaPagedPoolUsage', 'QuotaPeakNonPagedPoolUsage',
        'QuotaNonPagedPoolUsage', 'PagefileUsage', 'PeakPagefileUsage')]


def run(exe, inp, strategy, backend, seconds, out, key, ng_profile=None, extra_args=(),
        wall_limit=None, memory_limit_mib=None):
    command = [str(exe), 'performance-layered', str(inp), str(seconds), strategy, backend, 'on']
    if ng_profile is not None:
        assert ng_profile in ('ng', 'full')
        command[1], command[-1] = 'performance-ng', ng_profile
    command.extend(map(str, extra_args))
    begin = time.perf_counter()
    peak, reason = 0, None
    with (out / (key+'.log')).open('w') as stdout, (out / (key+'.err')).open('w') as stderr:
        process = subprocess.Popen(command, stdout=stdout, stderr=stderr, cwd=out,
                                   creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        (out/'active.json').write_text(json.dumps(dict(pid=process.pid, key=key, command=command)))
        try:
            while process.poll() is None:
                if os.name == 'nt':
                    memory = Memory(); memory.cb = ctypes.sizeof(memory)
                    if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(process._handle), ctypes.byref(memory), memory.cb):
                        peak = max(peak, memory.PeakWorkingSetSize)
                if memory_limit_mib is not None and peak > memory_limit_mib * 1048576:
                    reason = 'ExternalMemoryLimit'; process.kill(); break
                if time.perf_counter() - begin > (seconds + 5 if wall_limit is None else wall_limit):
                    reason = 'ExternalLimit'; process.kill(); break
                time.sleep(.01)
            process.wait()
        finally:
            if process.poll() is None:
                process.kill(); process.wait()
    log = (out / (key+'.log')).read_text(errors='replace')
    m = re.search(r'^SOLVE .*$', log, re.M)
    f = fields(m[0]) if m else {}
    result = dict(status=reason or f.get('status', 'ProcessFailure'), exit=process.returncode,
                  wallSeconds=time.perf_counter()-begin, peakMiB=peak/1048576)
    for k, v in f.items():
        if k not in ('status', 'message'):
            result[k] = None if v == 'null' else float(v)
    connections = {'source': 0, 'customer': 0, 'return': 0, 'empty': 0}
    for line in re.findall(r'^BRANCH .*$', log, re.M):
        a = fields(line)
        kind = 'empty' if a['from_kind'] == '0' and a['to_kind'] == '2' else (
            'source' if a['from_kind'] == '0' else 'return' if a['to_kind'] == '2' else 'customer')
        connections[kind] += 1
    result['selectedConnections'] = connections
    for line in re.findall(r'^PROFILE .*$', log, re.M):
        for key, value in fields(line).items():
            result['profile_' + key] = float(value)
    return result, log


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--cases', default='c101:15,c101:20,r101:20,r101:50,rc101:20,c201:15,multi:6,multi:12')
    p.add_argument('--seconds', type=float, default=30)
    p.add_argument('--repeats', type=int, default=3)
    p.add_argument('--frozen', action='store_true')
    args = p.parse_args()
    root = Path.cwd().resolve(); out = (root/args.output).resolve()
    assert out.is_relative_to(root/'build') and not out.exists(), 'fresh build/ directory required'
    assert 0 < args.seconds <= 300 and args.repeats > 0
    out.mkdir(parents=True)
    exe = root/'build/dvrp-refactor/Release/dvrp_refactor_test.exe'
    frozen = root/'build/arc-variants/baseline/Release/dvrp_refactor_test.exe'
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    paths = subprocess.check_output(git+['ls-files', '-z', '--', 'packages', 'reference/dvrp',
        'reference/instance', 'packages_dvrp/application/dvrp/instance']).decode().strip('\0').split('\0')
    digest = lambda x: hashlib.sha256(x.read_bytes()).hexdigest()
    before = {x: digest(root/x) for x in paths if (root/x).is_file()}
    (out/'protected-before.json').write_text(json.dumps(before))
    fixtures = {case: fixture(root, case, out) for case in args.cases.split(',')}
    metadata = dict(head=subprocess.check_output(git+['rev-parse', 'HEAD']).decode().strip(),
                    arguments=vars(args), binaryHash=digest(exe), frozenHash=digest(frozen) if args.frozen else None,
                    inputs={k: digest(v[0]) for k,v in fixtures.items()},
                    heuristic=True, knownUpperBound=False, threads=1, maxLabels=200000, batch=16,
                    sequential=True, cpu=os.environ.get('PROCESSOR_IDENTIFIER'), externalGraceSeconds=5)
    (out/'metadata.json').write_text(json.dumps(metadata, indent=2))
    results = []
    try:
        for case, (inp, stage) in fixtures.items():
            profiles = [(s, b, 'current', exe) for s in ('arc','arc-undirected','arc-aggregate','arc-undirected-aggregate') for b in ('plain','bucket')]
            if args.frozen and not case.startswith('multi:'):
                profiles += [('arc', b, 'frozen', frozen) for b in ('plain', 'bucket')]
            for repeat in range(1, args.repeats+1):
                for strategy, backend, profile, binary in (profiles if repeat%2 else profiles[::-1]):
                    key = f'{case.replace(":", "-")}-{strategy}-{backend}-{profile}-{repeat}'
                    r, log = run(binary, inp, strategy, backend, args.seconds, out, key)
                    r.update(case=case, strategy=strategy, backend=backend, profile=profile, repeat=repeat)
                    if profile == 'frozen':
                        r['selectedConnections'] = None  # Old executable has no BRANCH records.
                    r['validated'] = check_witness(log, stage, r.get('ub'))
                    assert r['status'] not in ('Error','ProcessFailure','NumericalUnresolved'), (key, r, log[-1000:])
                    if r['status'] == 'Optimal':
                        assert r['validated'] and r['exit'] == 0 and abs(r['ub']-r['lb']) < 1e-5, (key, r)
                    results.append(r)
                    with (out/'results.jsonl').open('a') as f: f.write(json.dumps(r)+'\n')
                    print(key, r['status'], r.get('seconds'), r.get('ub'), r.get('nodes_solved'), flush=True)
            group = [r for r in results if r['case'] == case]
            values = [r['ub'] for r in group if r['status'] == 'Optimal']
            if values:
                assert max(values)-min(values) < 1e-5, 'optima disagree'
                for r in group:
                    assert r.get('lb') is None or r['lb'] <= values[0]+1e-5, 'invalid lower bound'
                    assert not r['validated'] or r['ub'] >= values[0]-1e-5, 'incumbent below optimum'
        (out/'summary.json').write_text(json.dumps(dict(runs=len(results), validated=sum(r['validated'] for r in results), completed=True)))
    finally:
        changed = [x for x,h in before.items() if not (root/x).is_file() or digest(root/x) != h]
        (out/'protected-check.json').write_text(json.dumps(dict(files=len(before), changed=changed)))
        assert not changed, changed


if __name__ == '__main__':
    main()
