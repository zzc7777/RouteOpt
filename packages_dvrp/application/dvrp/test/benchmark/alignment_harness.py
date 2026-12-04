"""Immutable alignment snapshots and serial, cumulative performance budget.

This is an execution ledger, not a claim of solver correctness. Independent
route/objective audits remain mandatory. Interrupted reservations are charged
conservatively until their process and evidence have been manually reviewed.
"""
import argparse
import ctypes
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import run_routeopt_baseline as base

ROOT = base.ROOT
TOTAL = 8 * 3600
DEVELOPMENT = 4 * 3600
PROTECTED = base.PROTECTED + ['reference/docs/研究']


def now():
    return datetime.now(timezone.utc).isoformat()


def inventory(*paths):
    names = base.git('ls-files', '-z', '--cached', '--others', '--exclude-standard',
                     '--', *paths).split('\0')
    return sorted({n for n in names if n and (ROOT / n).is_file()})


def freeze(output):
    output = Path(output).resolve()
    if output.exists() and any(output.iterdir()):
        raise ValueError('Freeze requires a new empty output directory')
    output.mkdir(parents=True, exist_ok=True)
    if base.git('branch', '--show-current').strip() != 'dvrp':
        raise ValueError('Alignment is only authorized on dvrp')
    names = inventory('packages_dvrp', 'reference/docs', 'AGENTS.md', 'CMakeLists.txt',
                      'LICENSE', 'LICENSE.md', 'README.md', '.gitignore')
    before = base.hashes(ROOT, names)
    protected = base.hashes(ROOT, inventory(*PROTECTED))
    source = output / 'source'
    for name in names:
        target = base.child_path(source, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, target)
    if base.changed(ROOT, before) or base.changed(source, before):
        raise ValueError('Source changed while freezing; snapshot is not ready')
    base.dump(output / 'freeze.json', dict(schema=1, created=now(), head=base.git('rev-parse', 'HEAD').strip(),
              branch='dvrp', sourceHashes=before, protectedHashes=protected,
              dirtyStatus=base.git('status', '--porcelain=v1', '-z'),
              note='Full current source/test/docs snapshot, including uncommitted files; not HEAD alone.'))
    base.dump(output / 'budget.json', dict(schema=1, totalSeconds=TOTAL,
              developmentSeconds=DEVELOPMENT, entries=[]))
    print(f'Frozen {len(before)} files; protected {len(protected)} files: {output}')


def verify(output, current_protected=True):
    manifest = base.read_json(Path(output) / 'freeze.json')
    changed = base.changed(Path(output) / 'source', manifest['sourceHashes'])
    if current_protected:
        changed += base.changed(ROOT, manifest['protectedHashes'])
        additions = set(inventory(*PROTECTED)) - set(manifest['protectedHashes'])
        changed += sorted(additions)
    if changed:
        raise ValueError('Frozen/protected files changed: ' + repr(changed[:10]))
    return manifest


def build_candidate(output, solver, solver_root):
    """Build only a frozen source copy; edits to the workspace cannot alter it."""
    output = Path(output).resolve()
    if output.exists() and any(output.iterdir()):
        raise ValueError('Candidate build requires a new empty directory')
    if solver not in ('CPLEX', 'GUROBI'):
        raise ValueError('Unknown solver backend')
    output.mkdir(parents=True, exist_ok=True)
    names = inventory('packages_dvrp')
    hashes = base.hashes(ROOT, names)
    source = output/'source'
    for name in names:
        target = base.child_path(source, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT/name, target)
    if base.changed(ROOT, hashes) or base.changed(source, hashes):
        raise ValueError('Source changed during candidate freeze')
    commands = [
        ['cmake', '-S', str(source/'packages_dvrp/application/dvrp'), '-B', str(output/'build'),
         '-A', 'x64', '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF',
         '-DDVRP_BUILD_SOLVER=ON', '-DROUTEOPT_SOLVER='+solver, '-D'+solver+'_ROOT='+str(solver_root)],
        ['cmake', '--build', str(output/'build'), '--config', 'Release', '--target', 'dvrp_solve', '--parallel', '4']]
    base.dump(output/'build-request.json', dict(created=now(), sourceHashes=hashes, commands=commands))
    for name, command in zip(('configure', 'build'), commands):
        print(name+': '+str(output/(name+'.log')), flush=True)
        with (output/(name+'.log')).open('w', encoding='utf-8') as log:
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            raise ValueError(name+' failed; inspect preserved log')
    if base.changed(source, hashes):
        raise ValueError('Candidate frozen source was modified during build')
    runtime = output/'runtime'; runtime.mkdir()
    binary = output/'build/Release/dvrp_solve.exe'
    for item in [binary, *binary.parent.glob('*.dll')]:
        shutil.copy2(item, runtime/item.name)
    record = dict(schema=1, completed=now(), solver=solver, buildRoot=str(output),
                  sourceHashes=hashes, commands=commands,
                  runtimeHashes={p.name: base.digest(p) for p in runtime.iterdir()},
                  logHashes={n:base.digest(output/n) for n in ('configure.log','build.log','build/CMakeCache.txt')})
    base.dump(runtime/'build-manifest.json', record)
    print('Candidate ready: '+str(runtime/'dvrp_solve.exe'), flush=True)


def verify_candidate(exe):
    exe = Path(exe).resolve()
    manifest = base.read_json(exe.parent/'build-manifest.json')
    root = Path(manifest['buildRoot'])
    changed = base.changed(root/'source', manifest['sourceHashes'])
    changed += base.changed(exe.parent, manifest['runtimeHashes'])
    changed += base.changed(root, manifest['logHashes'])
    if changed or exe.name not in manifest['runtimeHashes']:
        raise ValueError('Candidate build provenance mismatch: '+repr(changed[:10]))
    return manifest


def charge(entry):
    return entry.get('actualSeconds', entry['reservedSeconds'])


def check_budget(ledger, phase, seconds):
    if not math.isfinite(seconds) or seconds <= 0 or seconds > 300:
        raise ValueError('Per-run external time must be in (0,300] seconds')
    if any(e['state'] == 'running' for e in ledger['entries']):
        raise ValueError('Unresolved run reservation: inspect process and evidence before continuing')
    total = sum(charge(e) for e in ledger['entries'])
    development = sum(charge(e) for e in ledger['entries'] if e['phase'] == 'development')
    # Include polling/termination overhead. Failed and repeated attempts count.
    reserved = seconds + 2
    if total + reserved > ledger['totalSeconds']:
        raise ValueError('Total performance budget exhausted')
    if phase == 'development' and development + reserved > ledger['developmentSeconds']:
        raise ValueError('Development allowance exhausted; final reserve is protected')
    return reserved


def run(output, phase, name, command, seconds=300, memory_mib=6144, model_assets=None, check_integrity=True,
        cpu_affinity_mask=None):
    output = Path(output).resolve()
    if not name or any(c not in 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_' for c in name):
        raise ValueError('Run name must be a safe single identifier')
    if not command or not isinstance(command, list) or not all(isinstance(x, str) for x in command):
        raise ValueError('Command must be a nonempty JSON string array')
    executable = Path(command[0]).resolve()
    if not executable.is_file():
        raise ValueError('Use an existing absolute executable path')
    if not 0 < memory_mib <= 6144:
        raise ValueError('Memory budget must be in (0,6144] MiB')
    if phase not in ('development', 'final'):
        raise ValueError('Unknown budget phase')
    if cpu_affinity_mask is not None and (cpu_affinity_mask<=0 or cpu_affinity_mask&(cpu_affinity_mask-1)):
        raise ValueError('Use a single logical CPU affinity bit')
    # One repository-wide lock prevents simultaneous performance runs across batches.
    lock_root = ROOT / 'build' / 'alignment-performance-lock'
    lock_root.mkdir(parents=True, exist_ok=True)
    with base.run_lock(lock_root), base.run_lock(output):
        if check_integrity:verify(output)
        ledger_path = output / 'budget.json'
        ledger = base.read_json(ledger_path)
        reserved = check_budget(ledger, phase, seconds)
        work = output / 'runs' / name
        if work.exists():
            raise ValueError('Run directory already exists; retries require a new name')
        work.mkdir(parents=True)
        if model_assets is not None:
            shutil.copytree(model_assets, work/'model')
        entry = dict(name=name, phase=phase, command=command, executableHash=base.digest(executable),
                     started=now(), state='running', reservedSeconds=reserved, cpuAffinityMask=cpu_affinity_mask)
        ledger['entries'].append(entry)
        base.dump(ledger_path, ledger)
        pinned=False
        def monitor(process):
            nonlocal pinned
            if cpu_affinity_mask is not None and not pinned:
                if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(process._handle),
                                                                      ctypes.c_size_t(cpu_affinity_mask)):
                    raise OSError('SetProcessAffinityMask failed')
                pinned=True
            return base.peak_memory(process)
        result = base.run_process(command, work, seconds, memory_mib, memory_reader=monitor)
        result.update(cpuAffinityMask=cpu_affinity_mask, affinityApplied=pinned)
        entry.update(state='finished', actualSeconds=result['wallSeconds'], finished=now(), result=result)
        base.dump(work / 'execution.json', entry)
        base.dump(ledger_path, ledger)
        if check_integrity:verify(output)
        print(json.dumps(entry, ensure_ascii=True))
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    for action in ('freeze', 'verify', 'budget'):
        p = sub.add_parser(action)
        p.add_argument('--output', required=True)
    p = sub.add_parser('run')
    p.add_argument('--output', required=True)
    p.add_argument('--phase', choices=('development', 'final'), required=True)
    p.add_argument('--name', required=True)
    p.add_argument('--seconds', type=float, default=300)
    p.add_argument('--memory-mib', type=float, default=6144)
    p.add_argument('--command-json', required=True, help='JSON file containing exact argv array')
    p = sub.add_parser('build')
    p.add_argument('--output', required=True)
    p.add_argument('--solver', choices=('CPLEX','GUROBI'), required=True)
    p.add_argument('--solver-root', required=True)
    args = parser.parse_args()
    if args.action == 'build':
        build_candidate(args.output, args.solver, args.solver_root)
    elif args.action == 'freeze':
        freeze(args.output)
    elif args.action == 'verify':
        verify(Path(args.output))
        print('Frozen source and protected inputs unchanged')
    elif args.action == 'budget':
        ledger = base.read_json(Path(args.output) / 'budget.json')
        print(json.dumps(dict(totalChargedSeconds=sum(map(charge, ledger['entries'])),
                             developmentChargedSeconds=sum(charge(e) for e in ledger['entries']
                                                           if e['phase'] == 'development'),
                             attempts=len(ledger['entries'])), indent=2))
    else:
        run(args.output, args.phase, args.name, base.read_json(Path(args.command_json)),
            args.seconds, args.memory_mib)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit('ERROR: ' + str(exc))
