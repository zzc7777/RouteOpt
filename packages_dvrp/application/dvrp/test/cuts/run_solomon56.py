"""Serial Solomon-100 BP benchmark. No production edits and no known UB input.

Python 3.10+, standard library only. Run --help; default: 56 cases, 300s each,
directed start-specific branching, ng8 + layered pricing, plain labels, cuts off,
4,000,000 retained labels per start/pricing call (production default unchanged).
Reference distances are comparisons, not an independent optimality certificate.
"""
import argparse
from collections import Counter
import csv
import ctypes
from datetime import datetime
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import Memory, check_witness, fields

ROOT = Path(__file__).resolve().parents[5]
CASES = [f'{family}{i:02d}' for family, count in
         [('c1', 9), ('c2', 8), ('r1', 12), ('r2', 11), ('rc1', 8), ('rc2', 8)]
         for i in range(1, count+1)]
TOL = 1e-5
DEFAULT_MAX_LABELS = 4000000


def digest(path):
    with path.open('rb') as f:
        h = hashlib.sha256()
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
        return h.hexdigest()


def dump(path, value):
    atomic_text(path, json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + '\n')


def atomic_text(path, value, encoding='utf-8'):
    temp = path.with_suffix(path.suffix + '.tmp')
    temp.write_text(value, encoding=encoding)
    temp.replace(path)


def input_data(source):
    """Keep the Solomon text/first seven fields; append only disclosure=0."""
    lines = source.read_text(encoding='utf-8-sig').splitlines()
    rows, capacity = [], None
    for line in lines:
        parts = line.split()
        if len(parts) == 2 and parts[0].isdigit() and not rows:
            capacity = float(parts[1])
        if len(parts) == 7 and parts[0].isdigit():
            row = list(map(float, parts))
            if not all(math.isfinite(x) for x in row):
                raise ValueError(f'Non-finite input: {source}')
            rows.append(row)
    if len(rows) != 101 or [r[0] for r in rows] != list(range(101)):
        raise ValueError(f'Expected depot 0 and customers 1..100: {source}')
    if capacity is None or not math.isfinite(capacity) or capacity <= 0 or rows[0][4] != 0:
        raise ValueError(f'Invalid capacity / unsupported depot ready time: {source}')
    generated = []
    for line in lines:
        parts = line.split()
        if len(parts) == 7 and parts[0].isdigit():
            line += ' 0'
        elif 'CUST' in line.upper() and 'SERVICE' in line.upper():
            line += ' DISCLOSURE_TIME'
        generated.append(line)
    stage = dict(customers={int(r[0]): r[1:] for r in rows[1:]},
                 starts={0: [rows[0][1], rows[0][2], 0, capacity]},
                 depot=[rows[0][1], rows[0][2], rows[0][5]])
    return '\n'.join(generated) + '\n', stage


def references(path):
    result = {}
    with path.open(encoding='utf-8-sig', newline='') as f:
        for row in csv.DictReader(f):
            name = row['instance'].lower()
            value = float(row['benchmark_distance'])
            if name in result or not math.isfinite(value) or value <= 0:
                raise ValueError(f'Invalid/duplicate reference: {name}')
            result[name] = value
    if set(result) != set(CASES):
        raise ValueError('Reference CSV must contain exactly the 56 Solomon cases')
    return result


def parse_result(log, returncode, reason=None):
    matches = re.findall(r'^SOLVE .*$', log, re.M)
    row = dict(status=reason or 'ProcessFailure', exit=returncode, errors=[])
    if len(matches) > 1:
        row['errors'].append('multiple SOLVE records')
    if matches:
        f = fields(matches[-1])
        row['reportedStatus'] = f.get('status')
        row['status'] = reason or f.get('status', 'ProcessFailure')
        row['message'] = f.get('message', '')
        for key, value in f.items():
            if key in ('status', 'message'):
                continue
            try:
                number = None if value == 'null' else float(value)
                if number is not None and not math.isfinite(number):
                    raise ValueError('non-finite number')
                row[key] = number
            except ValueError:
                row[key] = None
                row['errors'].append(f'invalid numeric field {key}={value}')
    return row


def assess(row, log, stage, reference):
    """Feasibility, BP closure and reference agreement remain separate flags."""
    row.update(validated=False, provenOptimal=False, benchmarkMatch=False,
               benchmarkDistance=reference, benchmarkDelta=None,
               vehicleCount=len(re.findall(r'^ROUTE .*$', log, re.M)))
    ub, lb = row.get('ub'), row.get('lb')
    has_routes = row['vehicleCount'] > 0
    if has_routes or ub is not None:
        try:
            if not check_witness(log, stage, ub):
                raise ValueError('finite UB without an integer route witness')
            row['validated'] = True
        except (AssertionError, ValueError, KeyError) as e:
            row['errors'].append('route audit: ' + str(e))
    if ub is not None and lb is not None and lb > ub + TOL:
        row['errors'].append('LB exceeds UB')
    if row['status'] == 'Optimal':
        if row['exit'] != 0 or not row['validated'] or lb is None or ub is None or abs(ub-lb) > TOL:
            row['errors'].append('invalid Optimal status / exit / witness / gap')
    elif row['status'] in ('TimeLimit', 'ResourceLimit'):
        if row['exit'] != 4:
            row['errors'].append('unexpected exit for an interrupted BP solve')
    elif row['status'] not in ('ExternalTimeLimit', 'ExternalMemoryLimit'):
        row['errors'].append('unexpected solver status: ' + row['status'])
    row['provenOptimal'] = row['status'] == 'Optimal' and not row['errors']
    if row['validated']:
        row['benchmarkDelta'] = ub-reference
        row['benchmarkMatch'] = abs(ub-reference) <= TOL
    # Reference-only discrepancies require review, not a silent change of model/expectation.
    row['referenceReview'] = bool(
        (row['provenOptimal'] and not row['benchmarkMatch']) or
        (row['validated'] and ub < reference-TOL) or
        (lb is not None and lb > reference+TOL))
    return row


def run_process(command, out, key, seconds, memory_mib):
    begin, peak, reason = time.perf_counter(), 0, None
    with (out / f'{key}.log').open('w', encoding='utf-8') as stdout, \
            (out / f'{key}.err').open('w', encoding='utf-8') as stderr:
        p = subprocess.Popen(command, stdout=stdout, stderr=stderr, cwd=out,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        try:
            dump(out / 'active.json', dict(pid=p.pid, case=key, command=command))
            while p.poll() is None:
                if os.name == 'nt':
                    m = Memory(); m.cb = ctypes.sizeof(m)
                    if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(p._handle), ctypes.byref(m), m.cb):
                        peak = max(peak, m.PeakWorkingSetSize)
                if peak > memory_mib * 1048576:
                    reason = 'ExternalMemoryLimit'
                elif time.perf_counter() - begin >= seconds:
                    reason = 'ExternalTimeLimit'
                if reason:
                    p.kill()
                    break
                time.sleep(.02)
            p.wait()
        finally:
            if p.poll() is None:
                p.kill(); p.wait()
            (out / 'active.json').unlink(missing_ok=True)
    log = (out / f'{key}.log').read_text(encoding='utf-8', errors='replace')
    row = parse_result(log, p.returncode, reason)
    row.update(wallSeconds=time.perf_counter()-begin, peakMiB=peak/1048576,
               log=f'{key}.log', stderr=f'{key}.err', command=command)
    return row, log


def totals(rows, expected):
    return dict(total=expected, attempted=len(rows), pending=expected-len(rows),
                statuses=dict(Counter(r['status'] for r in rows)),
                provenOptimal=sum(r['provenOptimal'] for r in rows),
                optimalAndReferenceMatch=sum(r['provenOptimal'] and r['benchmarkMatch'] for r in rows),
                verifiedIncumbents=sum(r['validated'] for r in rows),
                unfinishedWithIncumbent=sum(r['validated'] and not r['provenOptimal'] for r in rows),
                auditErrors=sum(bool(r['errors']) for r in rows),
                referenceReview=sum(r['referenceReview'] for r in rows))


def save_summary(out, rows, config):
    summary = totals(rows, len(config['cases']))
    dump(out / 'summary.json', summary)
    keys = ['case', 'status', 'provenOptimal', 'validated', 'benchmarkMatch', 'referenceReview',
            'seconds', 'wallSeconds', 'ub', 'lb', 'benchmarkDistance', 'benchmarkDelta',
            'vehicleCount', 'nodes_solved', 'pricing_calls', 'cut_rcc', 'cut_lm', 'peakMiB', 'errors', 'log']
    buffer = io.StringIO(newline='')
    writer = csv.DictWriter(buffer, fieldnames=keys, extrasaction='ignore')
    writer.writeheader(); writer.writerows(rows)
    text = ['# Solomon 100 客户批量测试', '',
            f"配置：{config['backend']}；cuts={config['cuts']}；scope={config['scope']}；每例外部截止 {config['seconds']:g} 秒；每起点定价标签上限 {config['maxLabels']}。",
            '静态单起点；专属有向弧；ng8＋分层启发式；单线程；没有输入已知上界。', '',
            f"进度 {summary['attempted']}/{summary['total']}；BP已证最优且路线通过 {summary['provenOptimal']}；其中参考距离一致 {summary['optimalAndReferenceMatch']}。",
            f"有独立可行见证 {summary['verifiedIncumbents']}；未完成但有见证 {summary['unfinishedWithIncumbent']}；核查异常 {summary['auditErrors']}；参考差异待核对 {summary['referenceReview']}。", '',
            '参考值取本地 benchmark-reference.csv，仅比较距离，不约束车辆数；相等不是独立最优性证明。',
            '超时/资源上限不等于不可行；外部杀进程可能没有可导出的见证。未运行条目不计失败。',
            '时间包括单次程序报告秒数及进程墙钟；硬截止受操作系统调度影响，不含构建/核查时间。', '',
            '| 实例 | 状态 | 秒 | UB | LB | 参考距离 | 路线核查 | 与参考相符 | 异常 |',
            '| --- | --- | ---: | ---: | ---: | ---: | --- | --- | --- |']
    for r in rows:
        fmt = lambda v: '-' if v is None else f'{v:.3f}'
        note = '; '.join(r['errors']) or ('参考差异待核对' if r['referenceReview'] else '-')
        text.append(f"| {r['case']} | {r['status']} | {fmt(r.get('seconds', r['wallSeconds']))} | {fmt(r.get('ub'))} | {fmt(r.get('lb'))} | {fmt(r['benchmarkDistance'])} | {'通过' if r['validated'] else '无/未通过'} | {'是' if r['benchmarkMatch'] else '否/无见证'} | {note.replace('|', '/')} |")
    for path, content, encoding in [(out/'results.csv', buffer.getvalue(), 'utf-8-sig'),
                                     (out/'summary.md', '\n'.join(text)+'\n', 'utf-8')]:
        try:
            atomic_text(path, content, encoding)
        except PermissionError:
            print(f'WARNING: close the open report to allow refresh: {path}', flush=True)


def load_results(out, cases):
    path = out / 'results.jsonl'
    if not path.exists():
        return []
    rows = [json.loads(line) for line in path.read_text(encoding='utf-8').splitlines() if line.strip()]
    names = [r['case'] for r in rows]
    if len(set(names)) != len(names) or not set(names) <= set(cases):
        raise ValueError('Duplicate/unexpected result: refusing to resume')
    for r in rows:
        for key in ('log', 'stderr'):
            if digest(out/r[key]) != r[key+'Hash']:
                raise ValueError(f"Changed saved {key}: {r['case']}")
    return rows


def build_program(args, out):
    build = (ROOT / args.build_dir).resolve()
    if not build.is_relative_to(ROOT / 'build') or build == ROOT/'build':
        raise ValueError('build-dir must be a subdirectory of repository build/')
    configure = ['cmake', '-S', str(ROOT/'packages_dvrp/application/dvrp'), '-B', str(build),
                 '-DBUILD_TESTING=ON', '-DDVRP_BUILD_BP_SOLVER_TESTS=ON', '-DROUTEOPT_SOLVER=CPLEX']
    if not (build/'CMakeCache.txt').exists():
        if os.name == 'nt':
            configure += ['-G', 'Visual Studio 17 2022', '-A', 'x64']
        configure += ['-DCMAKE_BUILD_TYPE=Release']
    if args.cplex_root:
        configure += ['-DCPLEX_ROOT=' + args.cplex_root]
    for key, command in [('configure', configure), ('build', ['cmake', '--build', str(build),
            '--config', 'Release', '--target', 'dvrp_refactor_test', '--parallel', '2'])]:
        print(f'{key}: see {out / (key+".log")}', flush=True)
        with (out / f'{key}.log').open('w', encoding='utf-8') as f:
            subprocess.run(command, cwd=ROOT, stdout=f, stderr=subprocess.STDOUT, check=True)
    name = 'dvrp_refactor_test.exe' if os.name == 'nt' else 'dvrp_refactor_test'
    exe = build/'Release'/name
    if not exe.exists():
        exe = build/name
    binary = out/'bin'; binary.mkdir()
    for path in [exe, *exe.parent.glob('*.dll')]:
        shutil.copy2(path, binary/path.name)
    return binary/name


def evidence_hashes():
    # Source and test-driver changes invalidate resume, documentation-only edits do not.
    paths = [p for p in (ROOT/'packages_dvrp').rglob('*') if p.is_file() and
             (p.suffix in ('.cpp', '.hpp', '.h', '.cmake') or p.name == 'CMakeLists.txt')]
    paths += [Path(__file__).resolve(), ROOT/'packages_dvrp/application/dvrp/test/branching/run_arc_performance.py']
    paths += [ROOT/f'reference/instance/solomon-100/In/{name}.txt' for name in CASES]
    paths += [ROOT/'reference/benchmark-reference/benchmark-reference.csv']
    return {p.relative_to(ROOT).as_posix(): digest(p) for p in paths}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cuts', choices=['off', 'rcc', 'lm', 'both'], default='off')
    parser.add_argument('--backend', choices=['plain', 'bucket'], default='plain')
    parser.add_argument('--scope', choices=['root', 'tree'], default='root')
    parser.add_argument('--seconds', type=float, default=300, help='Per-instance external wall limit, 2..300')
    parser.add_argument('--memory-mib', type=float, default=6144, help='Windows external working-set protection')
    parser.add_argument('--max-labels', type=int, default=DEFAULT_MAX_LABELS,
                        help='Retained labels per start/pricing call, 1..4000000 (default: 4000000)')
    parser.add_argument('--cases', default='all', help='all (56), or comma-separated names for smoke tests')
    parser.add_argument('--output', help='Fresh build/ subdirectory; default build/solomon56-CUTS-BACKEND-SCOPE-labelsN')
    parser.add_argument('--resume', action='store_true', help='Reuse saved binary/config, skip all recorded cases')
    parser.add_argument('--build-dir', default='build/cuts-c2-20261118/full')
    parser.add_argument('--cplex-root', help='Optional CPLEX installation, otherwise use existing CMake cache/environment')
    args = parser.parse_args()
    if sys.flags.optimize:
        parser.error('Do not use python -O: the independent checker requires assertions')
    if not math.isfinite(args.seconds) or not 2 <= args.seconds <= 300 or not math.isfinite(args.memory_mib) or args.memory_mib <= 0:
        parser.error('seconds must be 2..300; memory-mib must be positive and finite')
    if not 1 <= args.max_labels <= DEFAULT_MAX_LABELS:
        parser.error('max-labels must be between 1 and 4000000')
    cases = CASES if args.cases == 'all' else args.cases.lower().split(',')
    if not cases or len(set(cases)) != len(cases) or not set(cases) <= set(CASES):
        parser.error('Invalid/duplicate case names')
    config = dict(cases=cases, backend=args.backend, cuts=args.cuts, scope=args.scope,
                  seconds=args.seconds, memoryMiB=args.memory_mib, maxLabels=args.max_labels)
    out = (ROOT / (args.output or f'build/solomon56-{args.cuts}-{args.backend}-{args.scope}-labels{args.max_labels}')).resolve()
    if not out.is_relative_to(ROOT/'build') or out == ROOT/'build':
        parser.error('Output must be a subdirectory of repository build/')
    if args.resume != out.exists():
        parser.error('Use a NEW output directory, or --resume with an existing run')
    ref = references(ROOT/'reference/benchmark-reference/benchmark-reference.csv')
    inputs = {name: input_data(ROOT/f'reference/instance/solomon-100/In/{name}.txt') for name in CASES}
    hashes = evidence_hashes()
    out.mkdir(parents=True, exist_ok=args.resume)
    lock = out/'run.lock'
    try:
        fd = os.open(lock, os.O_WRONLY | os.O_CREAT | os.O_EXCL)
    except FileExistsError:
        raise ValueError(f'Run is locked: {lock}. Check the old process before removing a stale lock.')
    with os.fdopen(fd, 'w') as f:
        f.write(str(os.getpid()))
    rows, ready = [], False
    try:
        if args.resume:
            meta = json.loads((out/'metadata.json').read_text(encoding='utf-8'))
            if meta['config'] != config or meta['sourceAndInputHashes'] != hashes:
                raise ValueError('Configuration/source/input changed: use a new output directory')
            for path, h in meta['binaryHashes'].items():
                if digest(out/path) != h:
                    raise ValueError('Saved binary/runtime changed')
            exe = out/meta['exe']
            rows = load_results(out, cases)
        else:
            exe = build_program(args, out)
            git = ['git', '-c', f'safe.directory={ROOT.as_posix()}']
            meta = dict(version=1, created=datetime.now().astimezone().isoformat(), config=config,
                        head=subprocess.check_output(git+['rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
                        workingTree=subprocess.check_output(git+['status', '--porcelain'], cwd=ROOT, text=True),
                        exe=exe.relative_to(out).as_posix(),
                        binaryHashes={p.relative_to(out).as_posix(): digest(p) for p in exe.parent.iterdir() if p.is_file()},
                        sourceAndInputHashes=hashes, knownUpperBound=False, threads=1, ngInitialSize=8,
                        layeredPricing=True, batchSize=16, maxLabels=args.max_labels, maxRoutes=100000,
                        maxNodes=10000, maxCgIterations=10000, internalSeconds=args.seconds-1,
                        cpu=os.environ.get('PROCESSOR_IDENTIFIER'), python=sys.version)
            dump(out/'metadata.json', meta)
        for name in cases:
            target = out/f'{name}-100.txt'
            text = inputs[name][0]
            if args.resume:
                if target.read_text(encoding='utf-8') != text:
                    raise ValueError('Generated input changed: ' + name)
            else:
                target.write_text(text, encoding='utf-8')
        ready = True
        save_summary(out, rows, config)
        done = {r['case'] for r in rows}
        print(f'Output: {out}\nPending: {len(cases)-len(done)}; worst-case solving time {(len(cases)-len(done))*args.seconds/3600:.2f} hours. Ctrl+C is resumable.', flush=True)
        print(f'Label limit per start/pricing call: {args.max_labels}; memory protection: {args.memory_mib:g} MiB.', flush=True)
        for name in cases:
            if name in done:
                continue
            command = [str(exe), 'performance-cuts', str(out/f'{name}-100.txt'),
                       str(args.seconds-1), 'arc', args.backend, args.cuts, args.scope, str(args.max_labels)]
            print(f'[{len(rows)+1}/{len(cases)}] {name} ...', flush=True)
            row, log = run_process(command, out, name, args.seconds, args.memory_mib)
            row['case'] = name
            if row.get('reportedStatus') and row.get('max_labels') != args.max_labels:
                row['errors'].append('solver label budget does not match requested max-labels')
            assess(row, log, inputs[name][1], ref[name])
            for key in ('log', 'stderr'):
                row[key+'Hash'] = digest(out/row[key])
            with (out/'results.jsonl').open('a', encoding='utf-8') as f:
                f.write(json.dumps(row, ensure_ascii=False, allow_nan=False)+'\n')
                f.flush(); os.fsync(f.fileno())
            rows.append(row)
            save_summary(out, rows, config)
            print(f"  {row['status']} {row.get('seconds', row['wallSeconds']):.2f}s UB={row.get('ub')} LB={row.get('lb')} audit={row['validated']} referenceMatch={row['benchmarkMatch']}", flush=True)
            if row['errors'] or row['referenceReview']:
                print('  *** REVIEW: ' + '; '.join(row['errors'] or ['reference discrepancy']), flush=True)
        return 2 if any(r['errors'] or r['referenceReview'] for r in rows) else 0
    except KeyboardInterrupt:
        print('\nInterrupted. Recorded results kept; rerun the same command with --resume.', flush=True)
        return 130
    finally:
        try:
            if ready:
                save_summary(out, rows, config)
                changed = [path for path, h in hashes.items() if not (ROOT/path).is_file() or digest(ROOT/path) != h]
                dump(out/'integrity.json', dict(checked=len(hashes), changed=changed))
                print(json.dumps(totals(rows, len(cases)), ensure_ascii=False), flush=True)
                print(f'Report: {out / "summary.md"}', flush=True)
                if changed:
                    raise ValueError('Sources/inputs changed during run; see integrity.json')
        finally:
            lock.unlink(missing_ok=True)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        sys.exit(2)
