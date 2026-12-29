"""Audit complete paired dynamic-stage replays and write their work counters.
No timing comparisons: the executable may record individual cut selections.
"""
import argparse
from collections import Counter
import csv
import json
from math import isclose
from pathlib import Path

from compare_stages import verify_options, work
from run_trace import digest, fields


CHECKS = ('rounds','picks','column_checks','repeated_checks','negative_checks',
          'return_checks','new_triples','updates_to_old')
DENSE = ('all_triples', 'all_definitions', 'violated_triples', 'violated_definitions')


def verify_selections(path, starts, quota, selected, tolerance=None, collect=None):
    """Independent arithmetic on the nonzero signed support, including updates to active cuts."""
    from math import fsum
    from audit_snapshot import Row, Route

    counts = Counter(dict.fromkeys(CHECKS, 0))
    remaining = 0
    support, projections = [], set()
    size = None
    batch, picks = None, []

    def audit_round():
        if size is not None and tolerance is not None:
            from audit_triples import dense_triples
            counts.update(dict(zip(DENSE, dense_triples(size, starts, support, tolerance))))
        if batch is not None:
            collect.append((batch, tuple(support), tuple(picks)))
    for raw in path.read_text(encoding='utf8').splitlines():
        data = fields(raw)
        if raw.startswith('ROUND '):
            if remaining or int(data['quota'])!=quota or int(data['status'])!=0:
                raise ValueError('incomplete or mismatched selection round')
            remaining = int(data['selected'])
            if not 0 <= remaining <= quota:
                raise ValueError('selection quota exceeded')
            audit_round()
            size = int(data['n'])
            if collect is not None:
                batch = data
                picks.clear()
            support.clear()
            projections.clear()
            counts['rounds'] += 1
            continue
        if raw.startswith('COL '):
            route = Route(int(data['start']),tuple(json.loads(data['path'])),0)
            if not counts['rounds'] or route.start not in starts or not float(data['x']) or projections:
                raise ValueError('invalid signed support')
            support.append((route,float(data['x']),Counter(route.path)))
            continue
        if not raw.startswith('PICK ') or remaining<=0 or not support:
            raise ValueError('missing support or unexpected trace record')
        remaining -= 1
        c = tuple(json.loads(data['c']))
        d = tuple(sorted(int(k[1:]) for k in data if k.startswith('k')))
        q = int(data['q'])
        w = (tuple(json.loads(data['w'])) or (1,)*len(c))+tuple(int(data[f'k{k}']) for k in d)
        row = Row(c,d,q,w)
        memory = {int(k[1:]):set(json.loads(v)) for k,v in data.items() if k.startswith('m')}
        if not c or len(set(c))!=len(c) or not d or not set(d)<=starts-{0} or \
                len(w)!=len(c)+len(d) or not all(0 < v < q for v in w) or \
                row.rhs!=int(data['rhs']) or set(memory)!=starts or any(not set(c)<=m for m in memory.values()):
            raise ValueError('invalid mixed cut or start-specific memory')
        vehicle = dict(zip(d,w[len(c):]))
        direct = tuple((vehicle.get(r.start,0)+sum(v*a[i] for i,v in zip(c,w)))//q for r,x,a in support)
        limited = tuple(row.coefficients((r for r,x,a in support),memory))
        if direct!=limited:
            raise ValueError('limited memory changed a signed support coefficient')
        projection = (row.rhs,direct)
        if projection in projections:
            raise ValueError('duplicate compact projection')
        projections.add(projection)
        violation = fsum(h*x for h,(r,x,a) in zip(direct,support))-row.rhs
        if violation<=0 or not isclose(violation,float(data['v']),rel_tol=0.,abs_tol=1e-9):
            raise ValueError('incorrect selected violation')
        counts['picks'] += 1
        if batch is not None:
            picks.append((int(data['id']),row,memory))
        counts['column_checks'] += len(support)
        counts['negative_checks'] += sum(x<0 for r,x,a in support)
        counts['repeated_checks'] += sum(len(r.path)>len(a) for r,x,a in support)
        counts['return_checks'] += sum(not r.path for r,x,a in support)
        if int(data['id']):
            counts['updates_to_old'] += 1
        elif len(c)==3 and len(d)==1:
            # At fixed C, check every external vehicle and all four heavy rows.
            counts['new_triples'] += 1
            if q!=3 or sorted(w)!=[1,1,1,2]:
                raise ValueError('unrecognized 3+1 template')
            values = [(r.start,x,a,sum(a[i] for i in c)) for r,x,a in support]
            best = max(fsum(x*((t+(a[h] if h is not None else 0)+(start==k)*(1+(h is None)))//3)
                             for start,x,a,t in values)-1 for h in (None,*c) for k in starts-{0})
            if not isclose(best,violation,rel_tol=0.,abs_tol=1e-9):
                raise ValueError('suboptimal customer or vehicle weight assignment')
    if remaining or counts['picks']!=selected:
        raise ValueError('selection count differs from stage log')
    audit_round()
    return counts


def pair(records,contrast=None):
    """Do not average over missing cells or take a best-of-repeat."""
    groups = {}
    quotas = set()
    configs = {}
    for row, state, config in records:
        key = row['case'], row['stage']
        arm = row['arm'], row['updates']
        if row['arm'] != 'lm':
            quotas.add(row['updates'])
        if configs.setdefault(arm, config) != config:
            raise ValueError(f'configuration drift for {arm}')
        cells = groups.setdefault(key, {})
        if arm in cells:
            raise ValueError(f'duplicate cell for {key}, {arm}')
        if cells:
            ref, before = next(iter(cells.values()))
            if before != state or not isclose(row['upper'], ref['upper'], abs_tol=1e-6, rel_tol=0.):
                raise ValueError(f'different stage or objective for {key}')
        cells[arm] = row, state
    if not quotas:
        raise ValueError('no mixed replays')
    # Archived comparisons also contain a third arm. Require a complete
    # grid for every stage, even when only one stage carries a legacy tag.
    mixed = ('beam', 'triples') if any(a=='triples' for a, q in configs) else ('beam',)
    wanted = [('lm', 0)] + [(a, q) for a in mixed for q in sorted(quotas)]
    if contrast is not None:
        beam, triples = contrast
        wanted = [('lm',0),('beam',beam),('triples',triples)]
    rows = []
    for key, cells in groups.items():
        if set(cells) != set(wanted):
            raise ValueError(f'comparison mismatch for {key}: missing={set(wanted)-set(cells)}, '
                             f'unexpected={set(cells)-set(wanted)}')
        rows.extend(cells[k][0] for k in wanted)
    return rows


def pricing_groups(path,stage,stats):
    """Reconcile the complete calls by root work type with the node and stage counters."""
    levels = ('light','heavy','exact')
    groups, nodes = {}, {}
    with path.open(encoding='utf8') as src:
        for line in src:
            if not line.startswith(('ROOT_WORK ','BP_PROGRESS ')):
                continue
            row = fields(line)
            if row['stage']!=str(stage):
                continue
            root = line.startswith('ROOT_WORK ')
            target = groups if root else nodes
            key = row['work'] if root else int(row['node'])
            if key in target:
                raise ValueError('duplicate pricing work or node record')
            target[key] = tuple(int(row[level]) for level in levels)
    if 0 not in nodes or len(nodes)!=stats['nodes']:
        raise ValueError('missing node record')
    for i, level in enumerate(levels):
        if sum(v[i] for v in groups.values())!=nodes[0][i] or \
                sum(v[i] for v in nodes.values())!=stats[level+'_calls']:
            raise ValueError('inconsistent pricing call counters')
    known = ('initial','cut_rank1','ng_strengthen','retirement')
    counts = {'root_'+key+'_calls':sum(groups.get(key,())) for key in known}
    counts['root_other_calls'] = sum(sum(v) for k,v in groups.items() if k not in known)
    counts['nonroot_calls'] = sum(sum(v) for k,v in nodes.items() if k)
    return counts


def verified(runs,verify=False,coverage=False):
    signature = None
    for folder in runs:
        manifest = json.loads((folder/'manifest.json').read_bytes())
        current = tuple(manifest[k] for k in ('solver','source_hashes','history_plan'))
        if signature is not None and current != signature:
            raise ValueError('use one build and history plan for the whole comparison')
        signature = current
        if digest(folder.parent/'source_hashes.json') != manifest['source_hashes']:
            raise ValueError('source list mismatch')
        if not manifest['runs']:
            raise ValueError(f'empty replay in {folder}')
        for entry in manifest['runs']:
            tag = entry['tag']
            case, step, arm = tag.split('-')
            stage = int(step)
            if stage <= 0 or arm not in ('lm','beam','triples'):
                raise ValueError('unexpected case or arm: '+tag)
            path = folder/tag/'solve.log'
            if entry['code'] != 0 or digest(path) != entry['log']:
                raise ValueError('invalid or incomplete replay: '+tag)
            if 'selection' in entry and digest(path.with_name('selected.txt')) != entry['selection']:
                raise ValueError('selection trace changed: '+tag)
            state, result, stats = work(path,stage)
            stats.update(pricing_groups(path,stage,stats))
            if result['status'] != 'Optimal' or result['executed'] != 'true' or \
                    not any(s.startswith('START ') and fields(s).get('kind')=='external' for s in state):
                raise ValueError('expected a solved stage with an external start: '+tag)
            if fields(state[-1])['policy'] != ('lm' if arm=='lm' else 'mixed_only'):
                raise ValueError('incorrect cut policy: '+tag)
            cmd = entry['cmd']
            quota = 0 if arm=='lm' else int(cmd[cmd.index('--mixed-updates')+1])
            with path.open(encoding='utf8') as src:
                config, = (fields(line) for line in src if line.startswith('CONFIG '))
            verify_options(config,state,arm,quota)
            row = dict(case=case,stage=stage,arm=arm,updates=quota,upper=float(result['ub']),
                       **stats,run=folder.name,options_id=config['options_id'],log_sha256=entry['log'])
            identity = (state[:-1],entry['instance'],entry['history'],config['stage_seconds'])
            if verify or coverage:
                counts = dict.fromkeys(CHECKS,0)
                if arm!='lm':
                    if 'selection' not in entry:
                        raise ValueError('use --record-selection to check cut traces: '+tag)
                    starts = {int(fields(s)['key']) for s in state if s.startswith('START ')}
                    exhaustive = coverage and arm=='triples'
                    if exhaustive and int(config['lm_base_size']) < 4:
                        raise ValueError('three-customer search disabled: '+tag)
                    tolerance = float(config['lm_violation_tolerance']) if exhaustive else None
                    counts = verify_selections(path.with_name('selected.txt'), starts, quota,
                                               stats['mixed_selected'], tolerance)
                    if exhaustive and (counts['violated_triples'] != stats['mixed_31_violated'] or
                                       not counts['violated_triples'] <= stats['mixed_31_bases'] <= counts['all_triples']):
                        raise ValueError('three-customer coverage mismatch: '+tag)
                if coverage:
                    row.update({'audit_'+k:counts.get(k,0) for k in DENSE})
                row.update({'audit_'+k:counts[k] for k in CHECKS})
            yield row, identity, config


def write(output,runs,verify=False,contrast=None,coverage=False):
    rows = pair(verified(runs,verify,coverage),contrast)
    if coverage and not any(r['arm']=='triples' for r in rows):
        raise ValueError('coverage counts are available for archived triples logs only')
    with output.open('x',encoding='utf8',newline='') as dest:
        table = csv.DictWriter(dest,fieldnames=list(rows[0]))
        table.writeheader()
        table.writerows(rows)
    print('rows',len(rows),'stages',len({(r['case'],r['stage']) for r in rows}))
    if verify or coverage:
        print('checked', {k:sum(r['audit_'+k] for r in rows) for k in CHECKS})
    if coverage:
        print('triples-only counts', {k:sum(r['audit_'+k] for r in rows) for k in DENSE})
    for arm, quota in sorted({(r['arm'],r['updates']) for r in rows}):
        group = [r for r in rows if (r['arm'],r['updates'])==(arm,quota)]
        totals = {k:sum(r[k] for r in group)
                  for k in ('nodes','cg_iterations','calls','labels','dominance_checks','root_memory_calls')}
        print(arm,quota,totals)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path,help='New CSV path')
    parser.add_argument('runs',nargs='+',type=Path,help='Paired directories from compare_stages.py')
    parser.add_argument('--verify-selections',action='store_true',
                        help='Check all selected rows from a --record-selection replay')
    parser.add_argument('--verify-coverage',action='store_true',
                        help='Also enumerate all 3+1 assignments for archived triples runs and verify per-stage counts '
                             '(implies --verify-selections, needs NumPy)')
    parser.add_argument('--contrast',nargs=2,type=int,metavar=('BEAM','TRIPLES'),
                        help='Archived comparisons only: require the ordinary control and both update limits')
    args = parser.parse_args()
    if args.contrast and min(args.contrast)<1:
        parser.error('positive update limits required')
    write(args.output,args.runs,args.verify_selections,args.contrast,args.verify_coverage)
