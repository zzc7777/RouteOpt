"""Replay one immutable LP against old/new kernels; audit and preserve all logs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--old', required=True)
    p.add_argument('--new', required=True)
    p.add_argument('--snapshot', required=True)
    p.add_argument('--output', required=True)
    p.add_argument('--customers', type=int, default=100)
    p.add_argument('--repeats', type=int, default=3)
    p.add_argument('--rank1', action='store_true', help='step-1 / small / high / memory ablation; audit every candidate, not equality across different families')
    p.add_argument('--coordination', action='store_true', help='step-2/current small and high profiles; selection may differ for high-order cuts')
    args = p.parse_args()
    if args.rank1 and args.coordination:
        p.error('choose one comparison profile')
    root = Path.cwd().resolve()
    out = (root / args.output).resolve()
    if not out.is_relative_to(root / 'build') or out.exists():
        p.error('use a new directory under build/')
    if args.repeats < 1 or args.customers < 1:
        p.error('positive repeats/customers required')
    binaries = dict(old=Path(args.old).resolve(), new=Path(args.new).resolve())
    snapshot = Path(args.snapshot).resolve()
    out.mkdir(parents=True)
    digest = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    (out / 'metadata.json').write_text(json.dumps(dict(arguments=vars(args), frozenBaseline='step2-dirty' if args.coordination else 'step1-dirty' if args.rank1 else 'b9a032e',
        snapshotHash=digest(snapshot), binaryHashes={k: digest(v) for k, v in binaries.items()}), indent=2))
    rows = []
    profiles = ('old-small', 'new-small', 'old-high', 'new-high') if args.coordination else ('old', 'small', 'high', 'memory') if args.rank1 else ('old', 'new')
    for budget in (0, 20000, 50000, 786935, 2000000, 20000000):
        for repeat in range(args.repeats):
            for version in (profiles if repeat % 2 == 0 else profiles[::-1]):
                command = [str(binaries['old' if version == 'old' or version.startswith('old-') else 'new']), str(snapshot), str(args.customers), str(budget)]
                if args.coordination:
                    command += ['5', 'on'] if version.endswith('high') else ['3', 'off']
                if args.rank1 and version in ('high', 'memory'):
                    command += ['5', 'on' if version == 'memory' else 'off']
                r = subprocess.run(command, capture_output=True, text=True, timeout=65)
                key = f'{version}-{budget}-{repeat+1}'
                (out / f'{key}.log').write_text(r.stdout, encoding='utf-8')
                (out / f'{key}.err').write_text(r.stderr, encoding='utf-8')
                if r.returncode:
                    raise RuntimeError((command, r.returncode, r.stderr))
                first = next(x for x in r.stdout.splitlines() if x.startswith('REPLAY '))
                fields = dict(re.findall(r'(\w+)=([^ ]+)', first))
                row = dict(version=version, budget=budget, repeat=repeat+1, command=command,
                           fields=fields, candidates=[x for x in r.stdout.splitlines() if x.startswith('CANDIDATE ')])
                if int(fields['work']) > budget or 'verified=1' not in r.stdout:
                    raise RuntimeError(('audit or budget failure', row))
                rows.append(row)
                with (out / 'results.jsonl').open('a', encoding='utf-8') as stream:
                    stream.write(json.dumps(row) + '\n')
                print(key, first, flush=True)
    complete = [r for r in rows if r['budget'] == 20000000 and
                (r['version'].endswith('small') if args.coordination else not args.rank1 or r['version'] in ('old', 'small'))]
    if not all(r['fields']['status'] == '0' for r in complete):
        raise RuntimeError('unlimited comparison did not complete')
    expected = complete[0]['candidates']
    if not all(r['candidates'] == expected for r in complete):
        raise RuntimeError('unlimited old/new candidate order, memory or violation differs')
    (out / 'audit.json').write_text(json.dumps(dict(passed=True, runs=len(rows),
        completeCandidates=len(expected), exactEqualityScope='same 1/3SRC and conservative memory', weightedAudited=args.rank1 or args.coordination), indent=2))


if __name__ == '__main__':
    main()
