"""Frozen RouteOpt Solomon-100 baseline, Windows/Python 3.10+, standard library.

No production edits, no known UB, no automatic full experiment on import.
Run --help. A new batch builds a private source copy; --resume never rebuilds.
"""
import argparse
from collections import Counter
from contextlib import contextmanager
import csv
import ctypes
from datetime import datetime
import hashlib
import io
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import subprocess
import sys
import time

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[5]
CHECKER = ROOT / 'packages_dvrp/application/dvrp/test/branching/run_arc_performance.py'
sys.path.insert(0, str(CHECKER.parent))
from run_arc_performance import Memory, check_witness

CASES = [f'{family}{i:02d}' for family, count in
         [('c1', 9), ('c2', 8), ('r1', 12), ('r2', 11), ('rc1', 8), ('rc2', 8)]
         for i in range(1, count + 1)]
TOL = 1e-5
SCHEMA = 1
PROTECTED = ['packages', 'reference/dvrp', 'reference/instance',
             'packages_dvrp/application/dvrp/instance', 'reference/benchmark-reference']


def digest(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def atomic_text(path, text):
    path = Path(path)
    temp = path.with_name(path.name + '.tmp')
    with temp.open('w', encoding='utf-8', newline='\n') as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())
    temp.replace(path)


def dump(path, value):
    atomic_text(path, json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + '\n')


def read_json(path):
    def invalid(value):
        raise ValueError('Non-finite JSON: ' + value)
    return json.loads(Path(path).read_text(encoding='utf-8'), parse_constant=invalid)


def child_path(base, relative):
    path = (base / relative).resolve()
    if not path.is_relative_to(base.resolve()) or path == base.resolve():
        raise ValueError('Path escapes its directory: ' + str(relative))
    return path


def git(*args):
    return subprocess.check_output(['git', '-c', f'safe.directory={ROOT.as_posix()}',
                                   *args], cwd=ROOT).decode('utf-8')


def tracked(*paths):
    return [s for s in git('ls-files', '-z', '--', *paths).split('\0') if s]


def hashes(base, paths):
    return {str(p).replace('\\', '/'): digest(child_path(base, p)) for p in sorted(set(paths))}


def changed(base, expected):
    return [p for p, h in expected.items()
            if not child_path(base, p).is_file() or digest(child_path(base, p)) != h]


@contextmanager
def run_lock(out):
    lock = out / 'run.lock'
    try:
        fd = os.open(lock, os.O_WRONLY | os.O_CREAT | os.O_EXCL)
    except FileExistsError as exc:
        raise ValueError(f'Locked: {lock}. Check the recorded process before removing a stale lock.') from exc
    try:
        with os.fdopen(fd, 'w') as f:
            f.write(str(os.getpid()))
        yield
    finally:
        lock.unlink(missing_ok=True)


def load_input(path, expected_customers=100):
    rows, capacity = [], None
    for line in Path(path).read_text(encoding='utf-8-sig').splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0].isdigit() and not rows:
            capacity = float(parts[1])
        elif len(parts) == 7 and parts[0].isdigit():
            rows.append(list(map(float, parts)))
    if (len(rows) != expected_customers + 1 or
            [r[0] for r in rows] != list(range(expected_customers + 1)) or
            any(not math.isfinite(v) for r in rows for v in r) or
            capacity is None or not math.isfinite(capacity) or capacity <= 0 or
            rows[0][3] != 0 or rows[0][4] != 0 or rows[0][6] != 0):
        raise ValueError('Invalid Solomon input: ' + str(path))
    if any(r[3] < 0 or r[4] < 0 or r[4] > r[5] or r[6] < 0 for r in rows):
        raise ValueError('Invalid Solomon resources: ' + str(path))
    return dict(customers={int(r[0]): r[1:] for r in rows[1:]},
                starts={0: [rows[0][1], rows[0][2], 0, capacity]},
                depot=[rows[0][1], rows[0][2], rows[0][5]])


def references(path):
    result = {}
    with Path(path).open(encoding='utf-8-sig', newline='') as f:
        for row in csv.DictReader(f):
            name, value = row['instance'].lower(), float(row['benchmark_distance'])
            if name in result or not math.isfinite(value) or value <= 0:
                raise ValueError('Invalid reference: ' + name)
            result[name] = value
    if set(result) != set(CASES):
        raise ValueError('Reference must contain exactly 56 distinct cases')
    return result


def assess(log, returncode, reason, stage, reference, case):
    """Only the final printOptSol block supplies global bounds. Never scrape node logs."""
    log = re.sub(r'\x1b\[[0-9;]*m', '', log)
    row = dict(status=reason or 'IncompleteOutput', exit=returncode, stopReason=reason,
               reportedUb=None, ub=None, lb=None, gap=None, programSeconds=None, nodes=None,
               routes=[], validated=False, optimal=False, reference=reference,
               referenceMatch=None, review=False, errors=[])
    blocks = re.findall(r'<Instance:\s*([^>]+)>\s*<Solution>\s*(.*?)'
                        r'<Global Gap=\s*([^>]+)>', log, re.S)
    if len(blocks) != 1:
        if len(blocks) > 1 or not reason:
            row['errors'].append('Missing/ambiguous final solution block')
    else:
        instance, body, printed_gap = blocks[0]
        if instance.strip().lower() != case:
            row['errors'].append('Final instance name differs from input')
        for key, name in [('reportedUb', 'UB'), ('lb', 'LB'),
                          ('programSeconds', 'Elapsed Time'), ('nodes', 'Nodes Explored')]:
            values = re.findall(r'<' + name + r'=\s*([^>]+)>', body)
            try:
                value = float(values[0]) if len(values) == 1 else math.nan
                if not math.isfinite(value) or value < -TOL:
                    raise ValueError('invalid value')
                row[key] = value
            except ValueError:
                row['errors'].append('Invalid final ' + name)
        try:
            if not math.isfinite(float(printed_gap.strip().removesuffix('%'))):
                raise ValueError('invalid gap')
        except ValueError:
            row['errors'].append('Invalid printed gap')
        if row['nodes'] is not None and row['nodes'] != int(row['nodes']):
            row['errors'].append('Non-integer node count')
        route_text = body.split('<UB=')[0].strip()
        if route_text:
            lines = route_text.splitlines()
            if any(not re.fullmatch(r'\d+(?:-\d+)*', s.strip()) for s in lines):
                row['errors'].append('Malformed route text')
            else:
                row['routes'] = [[int(i) for i in s.strip().split('-')] for s in lines]
                witness = '\n'.join('ROUTE start=0 customers=[' + ','.join(map(str, r)) + ']'
                                    for r in row['routes'])
                try:
                    row['validated'] = check_witness(witness, stage, row['reportedUb'])
                except (AssertionError, ValueError, KeyError, OverflowError) as exc:
                    row['errors'].append('Route audit: ' + str(exc))
        if row['validated']:
            row['ub'] = row['reportedUb']
            row['referenceMatch'] = abs(row['ub'] - reference) <= TOL
            if row['ub'] < reference - TOL:
                row['errors'].append('Feasible witness better than reference: review required')
        if row['lb'] is not None and row['reportedUb'] is not None and row['lb'] > row['reportedUb'] + TOL:
            row['errors'].append('LB exceeds reported UB')
        if row['ub'] is not None and row['lb'] is not None:
            row['gap'] = max(0., row['ub'] - row['lb']) / max(1., abs(row['ub']))
            if not reason and returncode == 0 and abs(row['ub'] - row['lb']) <= TOL:
                row['optimal'] = not row['errors']
                if not row['referenceMatch']:
                    row['errors'].append('Claimed optimum differs from reference: review required')
        if not reason and returncode == 0:
            row['status'] = 'Optimal' if row['optimal'] else 'Incomplete'
    if returncode != 0 and not reason:
        row['status'] = 'ProcessError'
        row['errors'].append('Nonzero process exit')
    if reason == 'MonitorError':
        row['errors'].append('Memory monitoring failed')
    if reason == 'CleanupError':
        row['errors'].append('Process-tree cleanup requires review')
    if row['errors']:
        row['optimal'] = False
        row['review'] = True
        if returncode == 0 and not reason:
            row['status'] = 'AuditFailure'
    return row


def read_cache(path):
    result = {}
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            m = re.match(r'([^/#][^:=]*):[^=]+=(.*)', line)
            if m:
                result[m[1]] = m[2]
    return result


def local_dependencies(cplex_arg):
    """Only installation hints are reused, never the old binary or build flags."""
    cache = read_cache(ROOT / 'packages/application/cvrp/build/CMakeCache.txt')
    cplex = cplex_arg or cache.get('CPLEX_ROOT')
    if not cplex:
        for key in ('CPLEX_STUDIO_DIR221', 'CPLEX_STUDIO_DIR201', 'CPLEX_STUDIO_DIR129'):
            if os.environ.get(key):
                cplex = str(Path(os.environ[key]) / 'cplex')
                break
    if not cplex:
        raise ValueError('Set --cplex-root to the installed CPLEX directory')
    cplex = Path(cplex).resolve()
    if (cplex / 'cplex/include/ilcplex/cplex.h').is_file():
        cplex = cplex / 'cplex'
    if not (cplex / 'include/ilcplex/cplex.h').is_file():
        raise ValueError('Missing CPLEX headers: ' + str(cplex))
    zlib = cache.get('ZLIB_ROOT') or os.environ.get('ZLIB_ROOT')
    if not zlib and cache.get('ZLIB_INCLUDE_DIR'):
        zlib = str(Path(cache['ZLIB_INCLUDE_DIR']).parent)
    if not zlib:
        raise ValueError('Set environment ZLIB_ROOT to an installed ZLIB (no automatic download)')
    zlib = Path(zlib).resolve()
    if not (zlib / 'include/zlib.h').is_file():
        raise ValueError('Missing ZLIB: ' + str(zlib))
    return cplex, zlib


def inventory():
    source = [p for p in tracked('packages') if
              not any(s in Path(p).parts for s in ('build', 'bin', 'instance', '.git'))]
    # Installed vendor libraries/headers may be ignored by Git; freeze them explicitly.
    for folder in ('packages/external/boost', 'packages/external/eigen',
                   'packages/external/xgb/include', 'packages/application/cvrp/lib/hgs/include'):
        source += [p.relative_to(ROOT).as_posix() for p in (ROOT/folder).rglob('*') if p.is_file()]
    for name in ('packages/external/cvrpsep/obj/Release/cvrpsep.lib',
                 'packages/external/xgb/lib/xgboost.lib', 'packages/external/xgb/lib/xgboost.dll',
                 'packages/application/cvrp/lib/hgs/lib/hgscvrp.lib'):
        if not (ROOT/name).is_file():
            raise ValueError('Required prebuilt dependency missing: ' + name)
        source.append(name)
    source = sorted(set(source))
    protected = hashes(ROOT, [*tracked(*PROTECTED), *source])
    return source, protected


def check_profile(source_root):
    text = (source_root/'packages/application/cvrp/src/main/include/cvrp_macro.hpp').read_text(encoding='utf-8')
    checks = [r'app_type\{APPLICATION_TYPE::VRPTW\}', r'vrptw_type\{VRPTW_TYPE::SINGLE_RESOURCE\}',
              r'ml_type\{ML_TYPE::ML_USE_MODEL\}', r'IF_HGS_HEURISTIC\s*=\s*false',
              r'NUM_THREADS_LP\s*=\s*1\s*;', r'IF_WRITE_NODE_OUT\{false\}']
    if any(not re.search(pattern, text) for pattern in checks):
        raise ValueError('Source profile changed; review baseline protocol instead of patching source')


def stop_process(process):
    warnings = []
    try:
        if process.poll() is None and os.name == 'nt':
            try:
                result = subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                        creationflags=subprocess.CREATE_NO_WINDOW, timeout=15)
                if result.returncode and process.poll() is None:
                    warnings.append('taskkill failed to terminate the process tree')
            except (OSError, subprocess.TimeoutExpired) as exc:
                warnings.append('taskkill failed: ' + type(exc).__name__)
    finally:
        # Even taskkill timeout, launch failure or interruption must not skip
        # direct-child termination/reaping. Popen owns the Windows handle.
        try:
            if process.poll() is None:
                try:
                    process.kill()
                except OSError:
                    if process.poll() is None:
                        raise
        finally:
            process.wait(timeout=15)
    return warnings


def logged_command(command, path, cwd):
    print(f'{path.stem}: {path}', flush=True)
    with path.open('w', encoding='utf-8') as f:
        p = subprocess.Popen(command, cwd=cwd, stdout=f, stderr=subprocess.STDOUT,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        try:
            if p.wait() != 0:
                raise ValueError('Command failed; see ' + str(path))
        finally:
            stop_process(p)


def host_info():
    power = 'unknown'
    if os.name == 'nt':
        try:
            power = subprocess.check_output(['powercfg', '/getactivescheme'], timeout=10).decode(errors='replace').strip()
        except (OSError, subprocess.SubprocessError):
            pass
    return dict(platform=platform.platform(), machine=platform.machine(),
                cpu=os.environ.get('PROCESSOR_IDENTIFIER', platform.processor()),
                logicalCpus=os.cpu_count(), powerPlan=power, python=sys.version)


def freeze_build(out, config, cplex_arg, source, protected):
    if git('status', '--porcelain', '--untracked-files=normal', '--', 'packages').strip():
        raise ValueError('Original packages/ has uncommitted files; review before freezing')
    check_profile(ROOT)
    cplex, zlib = local_dependencies(cplex_arg)
    snap = out/'source'
    print(f'Freezing {len(source)} files; original sources will not be built in place.', flush=True)
    for name in source:
        dst = snap/name
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT/name, dst)
    inputs = out/'inputs'
    inputs.mkdir()
    for case in config['cases']:
        src = ROOT/f'reference/instance/solomon-100/In/{case}.txt'
        load_input(src)
        shutil.copy2(src, inputs/f'{case}.txt')
    shutil.copy2(ROOT/'reference/benchmark-reference/benchmark-reference.csv', inputs/'reference.csv')
    # Freeze ZLIB files and explicitly select them so CMake cannot silently find a different version.
    dep = out/'dependencies/zlib'
    dep.mkdir(parents=True)
    for name in ('include/zlib.h', 'include/zconf.h', 'lib/z.lib', 'bin/zlib.dll'):
        src = zlib/name
        if not src.is_file():
            raise ValueError('Missing installed ZLIB file: ' + str(src))
        dst = dep/name
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
    compile_dir = out/'compile'
    configure = ['cmake', '-S', str(snap/'packages/application/cvrp'), '-B', str(compile_dir),
                 '-G', 'Visual Studio 17 2022', '-A', 'x64', '-DCMAKE_BUILD_TYPE=Release',
                 '-DROUTEOPT_SOLVER=CPLEX', '-DCPLEX_ROOT=' + str(cplex),
                 '-DLABEL_ASSIGN_OVERRIDE=320000', '-DENABLE_VALGRIND_MEM_CHECK=OFF',
                 '-DZLIB_INCLUDE_DIR=' + str(dep/'include'),
                 '-DZLIB_LIBRARY_RELEASE=' + str(dep/'lib/z.lib')]
    build = ['cmake', '--build', str(compile_dir), '--config', 'Release', '--target', 'cvrp', '--parallel', '2']
    dump(out/'build-commands.json', [configure, build])
    logged_command(configure, out/'configure.log', out)
    cache = read_cache(compile_dir/'CMakeCache.txt')
    for key, expected in [('ROUTEOPT_SOLVER', 'CPLEX'), ('LABEL_ASSIGN_OVERRIDE', '320000'),
                          ('ENABLE_VALGRIND_MEM_CHECK', 'OFF')]:
        if cache.get(key) != expected:
            raise ValueError('Build configuration mismatch: ' + key)
    for key in ('XGB_LIBRARY', 'HGS_LIBRARY', 'CVRPSEP_LIBRARY', 'XGB_INCLUDE_DIR', 'HGS_INCLUDE_DIR'):
        if not Path(cache.get(key, '')).resolve().is_relative_to(snap):
            raise ValueError('Build escaped frozen dependencies: ' + key)
    logged_command(build, out/'build.log', out)
    runtime = out/'runtime'
    runtime.mkdir()
    binary = snap/'packages/application/cvrp/bin/Release/cvrp.exe'
    for src in [binary, *binary.parent.glob('*.dll'), dep/'bin/zlib.dll']:
        shutil.copy2(src, runtime/src.name)
    cplex_dlls = list((cplex/'bin/x64_win64').glob('cplex*.dll'))
    if len(cplex_dlls) != 1:
        raise ValueError('Expected one CPLEX runtime DLL; cannot freeze runtime')
    shutil.copy2(cplex_dlls[0], runtime/cplex_dlls[0].name)
    shutil.copytree(snap/'packages/application/cvrp/model', runtime/'model')
    external = [*cplex.glob('include/ilcplex/*.h'),
                *cplex.glob('lib/x64_windows_msvc14/stat_mda/cplex*.lib'), *cplex_dlls]
    external_hashes = {str(p): digest(p) for p in external}
    frozen_names = [f'source/{p}' for p in source]
    for folder in (inputs, runtime, out/'dependencies'):
        frozen_names += [p.relative_to(out).as_posix() for p in folder.rglob('*') if p.is_file()]
    frozen_names += ['compile/CMakeCache.txt', 'build-commands.json', 'configure.log', 'build.log']
    compiler_files = list(compile_dir.glob('CMakeFiles/*/CMakeCXXCompiler.cmake'))
    frozen_names += [p.relative_to(out).as_posix() for p in compiler_files]
    manifest = dict(schema=SCHEMA, created=datetime.now().astimezone().isoformat(),
                    head=git('rev-parse', 'HEAD').strip(), config=config, host=host_info(),
                    cplexRoot=str(cplex), externalDependencies=external_hashes,
                    profile=dict(application='VRPTW', resource='SINGLE_RESOURCE', threads=1,
                                 labelsInitial=320000, hgs=False, l2b=True, knownUpperBound=False,
                                 includesLocalCplexMipFix=True),
                    executable='runtime/cvrp.exe', frozen=hashes(out, frozen_names),
                    tools={str(p): digest(p) for p in (Path(__file__).resolve(), CHECKER)},
                    protected=protected, cmake=subprocess.check_output(['cmake', '--version'], text=True).strip())
    dump(out/'manifest.json', manifest)
    atomic_text(out/'manifest.sha256', digest(out/'manifest.json') + '\n')
    return manifest


def verify_manifest(out, manifest):
    if digest(out/'manifest.json') != (out/'manifest.sha256').read_text().strip():
        raise ValueError('Manifest changed')
    if manifest['schema'] != SCHEMA:
        raise ValueError('Unsupported manifest schema')
    bad = changed(out, manifest['frozen'])
    for p, h in {**manifest['tools'], **manifest['externalDependencies']}.items():
        if not Path(p).is_file() or digest(p) != h:
            bad.append(p)
    if bad:
        raise ValueError('Frozen evidence changed: ' + '; '.join(bad[:10]))
    now = host_info()
    for key in ('platform', 'machine', 'cpu', 'logicalCpus', 'powerPlan', 'python'):
        if now[key] != manifest['host'][key]:
            raise ValueError('Host environment changed: ' + key + '; use a new batch')


def peak_memory(process):
    m = Memory()
    m.cb = ctypes.sizeof(m)
    if not ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(process._handle), ctypes.byref(m), m.cb):
        # A process can exit between poll() and the query.
        if process.poll() is not None:
            return None
        raise OSError('GetProcessMemoryInfo failed')
    return m.PeakWorkingSetSize / 1048576


def run_process(command, work, seconds, memory_mib, memory_reader=peak_memory):
    begin, peak, reason = time.perf_counter(), None, None
    cleanup_warnings = []
    with (work/'stdout.log').open('w', encoding='utf-8') as f, (work/'stderr.log').open('w', encoding='utf-8') as err:
        p = subprocess.Popen(command, cwd=work, stdout=f, stderr=err,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        try:
            dump(work/'process.json', dict(pid=p.pid, command=command, started=datetime.now().astimezone().isoformat()))
            while p.poll() is None:
                try:
                    sample = memory_reader(p)
                except OSError:
                    reason = 'MonitorError'
                    break
                if sample is not None:
                    peak = max(peak or 0., sample)
                if peak is not None and peak > memory_mib:
                    reason = 'ExternalMemoryLimit'
                    break
                if time.perf_counter() - begin >= seconds:
                    reason = 'ExternalTimeLimit'
                    break
                time.sleep(.02)
        except KeyboardInterrupt:
            reason = 'Interrupted'
        finally:
            cleanup_warnings = stop_process(p)
    # Direct-child recovery does not certify that a failed /T operation cleaned
    # every descendant. Preserve the warning and require review, not success.
    previous_reason = reason
    if cleanup_warnings:
        reason = 'CleanupError'
    result = dict(exit=p.returncode, stopReason=reason, wallSeconds=time.perf_counter()-begin, peakMiB=peak)
    if cleanup_warnings:
        result.update(cleanupWarnings=cleanup_warnings, requestedStopReason=previous_reason)
    return result


def save_records(out, rows):
    # Single atomic authoritative checkpoint; JSONL/CSV/MD are derived views.
    payload = json.dumps(rows, ensure_ascii=False, sort_keys=True, allow_nan=False)
    dump(out/'checkpoint.json', dict(rows=rows, sha256=hashlib.sha256(payload.encode()).hexdigest()))
    atomic_text(out/'results.jsonl', ''.join(json.dumps(r, ensure_ascii=False, allow_nan=False)+'\n' for r in rows))


def load_records(out, config):
    if not (out/'checkpoint.json').exists():
        if (out/'results.jsonl').exists():
            raise ValueError('Results exist without authoritative checkpoint')
        return []
    saved = read_json(out/'checkpoint.json')
    rows = saved['rows']
    payload = json.dumps(rows, ensure_ascii=False, sort_keys=True, allow_nan=False)
    if hashlib.sha256(payload.encode()).hexdigest() != saved['sha256']:
        raise ValueError('Checkpoint changed')
    done, attempts = set(), set()
    for row in rows:
        key = (row['case'], row['repeat'])
        if row['case'] not in config['cases'] or not 1 <= row['repeat'] <= config['repeats'] or row['attempt'] in attempts or key in done:
            raise ValueError('Duplicate/unexpected result')
        attempts.add(row['attempt'])
        if row['status'] != 'Interrupted':
            done.add(key)
        for path, h in row['evidence'].items():
            if not child_path(out, path).is_file() or digest(child_path(out, path)) != h:
                raise ValueError('Saved run evidence changed: ' + path)
    if any(r['review'] for r in rows):
        raise ValueError('Batch requires review; --resume cannot bypass a discrepancy')
    return rows


def summarize(rows, config):
    finished = [r for r in rows if r['status'] != 'Interrupted']
    cases = []
    for case in config['cases']:
        runs = [r for r in finished if r['case'] == case]
        complete = len(runs) == config['repeats'] and all(r['optimal'] for r in runs)
        cases.append(dict(case=case, family=re.match(r'[a-z]+[12]', case)[0],
                          attempts=len(runs), optimalRuns=sum(r['optimal'] for r in runs),
                          allRepeatsOptimal=complete,
                          medianWallSeconds=statistics.median(r['wallSeconds'] for r in runs) if complete else None,
                          runs=runs))
    expected = len(config['cases']) * config['repeats']
    return dict(expectedRuns=expected, recordedRuns=len(finished), pending=expected-len(finished),
                interruptedAttempts=len(rows)-len(finished), statuses=dict(Counter(r['status'] for r in finished)),
                optimalRuns=sum(r['optimal'] for r in finished), auditedWitnesses=sum(r['validated'] for r in finished),
                review=any(r['review'] for r in rows),
                complete=len(finished) == expected and not any(r['review'] for r in rows),
                allRepeatsOptimalCases=sum(c['allRepeatsOptimal'] for c in cases),
                families={family: dict(cases=sum(c['family'] == family for c in cases),
                          allRepeatsOptimal=sum(c['family'] == family and c['allRepeatsOptimal'] for c in cases))
                          for family in sorted({c['family'] for c in cases})}, cases=cases)


def save_summary(out, rows, manifest):
    config = manifest['config']
    summary = summarize(rows, config)
    integrity = read_json(out/'integrity.json') if (out/'integrity.json').is_file() else None
    summary['integrity'] = integrity
    if integrity and (integrity.get('changed') or integrity.get('frozenError')):
        summary.update(review=True, complete=False)
    dump(out/'summary.json', summary)
    keys = ['case', 'repeat', 'attempt', 'status', 'exit', 'optimal', 'validated', 'referenceMatch',
            'wallSeconds', 'programSeconds', 'ub', 'lb', 'gap', 'reference', 'nodes', 'peakMiB', 'review', 'errors']
    buf = io.StringIO(newline='')
    writer = csv.DictWriter(buf, fieldnames=keys, extrasaction='ignore')
    writer.writeheader()
    writer.writerows(rows)
    atomic_text(out/'results.csv', '\ufeff' + buf.getvalue())
    lines = ['# RouteOpt固定性能基线结果', '',
             f"状态：{'完整批次' if summary['complete'] else '未完成/待核查批次'}；创建：{manifest['created']}。", '',
             f"源码提交 `{manifest['head']}`；精确文件、程序、模型和依赖版本见 [manifest.json](manifest.json)。",
             f"CPLEX / Release / 单线程 / 不带-u；SINGLE_RESOURCE、原版ng/桶图/cuts/枚举/BKF/L2B，HGS关闭；初始标签池320000（可扩容）。",
             f"{len(config['cases'])}例 × {config['repeats']}轮；每次外部{config['seconds']:g}秒、{config['memoryMiB']:g}MiB保护。", '',
             f"已记录 {summary['recordedRuns']}/{summary['expectedRuns']}，待跑 {summary['pending']}；最优且路线通过 {summary['optimalRuns']} 次，核查通过见证 {summary['auditedWitnesses']} 份。",
             f"全部重复均完成 {summary['allRepeatsOptimalCases']}/{len(config['cases'])} 例；中断尝试 {summary['interruptedAttempts']}；待核查异常：{summary['review']}。", '',
             '墙钟是启动至退出/清理时间，不含构建、复制和路线核查。仅全部重复最优才给中位数；超时不是300秒求解成功。',
             '最优是程序声明加路线独立核查，不是第二套全局证明；参考值只作事后比较。缺失界/路线不补造，静态基线不代表动态多起点性能。', '',
             '| 类别 | 例数 | 全部重复最优 |', '| --- | ---: | ---: |']
    for family, values in summary['families'].items():
        lines.append(f"| {family.upper()} | {values['cases']} | {values['allRepeatsOptimal']} |")
    lines += ['', '| 实例 | 最优次数/轮数 | 墙钟中位秒 | 各轮状态与墙钟秒 |', '| --- | ---: | ---: | --- |']
    for c in summary['cases']:
        med = '-' if c['medianWallSeconds'] is None else f"{c['medianWallSeconds']:.3f}"
        details = '; '.join(f"{r['repeat']}: {r['status']} {r['wallSeconds']:.3f}" for r in c['runs']) or '待跑'
        lines.append(f"| {c['case']} | {c['optimalRuns']}/{config['repeats']} | {med} | {details} |")
    lines += ['', '每次的UB/LB、路线核查、参考一致性、节点和内存见 [results.csv](results.csv) / [results.jsonl](results.jsonl)；原始日志在 runs/。',
              '暂停或失败也保留日志。只有同一冻结证据和运行配置才可续跑；不得覆盖本基线或将旧批次混入新程序结果。']
    atomic_text(out/'summary.md', '\n'.join(lines)+'\n')


def configuration(args, saved=None):
    defaults = dict(cases=CASES, seconds=300., repeats=3, memoryMiB=6144.)
    values = dict(cases=(CASES if args.cases == 'all' else args.cases.lower().split(',')) if args.cases else None,
                  seconds=args.seconds, repeats=args.repeats, memoryMiB=args.memory_mib)
    config = {k: v if v is not None else (saved or defaults)[k] for k, v in values.items()}
    if (not config['cases'] or len(set(config['cases'])) != len(config['cases']) or
            not set(config['cases']) <= set(CASES) or not math.isfinite(config['seconds']) or
            not 0 < config['seconds'] <= 300 or config['repeats'] < 1 or
            not math.isfinite(config['memoryMiB']) or config['memoryMiB'] <= 0):
        raise ValueError('Invalid cases/budget; seconds must be in (0,300], repeats and memory positive')
    if saved is not None and config != saved:
        raise ValueError('Run configuration changed: use a new output directory')
    return config


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, help='New repository build/ subdirectory')
    parser.add_argument('--cases', help='all (default) or c101,rc201,...')
    parser.add_argument('--seconds', type=float, help='External wall limit per run, default 300')
    parser.add_argument('--repeats', type=int, help='Default 3; use 1 for initial screening')
    parser.add_argument('--memory-mib', type=float, help='Peak working-set protection, default 6144')
    parser.add_argument('--cplex-root', help='Installed CPLEX root; otherwise use local cache/environment hint')
    parser.add_argument('--resume', action='store_true', help='Use saved config/program, never rebuild; no need to repeat options')
    args = parser.parse_args(argv)
    if sys.flags.optimize:
        parser.error('Do not use python -O: the independent checker uses assertions')
    if os.name != 'nt':
        parser.error('This baseline build/runtime profile requires Windows; tool tests can run elsewhere')
    if git('branch', '--show-current').strip() != 'dvrp':
        raise ValueError('Run this project tool on branch dvrp')
    out = child_path(ROOT/'build', Path(args.output).resolve() if Path(args.output).is_absolute() else ROOT/args.output)
    if out.exists() != args.resume:
        raise ValueError('Use a NEW output directory, or --resume for an existing batch')
    if not args.resume:
        configuration(args)
        out.mkdir(parents=True)
    rows, manifest, protected, ready = [], None, None, False
    with run_lock(out):
        try:
            if args.resume:
                manifest = read_json(out/'manifest.json')
                # Do not trust manifest paths before its digest has been checked.
                verify_manifest(out, manifest)
                config = configuration(args, manifest['config'])
                if args.cplex_root and local_dependencies(args.cplex_root)[0] != Path(manifest['cplexRoot']):
                    raise ValueError('CPLEX installation changed')
                protected = manifest['protected']
                if changed(ROOT, protected):
                    raise ValueError('Protected original files changed since batch creation')
                rows = load_records(out, config)
            else:
                config = configuration(args)
                source, protected = inventory()
                dump(out/'protected-before.json', protected)
                manifest = freeze_build(out, config, args.cplex_root, source, protected)
                verify_manifest(out, manifest)
            ready = True
            save_summary(out, rows, manifest)
            done = {(r['case'], r['repeat']) for r in rows if r['status'] != 'Interrupted'}
            total = len(config['cases'])*config['repeats']
            print(f"Output: {out}\nPending: {total-len(done)}; worst-case solving {(total-len(done))*config['seconds']/3600:.2f} hours.", flush=True)
            print('Keep AC power and the same power plan; avoid concurrent compute. Ctrl+C is resumable.', flush=True)
            ref = references(out/'inputs/reference.csv')
            exe = child_path(out, manifest['executable'])
            for rep in range(1, config['repeats']+1):
                for case in config['cases']:
                    if (case, rep) in done:
                        continue
                    # Check the actual executable/resources immediately before each launch.
                    runtime_hashes = {p: h for p, h in manifest['frozen'].items() if p.startswith(('runtime/', 'inputs/'))}
                    if changed(out, runtime_hashes):
                        raise ValueError('Frozen runtime/input changed before launch')
                    case_dir = out/'runs'/f'{case}-r{rep}'
                    case_dir.mkdir(parents=True, exist_ok=True)
                    attempt = 1
                    while (case_dir/f'a{attempt:03d}').exists():
                        attempt += 1
                    work = case_dir/f'a{attempt:03d}'
                    work.mkdir()
                    shutil.copytree(out/'runtime/model', work/'model')
                    inp = out/'inputs'/f'{case}.txt'
                    command = [str(exe), str(inp)]
                    print(f'[{len(done)+1}/{total}] {case}, repeat {rep} ...', flush=True)
                    metrics = run_process(command, work, config['seconds'], config['memoryMiB'])
                    log = (work/'stdout.log').read_text(encoding='utf-8', errors='replace')
                    row = assess(log, metrics['exit'], metrics['stopReason'], load_input(inp), ref[case], case)
                    row.update(metrics, case=case, repeat=rep, attempt=work.relative_to(out).as_posix())
                    row['evidence'] = hashes(out, [(work/name).relative_to(out).as_posix()
                                                  for name in ('stdout.log', 'stderr.log', 'process.json')])
                    earlier = [r['ub'] for r in rows if r['case'] == case and r['optimal']]
                    if row['optimal'] and any(abs(row['ub']-v) > TOL for v in earlier):
                        row['review'] = True
                        row['errors'].append('Conflicting repeated optimum')
                    rows.append(row)
                    save_records(out, rows)
                    save_summary(out, rows, manifest)
                    print(f"  {row['status']} {row['wallSeconds']:.3f}s UB={row['ub']} LB={row['lb']} audit={row['validated']} referenceMatch={row['referenceMatch']}", flush=True)
                    if row['review']:
                        print('REVIEW: ' + '; '.join(row['errors']), flush=True)
                        return 2
                    if row['status'] == 'Interrupted':
                        print('Interrupted attempt retained. Use --resume to retry it.', flush=True)
                        return 130
                    done.add((case, rep))
            return 0
        except KeyboardInterrupt:
            print('Interrupted before/after a run; saved evidence retained. Incomplete builds require a new directory.', flush=True)
            return 130
        finally:
            if protected is not None:
                bad = changed(ROOT, protected)
                frozen_error = None
                if ready:
                    try:
                        verify_manifest(out, manifest)
                    except (OSError, ValueError, KeyError) as exc:
                        frozen_error = str(exc)
                dump(out/'integrity.json', dict(checked=len(protected), changed=bad, frozenError=frozen_error))
                if ready:
                    save_summary(out, rows, manifest)
                if bad or frozen_error:
                    raise ValueError('Original or frozen evidence changed; see integrity.json')
            if manifest is not None:
                print('Report: ' + str(out/'summary.md'), flush=True)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        print('ERROR: ' + str(exc), file=sys.stderr)
        sys.exit(2)
