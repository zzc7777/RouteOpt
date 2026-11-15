"""Run the original executable without -u and audit Solomon routes independently.

All outputs are generated under a new build/ directory. The audit uses integer
tenths, not production cost/feasibility functions or the DVRP test oracle.
"""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import time


def load_instance(path):
    lines = path.read_text().splitlines()
    capacity = None
    nodes = {}
    for line in lines:
        fields = line.split()
        if len(fields) == 2 and all(f.isdigit() for f in fields) and not nodes:
            capacity = int(fields[1])
        if len(fields) == 7 and all(re.fullmatch(r'-?\d+', f) for f in fields):
            values = list(map(int, fields))
            nodes[values[0]] = values[1:]
    assert capacity is not None and 0 in nodes
    return capacity, nodes


def audit(path, routes, objective):
    capacity, nodes = load_instance(path)
    assert Counter(i for r in routes for i in r) == Counter({i: 1 for i in nodes if i != 0})
    total = 0
    for route in routes:
        assert route and len(route) == len(set(route))
        assert sum(nodes[i][2] for i in route) <= capacity
        now, prev = 0, 0
        for i in route + [0]:
            a, b = nodes[prev], nodes[i]
            d = math.isqrt(100 * ((a[0]-b[0])**2 + (a[1]-b[1])**2))
            total += d
            now += a[5] * 10 + d
            if i != 0:
                now = max(now, b[3] * 10)
            assert now <= b[4] * 10, (i, now, b[4]*10)
            prev = i
    assert abs(total / 10 - objective) < 1e-6, (total, objective)
    return total


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    p.add_argument('--cases', default='rc201:2:180,c204:1:180,r204:1:180')
    p.add_argument('--exe', default='packages/application/cvrp/bin/Release/cvrp.exe')
    args = p.parse_args()
    root = Path.cwd().resolve()
    output = (root / args.output).resolve()
    assert output.is_relative_to(root / 'build') and not output.exists()
    output.mkdir(parents=True)
    exe = (root / args.exe).resolve()
    digest = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    metadata = dict(arguments=vars(args), exeHash=digest(exe), knownUpperBound=False,
                    serial=True, inputHashes={}, commands=[])
    records = []
    expected = {'rc201': 1261.8, 'c204': 588.1}
    for spec in args.cases.split(','):
        name, repeats, seconds = spec.split(':')
        inp = root / f'packages/application/cvrp/instance/vrptw/{name.upper()}.txt'
        if not inp.exists():
            inp = root / f'reference/instance/solomon-100/In/{name.lower()}.txt'
        metadata['inputHashes'][name] = digest(inp)
        command = [str(exe), str(inp)]
        metadata['commands'].append(command)
        for repeat in range(1, int(repeats) + 1):
            key = f'{name}-{repeat}'
            began = time.perf_counter()
            stopped = False
            with (output / f'{key}.log').open('w') as out, (output / f'{key}.err').open('w') as err:
                process = subprocess.Popen(command, cwd=root/'packages/application/cvrp',
                                           stdout=out, stderr=err,
                                           creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
                try:
                    process.wait(timeout=float(seconds))
                except subprocess.TimeoutExpired:
                    stopped = True
                    process.kill()
                    process.wait()
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()
            text = re.sub(r'\x1b\[[0-9;]*m', '', (output / f'{key}.log').read_text(errors='replace'))
            result = dict(case=name, repeat=repeat, exit=process.returncode,
                          wallSeconds=time.perf_counter()-began, validated=False,
                          status='ExternalTimeLimit' if stopped else 'Incomplete')
            for field, label in [('ub', 'UB'), ('lb', 'LB'), ('solverSeconds', 'Elapsed Time')]:
                m = re.search('<'+label+r'=\s*([^>]+)>', text)
                if m:
                    result[field] = float(m[1])
            body = re.search(r'(?s)<Solution>\s*(.*?)<UB=', text)
            if body:
                routes = [[int(x) for x in line.split('-')]
                          for line in re.findall(r'^\s*(\d+(?:-\d+)*)\s*$', body[1], re.M)]
                result['integerTenths'] = audit(inp, routes, result['ub'])
                result['validated'] = True
                result['routes'] = routes
            if not stopped and process.returncode == 0 and 'ub' in result and abs(result['ub']-result['lb']) < 1e-6:
                result['status'] = 'Optimal'
                assert result['validated']
                if name in expected:
                    assert abs(result['ub'] - expected[name]) < 1e-6, result
            result['mipDiagnostics'] = [line for line in text.splitlines() if line.startswith('MIP_RESULT ')]
            records.append(result)
            (output/'results.json').write_text(json.dumps(records, indent=2))
            (output/'metadata.json').write_text(json.dumps(metadata, indent=2))
            print(key, result['status'], result.get('ub'), result['wallSeconds'], flush=True)
            assert stopped or process.returncode == 0, result
    for name in expected:
        selected = [r for r in records if r['case'] == name]
        assert all(r['status'] == 'Optimal' for r in selected), selected


if __name__ == '__main__':
    main()
