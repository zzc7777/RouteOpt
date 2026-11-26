"""Freeze the dirty source and verified binaries before the next Rank-1 change.

Test harness only. The snapshot is NOT attributed to Git HEAD alone.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_lm_optimization_experiment import protected


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--freeze', required=True, help='new directory under build/')
    parser.add_argument('--baseline-label', default='step1-completed', help='explicit label for the dirty source snapshot')
    parser.add_argument('--add-verified-performance-binary', help='completed experiment metadata with binaryHashes.new')
    parser.add_argument('--check-protected', action='store_true', help='compare protected source/input hashes with the frozen manifest')
    args = parser.parse_args()
    root = Path.cwd().resolve()
    out = (root / args.freeze).resolve()
    if not out.is_relative_to(root / 'build'):
        parser.error('freeze must be under build/')
    if args.check_protected:
        before = json.loads((out / 'protected-before.json').read_text(encoding='utf-8'))
        after = protected(root)
        changed = [name for name in before.keys() | after.keys() if before.get(name) != after.get(name)]
        report = dict(files=len(before), changed=changed)
        (out.parent / 'protected-check.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
        print(report)
        if changed:
            raise RuntimeError('protected source/input changed')
        return
    if args.add_verified_performance_binary:
        evidence = json.loads((root / args.add_verified_performance_binary).read_text(encoding='utf-8'))
        source = root / evidence['arguments']['new']
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        if digest != evidence['binaryHashes']['new']:
            parser.error('binary is no longer the verified baseline program')
        target = out / 'bin' / source.name
        if target.exists():
            parser.error('performance snapshot already exists')
        shutil.copy2(source, target)
        manifest = out / 'source-hashes.json'
        hashes = json.loads(manifest.read_text(encoding='utf-8'))
        hashes['bin/' + source.name] = digest
        manifest.write_text(json.dumps(hashes, indent=2), encoding='utf-8')
        (out / 'performance-binary-evidence.json').write_text(json.dumps(dict(
            metadata=args.add_verified_performance_binary, sha256=digest)), encoding='utf-8')
        print('Added independently hash-matched baseline performance executable:', digest)
        return
    if out.exists():
        parser.error('freeze requires a NEW directory under build/')
    out.mkdir(parents=True)
    git = ['git', '-c', f'safe.directory={root.as_posix()}']
    hashes = {}
    for f in (root / 'packages_dvrp').rglob('*'):
        if not f.is_file() or '__pycache__' in f.parts:
            continue
        rel = f.relative_to(root)
        target = out / 'source' / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(f, target)
        hashes[rel.as_posix()] = hashlib.sha256(f.read_bytes()).hexdigest()
    binaries = root / 'build/cuts-c2-20261118/full/Release'
    for name in ('dvrp_cut_bp_test.exe', 'dvrp_cut_baseline_test.exe', 'dvrp_cut_cg_test.exe', 'dvrp_lm_src_test.exe'):
        target = out / 'bin' / name
        target.parent.mkdir(exist_ok=True)
        shutil.copy2(binaries / name, target)
        hashes['bin/' + name] = hashlib.sha256(target.read_bytes()).hexdigest()
    (out / 'source-hashes.json').write_text(json.dumps(hashes, indent=2), encoding='utf-8')
    (out / 'protected-before.json').write_text(json.dumps(protected(root), ensure_ascii=False, indent=2), encoding='utf-8')
    (out / 'metadata.json').write_text(json.dumps(dict(
        head=subprocess.check_output(git + ['rev-parse', 'HEAD'], text=True).strip(),
        dirtySnapshot=True, baseline=args.baseline_label, files=len(hashes)), indent=2), encoding='utf-8')
    (out / 'working-tree.patch').write_bytes(subprocess.check_output(git + ['diff', '--', 'packages_dvrp']))
    print(f'Frozen {args.baseline_label} baseline: {len(hashes)} source/binary files in {out}')


if __name__ == '__main__':
    main()
