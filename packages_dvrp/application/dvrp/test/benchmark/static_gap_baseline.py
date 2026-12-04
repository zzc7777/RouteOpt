"""Verify and copy the adopted RouteOpt CPLEX controls; never build in packages/.

The adopted paper-speed table used Gurobi and a supplied upper bound.  These are
the separately frozen CPLEX/no-upper-bound controls from 2026-11-29, matched to
the same repaired source tag, not that table's timings or execution profile.
"""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess


TAG = 'routeopt-baseline-20261129'
MACRO = 'packages/application/cvrp/src/main/include/cvrp_macro.hpp'
PROFILES = {
    'type1': dict(stabilization=True, gamma=.1, initialLabels=640000,
                  solver='CPLEX', threads=1, diagnostics=False,
                  resourceMode='CAP_MAIN_RESOURCE', nodeMemoryRouteLength=8),
    'type2': dict(stabilization=True, gamma=.1, initialLabels=640000,
                  solver='CPLEX', threads=1, diagnostics=False,
                  resourceMode='SINGLE_RESOURCE', nodeMemoryRouteLength=30),
}

GUROBI_CONTROLS = {
    'type1': ('label640-capmain-gurobi',
              'a6c38ac02488c71d7b35f51c90f38f2b87f4fe66850ca046d9eaf9d14365f61e'),
    'type2': ('label640-single-gurobi',
              '13a8fd72781b5a8fcda2e3e37f84dc09de0af48a0df2de1c39f9d1260b50c15b'),
}
GUROBI_FINDER = 'packages/external/cmake_modules/FindGUROBI.cmake'


def _digest(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1048576), b''):
            h.update(block)
    return h.hexdigest()


def _json(path):
    return json.loads(Path(path).read_text(encoding='utf-8'))


def _child(base, relative):
    relative = Path(relative)
    base = Path(base).resolve()
    child = (base / relative).resolve()
    if relative.is_absolute() or child == base or base not in child.parents:
        raise ValueError('Unsafe evidence path: ' + str(relative))
    return child


def _require_hash(path, expected):
    if not Path(path).is_file() or _digest(path) != expected:
        raise ValueError('Missing or changed RouteOpt baseline evidence: ' + str(path))


def _git(root, *args, input=None):
    return subprocess.run(['git', '-c', f'safe.directory={Path(root).as_posix()}', *args],
                          cwd=root, input=input, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=True).stdout


def _normal_text(data):
    return data.decode('utf-8-sig').replace('\r\n', '\n')


def _tag_texts(root, commit):
    """Read source blobs in one git call, without checking out or writing files."""
    entries = []
    for entry in _git(root, 'ls-tree', '-r', '-z', commit, '--', 'packages').split(b'\0'):
        if not entry:
            continue
        metadata, name = entry.split(b'\t', 1)
        name = name.decode('utf-8')
        # The frozen application predates the checked-in regression tests for
        # its fixes. Tests are not linked into the cvrp executable.
        if 'test' in Path(name).parts or 'tests' in Path(name).parts:
            continue
        if Path(name).suffix in ('.cpp', '.hpp', '.h', '.cmake') or name.endswith('/CMakeLists.txt'):
            entries.append((name, metadata.split()[2].decode('ascii')))
    data = _git(root, 'cat-file', '--batch',
                input=('\n'.join(oid for _, oid in entries) + '\n').encode('ascii'))
    result, pos = {}, 0
    for name, expected_oid in entries:
        end = data.index(b'\n', pos)
        oid, kind, size = data[pos:end].split()
        if oid.decode('ascii') != expected_oid or kind != b'blob':
            raise ValueError('Unexpected Git object while checking baseline: ' + name)
        size = int(size)
        result[name] = _normal_text(data[end + 1:end + 1 + size])
        pos = end + 2 + size
    return result


def _expected_source(name, text, family):
    if name != MACRO or family != 'type1':
        return text
    replacements = {
        'constexpr VRPTW_TYPE vrptw_type{VRPTW_TYPE::SINGLE_RESOURCE};':
            'constexpr VRPTW_TYPE vrptw_type{VRPTW_TYPE::CAP_MAIN_RESOURCE};',
        'constexpr int NODE_MEMORY_ROUTE_LENGTH{30};':
            'constexpr int NODE_MEMORY_ROUTE_LENGTH{8};',
    }
    for old, new in replacements.items():
        if text.count(old) != 1:
            raise ValueError('Baseline family configuration changed: ' + old)
        text = text.replace(old, new)
    return text


def verify_and_copy_routeopt(root, out, baseline_dir):
    """Return provenance, profiles and hashes after checking both frozen controls.

    Output paths in the return value are relative to ``out``.  The original
    archived build directories are needed only at preparation time.  Resume
    should validate the returned ``frozen`` hashes and use the copied runtimes.
    Existing destination files must either match or cause a failure; an
    interrupted preparation can safely call this function again.
    """
    root, out, baseline_dir = map(lambda p: Path(p).resolve(), (root, out, baseline_dir))
    manifest_path = baseline_dir / 'manifest.json'
    sidecar = baseline_dir / 'manifest.sha256'
    if not sidecar.is_file():
        raise ValueError('Frozen RouteOpt controls not found: ' + str(baseline_dir))
    _require_hash(manifest_path, sidecar.read_text(encoding='utf-8').strip())
    manifest = _json(manifest_path)
    commit = _git(root, 'rev-parse', TAG + '^{commit}').decode('ascii').strip()
    if manifest['head'] != commit:
        raise ValueError('Archived controls do not match the adopted RouteOpt tag')
    adopted_path = baseline_dir / 'adopted-baseline.json'
    adopted = _json(adopted_path)
    if adopted.get('baselineTag') != TAG:
        raise ValueError('Unexpected adopted RouteOpt baseline')
    tag_record = _git(root, 'show', commit + ':reference/benchmark-reference/' + TAG + '.json')
    if adopted != json.loads(tag_record.decode('utf-8')):
        raise ValueError('Adopted baseline record differs from Git tag')
    texts = _tag_texts(root, commit)
    sources, copies, engines = [], [], {}
    copies.append((manifest_path, 'baseline-evidence/controls-manifest.json', _digest(manifest_path)))
    copies.append((adopted_path, 'baseline-evidence/adopted-baseline.json', _digest(adopted_path)))
    for family, expected_profile in PROFILES.items():
        origin = manifest['originals'][family]
        build_path = baseline_dir / (family + '-build-manifest.json')
        _require_hash(build_path, origin['manifestHash'])
        build = _json(build_path)
        if build['profile'] != expected_profile or origin['profile'] != expected_profile:
            raise ValueError('Unexpected RouteOpt profile: ' + family)
        build_dir = Path(origin['build'])
        _require_hash(build_dir / 'manifest.json', origin['manifestHash'])
        for relative, digest in build['frozen'].items():
            _require_hash(_child(build_dir, relative), digest)
        checked = 0
        for name, tag_text in texts.items():
            relative = 'source/' + name
            if relative not in build['frozen']:
                raise ValueError('Baseline source file missing from build manifest: ' + name)
            actual = _normal_text(_child(build_dir, relative).read_bytes())
            if actual != _expected_source(name, tag_text, family):
                raise ValueError('Baseline source differs from adopted tag: ' + name)
            checked += 1
        commands = _json(build_dir / 'build-commands.json')
        if not all(flag in commands[0] for flag in
                   ('-DROUTEOPT_SOLVER=CPLEX', '-DLABEL_ASSIGN_OVERRIDE=640000',
                    '-DCMAKE_BUILD_TYPE=Release', '-DENABLE_VALGRIND_MEM_CHECK=OFF')):
            raise ValueError('Unexpected archived RouteOpt build flags')
        prefix = 'routeopt-' + family + '/'
        runtime = {name[len(prefix):]: digest for name, digest in manifest['frozen'].items()
                   if name.startswith(prefix)}
        expected_runtime = {name[len('runtime/'):]: digest for name, digest in build['frozen'].items()
                            if name.startswith('runtime/')}
        if runtime != expected_runtime or 'cvrp.exe' not in runtime:
            raise ValueError('RouteOpt runtime evidence chain does not match: ' + family)
        for name, digest in runtime.items():
            source = _child(baseline_dir, prefix + name)
            _require_hash(source, digest)
            copies.append((source, prefix + name, digest))
        copies.append((build_path, 'baseline-evidence/' + family + '-build-manifest.json',
                       origin['manifestHash']))
        engines[family] = dict(executable=prefix + 'cvrp.exe', runtime=prefix.rstrip('/'),
                               profile=expected_profile, checkedSourceFiles=checked,
                               buildManifestHash=origin['manifestHash'])
        sources.append(str(build_dir))
    # Validate every source before writing any runtime, including retry safety.
    for source, relative, digest in copies:
        target = _child(out, relative)
        if target.exists():
            _require_hash(target, digest)
    frozen = {}
    for source, relative, digest in copies:
        target = _child(out, relative)
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            shutil.copy2(source, target)
        _require_hash(target, digest)
        frozen[relative] = digest
    return dict(tag=TAG, tagCommit=commit, originBatch=str(baseline_dir),
                verifiedBuildDirectories=sources, engines=engines, frozen=frozen,
                note='CPLEX/no-u controls at adopted source tag; not the Gurobi/UB paper-speed table')


def _expected_gurobi_source(name, text, family, build_dir):
    text = _expected_source(name, text, family)
    if name == GUROBI_FINDER:
        old = 'set(GUROBI_ROOT "/Library/gurobi1300/macos_universal2")'
        if text.count(old) != 1:
            raise ValueError('Adopted Gurobi finder changed; re-review required')
        root = (Path(build_dir) / 'dependencies/gurobi').as_posix()
        text = text.replace(old, 'set(GUROBI_ROOT "' + root + '")')
    return text


def verify_and_copy_gurobi(root, out, baseline_dir=None):
    """Verify/copy the fixed Gurobi/upper-bound controls, without running them.

    The archived build ``head`` predates repaired source being committed. Thus
    the source is compared to the adopted tag, not trusted from that old head.
    Only type-1 resource/memory constants and the isolated FindGUROBI root path
    may differ. No arbitrary sourceDelta whitelist or license copying is used.
    Same engines/frozen return contract as verify_and_copy_routeopt; the caller
    owns the scalar cutoff and must not report it as a witnessed incumbent.
    """
    root, out = Path(root).resolve(), Path(out).resolve()
    baseline_dir = (Path(baseline_dir).resolve() if baseline_dir is not None else
                    root / 'build/routeopt-paper-20261128')
    commit = _git(root, 'rev-parse', TAG + '^{commit}').decode('ascii').strip()
    record_name = 'reference/benchmark-reference/' + TAG + '.json'
    adopted_path = root / record_name
    adopted = json.loads(_git(root, 'show', commit + ':' + record_name).decode('utf-8'))
    if _json(adopted_path) != adopted or adopted.get('baselineTag') != TAG:
        raise ValueError('Adopted Gurobi baseline record differs from Git tag')
    texts = _tag_texts(root, commit)
    copies = [(adopted_path, 'baseline-evidence/gurobi-adopted-baseline.json',
               _digest(adopted_path))]
    engines, sources = {}, []
    for family, (directory, manifest_hash) in GUROBI_CONTROLS.items():
        build_dir = _child(baseline_dir, directory)
        manifest_path = build_dir / 'manifest.json'
        sidecar = build_dir / 'manifest.sha256'
        _require_hash(manifest_path, manifest_hash)
        if sidecar.read_text(encoding='utf-8').strip() != manifest_hash:
            raise ValueError('Gurobi manifest sidecar does not match: ' + family)
        build = _json(manifest_path)
        expected_profile = dict(PROFILES[family], solver='GUROBI', solverVersion='13.0.0')
        if build['profile'] != expected_profile:
            raise ValueError('Unexpected Gurobi baseline profile: ' + family)
        _require_hash(Path(build['base']) / 'manifest.json', build['baseManifest'])
        for relative, digest in build['frozen'].items():
            _require_hash(_child(build_dir, relative), digest)
        for name, tag_text in texts.items():
            relative = 'source/' + name
            if relative not in build['frozen']:
                raise ValueError('Gurobi baseline source missing: ' + name)
            actual = _normal_text(_child(build_dir, relative).read_bytes())
            if actual != _expected_gurobi_source(name, tag_text, family, build_dir):
                raise ValueError('Gurobi baseline source differs from adopted tag: ' + name)
        commands = _json(build_dir / 'build-commands.json')
        expected_flags = ('-DROUTEOPT_SOLVER=GUROBI', '-DLABEL_ASSIGN_OVERRIDE=640000',
                          '-DCMAKE_BUILD_TYPE=Release', '-DENABLE_VALGRIND_MEM_CHECK=OFF')
        if not all(flag in commands[0] for flag in expected_flags):
            raise ValueError('Unexpected Gurobi baseline build flags: ' + family)
        if (Path(commands[0][commands[0].index('-S') + 1]).resolve() !=
                build_dir / 'source/packages/application/cvrp'):
            raise ValueError('Gurobi build command uses a different source directory')
        prefix = 'routeopt-gurobi-' + family + '/'
        runtime = {name[len('runtime/'):]: digest for name, digest in build['frozen'].items()
                   if name.startswith('runtime/')}
        if 'cvrp.exe' not in runtime or 'gurobi130.dll' not in runtime:
            raise ValueError('Gurobi runtime executable or library missing: ' + family)
        for name, digest in runtime.items():
            if Path(name).suffix.lower() == '.lic':
                raise ValueError('A license must not be part of the frozen runtime')
            copies.append((_child(build_dir, 'runtime/' + name), prefix + name, digest))
        for source_name in ('manifest.json', 'manifest.sha256', 'build-commands.json'):
            source = build_dir / source_name
            copies.append((source, 'baseline-evidence/gurobi-' + family + '-' + source_name,
                           _digest(source)))
        sources.append(str(build_dir))
        engines[family] = dict(executable=prefix + 'cvrp.exe', runtime=prefix.rstrip('/'),
                               profile=expected_profile, checkedSourceFiles=len(texts),
                               checkedFrozenFiles=len(build['frozen']),
                               buildManifestHash=manifest_hash,
                               executableSha256=runtime['cvrp.exe'],
                               historicalHead=build['head'],
                               baseManifestHash=build['baseManifest'])
    # Verify both complete source trees before copying any runtime.
    for source, relative, digest in copies:
        target = _child(out, relative)
        if target.exists():
            _require_hash(target, digest)
    frozen = {}
    for source, relative, digest in copies:
        target = _child(out, relative)
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            shutil.copy2(source, target)
        _require_hash(target, digest)
        frozen[relative] = digest
    return dict(tag=TAG, tagCommit=commit, originBatch=str(baseline_dir),
                verifiedBuildDirectories=sources, engines=engines, frozen=frozen,
                permittedSourceDifferences=[MACRO + ': type1 resource/memory only',
                                            GUROBI_FINDER + ': isolated root path only'],
                initialUpperBound='reference optimum + 0.1; scalar only, no route seed',
                note='Adopted Gurobi controls; remeasure paired runs, do not treat historical single timings as medians')
