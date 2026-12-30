"""Read-only d vs hp18 parity check on shared training snapshots, no solver.

python -B test_restore18.py PROJECT/build/hp18 PROJECT/output/history-timing-review/early-d.zip
Optional --actual accepts a CSV with block + stages.csv fields or a folder
with <block>/<arm>/stages.csv. Use only the legacy18 controls with this check.
"""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from zipfile import ZipFile

from restore18 import METHODS, flags, render

EARLY_SHA = '3631706f65f7b473dbdf66b32bdeebabc178a22b9fcf2ea112e4f4bb1475eaae'
COUNTS = 'stage n ext fresh genH genD attempts valid addH addD active sensitive'.split()


def require(ok, label):
    if not ok:
        raise ValueError(label)


def snapshots(data):
    lines = data.decode('ascii').splitlines()
    i = 0
    while i < len(lines):
        fields = lines[i].split()
        n, m, p, k, b = map(int, fields[6:11])
        j = i + n + m + p + k + b + 3
        require(j <= len(lines) and len(fields) == 14, 'truncated snapshot')
        lines[i] = ' '.join(fields[:-1] + ['-1'])
        yield fields[0], ('\n'.join(lines[i:j]) + '\n').encode('ascii')
        i = j


def references(root, archive):
    require(hashlib.sha256(archive.read_bytes()).hexdigest() == EARLY_SHA, 'unexpected d archive')
    src = (root / 'adaptive11.hpp').read_text(encoding='utf-8')
    patched = render(src)
    require(render(patched) == patched, 'patch not idempotent')
    # build18.py only needs the kernel. pilot18.py reads the sibling hp17 inputs.
    inputs = root if (root / 'train.json').is_file() else root.parent / 'hp17'
    train = json.loads((inputs / 'train.json').read_bytes())['cases']
    expected, shared = {}, set()
    with ZipFile(archive) as z:
        for file in ['width.inc', 'weights.inc', 'candidates.hpp']:
            old = z.read('versions/d/' + file).splitlines()
            require(old == (root / 'x' / file).read_bytes().splitlines(), file)
        for batch, capture, size in [('D1', 'A0', 240), ('D2', 'A3', 167)]:
            cfg = json.loads(z.read(f'runs/{batch}/manifest.json'))['cfg']
            count = 0
            for case in cfg['cases']:
                snap = z.read(f'runs/{capture}/{case}/record_0/states.dat')
                for stage, data in snapshots(snap):
                    count += 1
                    block = case + '_' + stage
                    if block not in train:
                        continue
                    require(train[block]['group'] == 'train', block)
                    inp = (inputs / 'inputs' / block / 'input.dat').read_bytes()
                    require(data == inp and hashlib.sha256(inp).hexdigest() == train[block]['input'], block)
                    shared.add(block)
                for method in (set(METHODS.values()) | {'cold'}) & set(cfg['arms']):
                    file = f'runs/{batch}/{case}/{method}_0/stages.csv'
                    for row in csv.DictReader(z.read(file).decode('utf-8-sig').splitlines()):
                        block = case + '_' + row['stage']
                        if block in shared:
                            require(row['method'] == method and (block, method) not in expected, file)
                            expected[block, method] = row
            require(count == size, batch)
    require(len(shared) == 158, 'expected 158 overlapping hp17 training inputs')
    for block in shared:
        p, g, l = (expected[block, flags(a)['HP_METHOD']] for a in ('P', 'G', 'L'))
        require(all(p[k] == g[k] == l[k] for k in COUNTS[:-2]), block)
        require(all(p[k] == '0' and g[k] == l[k] for k in COUNTS[-2:]), block)
    print('Verified 158 identical masked inputs, d-era candidate source and DM1 weights.')
    print('Patched workspace' if src == patched else 'Unpatched workspace, dry check only')
    return expected


def observed(path):
    paths = sorted(path.glob('*/*/stages.csv')) if path.is_dir() else [path]
    skipped = set()
    for p in paths:
        with p.open(encoding='utf-8-sig', newline='') as f:
            for row in csv.DictReader(f):
                block = row.get('block') or p.parent.parent.name
                arm = row.get('arm') or (p.parent.name.removesuffix('-2') if path.is_dir() else None)
                if arm:
                    if arm not in {'A', 'P', 'P0', 'G', 'G0', 'L'}:
                        skipped.add(arm)
                        continue
                    require(flags(arm)['HP_METHOD'] == row['method'], (arm, row['method']))
                yield (block, row['method']), row
    if skipped:
        print('No corresponding d arm, excluded:', sorted(skipped))


def compare(ref, actual):
    n = 0
    changes = []
    for key, got in actual:
        require(key in ref, f'no d-era control for {key}')
        old = ref[key]
        for field in COUNTS + ['status', 'chosen']:
            require(got[field] == old[field], (key, field, old[field], got[field]))
        for field in ('lp0', 'lp_after', 'ub'):
            require(math.isclose(float(got[field]), float(old[field]), abs_tol=1e-5, rel_tol=0.0),
                    (key, field, old[field], got[field]))
        extra = [k for k in ('nodes', 'it', 'exact', 'touched', 'signature') if got[k] != old[k]]
        if extra:
            changes.append((key, extra))
        n += 1
    require(n > 0, 'no results found')
    print(f'{n} matching offer, graph-size, LP and objective checks. No claim of column identity.')
    print(f'Later workload or route differences: {len(changes)}', changes[:6])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--actual', type=Path)
    args = parser.parse_args()
    ref = references(args.root, args.archive)
    if args.actual:
        compare(ref, observed(args.actual))
