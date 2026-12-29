"""Verify that an optimization preserves every selected mixed cut in a paired replay."""
import argparse
import csv
from pathlib import Path

from run_trace import digest
from summarize_stages import verified


def cells(folders, quota):
    by_name = {f.name: f for f in folders}
    if len(by_name) != len(folders):
        raise ValueError('ambiguous directory names')
    data = {}
    for row, identity, config in verified(folders, verify=True):
        if row['arm'] != 'triples' or row['updates'] != quota:
            continue
        key = row['case'], row['stage']
        if key in data:
            raise ValueError(f'duplicate replay {key}')
        folder = by_name[row['run']]
        trace = folder/f'{key[0]}-{key[1]}-triples'/'selected.txt'
        data[key] = row, identity, config, digest(trace)
    if not data:
        raise ValueError('no matching triples arm')
    return data


def compare(before, after):
    if before.keys() != after.keys():
        raise ValueError('different stage inventory')
    for key in sorted(before):
        old, state, config, trace = before[key]
        new, new_state, new_config, new_trace = after[key]
        if (state, config) != (new_state, new_config) or trace != new_trace:
            raise ValueError(f'state, options or selection drift at {key}')
        allowed = {'run','log_sha256','root_memory_calls'}
        changed = [k for k in old.keys() | new.keys() if k not in allowed and old.get(k) != new.get(k)]
        if changed:
            raise ValueError(f'solver work drift at {key}: {sorted(changed)}')
        a = old['root_memory_calls']
        b = new['root_memory_calls']
        if b > a:
            raise ValueError(f'more root memory calls at {key}')
        yield dict(case=key[0],stage=key[1],updates=old['updates'],upper=old['upper'],
                   rounds=old['audit_rounds'],picks=old['audit_picks'],labels=old['labels'],
                   before=a,after=b,saved=a-b,selection_sha256=trace,
                   before_run=old['run'],after_run=new['run'])


def write(output, baseline, runs, quota):
    # The inventory takes only stage and directory names from the baseline CSV.
    # Both sides are verified against the raw logs and manifests, never pooled.
    with baseline.open(encoding='utf8', newline='') as src:
        pairs = [(r['case'],int(r['stage']),r['run']) for r in csv.DictReader(src)
                 if r['arm']=='triples' and int(r['updates'])==quota]
    names = sorted({r[2] for r in pairs})
    if any(Path(name).name != name or not name.startswith('paired-') for name in names):
        raise ValueError('expected a local paired directory name')
    old = cells([baseline.parent/name for name in names], quota)
    if sorted(pairs) != sorted((k[0],k[1],v[0]['run']) for k,v in old.items()):
        raise ValueError('reference CSV does not match the trace inventory')
    rows = list(compare(old, cells(runs, quota)))
    with output.open('x',encoding='utf8',newline='') as dest:
        writer = csv.DictWriter(dest,fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print('same selection logs',len(rows),
          {k:sum(r[k] for r in rows) for k in ('rounds','picks','labels','before','after','saved')},
          'fewer calls',sum(bool(r['saved']) for r in rows))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path)
    parser.add_argument('baseline',type=Path,help='Earlier paired summary from summarize_stages.py')
    parser.add_argument('runs',nargs='+',type=Path,help='Later directories from --record-selection')
    parser.add_argument('--updates',type=int,required=True)
    args = parser.parse_args()
    write(args.output,args.baseline,args.runs,args.updates)
