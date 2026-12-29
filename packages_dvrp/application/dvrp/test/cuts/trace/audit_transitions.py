"""Re-evaluate next-batch rows on the preceding signed LP. No solver calls."""
import argparse
from collections import Counter
import csv
from itertools import combinations
from math import fsum
from pathlib import Path
import subprocess

import numpy as np

from audit_extensions import Extensions
from audit_library import plans
from audit_snapshot import require
from audit_residues import BatchComparison
from run_trace import fields
from summarize_stages import pair, verified, verify_selections


def score(row, support):
    """The full row is the target at either point; do not transfer the later memory."""
    vehicle = dict(zip(row.d, row.w[len(row.c):]))
    counts = tuple((vehicle.get(r.start,0)+sum(w*a[i] for i,w in zip(row.c,row.w))) // row.q
                   for r,x,a in support)
    return fsum(h*x for h,(r,x,a) in zip(counts,support))-row.rhs, (row.rhs,counts)


def best_projection(row, support, starts, wanted, value, extensions=None):
    """Fix the customer set, composition and multiplier multiset, vary all assignments."""
    n, m = len(row.c), len(row.d)
    x = np.asarray([w for r,w,a in support])
    customers = np.asarray([[a[i] for r,w,a in support] for i in row.c],dtype=np.int64)
    vehicles = np.asarray([[int(r.start==k) for r,w,a in support] for k in starts],dtype=np.int64)
    chosen = vehicles[np.asarray(list(combinations(range(len(starts)),m)))]
    weights = np.asarray([w for q,w in plans(n,m) if q==row.q and sorted(w)==sorted(row.w)],dtype=np.int64)
    numerator = (weights[:,:n] @ customers)[:,None,:]+np.einsum('ij,kjr->ikr',weights[:,n:],chosen)
    coeff = (numerator//row.q).reshape(-1,len(support))
    gaps = coeff @ x - row.rhs - value
    same = (coeff==np.asarray(wanted[1])).all(axis=1)
    require(same.any() and np.max(np.abs(gaps[same]))<1e-10, 'missing assignment')
    if extensions is not None:
        # Fix an admissible triple and let the fourth slot vary. All
        # permutations of the SAME multiset are needed after this reordering.
        triple = next((t for t in combinations(row.c,3) if extensions.screened(t)),row.c[:3])
        other = next((i for i in row.c if i not in triple),None)
        best = None
        for w in weights.tolist():
            two, one = extensions.joint_maxima(triple,row.q,w)
            candidate = two[0] if other is None else one[other][0]
            best = candidate if best is None else max(best,candidate)
        require(abs(best/extensions.unit-value-float(gaps.max()))<1e-9, 'conditional maximum differs')
    if np.any(gaps>1e-9):
        return 'lower'
    return 'tied' if np.any((gaps>=-1e-9) & ~same) else 'unique'


def beam_layers(exe, rounds, starts, config):
    """Call the isolated C++ probe on all snapshots for one stage."""
    lines = [str(len(rounds))]
    for info, support, _ in rounds:
        lines.append(f"{info['n']} {len(starts)} {len(support)} {config['mixed_pairs']} {config['mixed_width']}")
        lines.append(' '.join(map(str,starts)))
        for r,x,a in support:
            lines.append(' '.join(map(str,(r.start,repr(x),len(r.path),*r.path))))
    output = subprocess.run([str(exe)],text=True,input='\n'.join(lines)+'\n',stdout=subprocess.PIPE,
                            check=True,timeout=60).stdout
    result = []
    layers = {k:set() for k in 'SITF'}
    for line in output.splitlines():
        if line=='END':
            result.append(layers)
            layers = {k:set() for k in 'SITF'}
        else:
            k,*ids = line.split()
            layers[k].add(tuple(map(int,ids)))
    require(len(result)==len(rounds) and not any(layers.values()),'incomplete beam inspection')
    return result


def reach(c, layers):
    """The first obstruction on the way to a five-row customer set."""
    require(len(c) in (3,4),'expected a 3+2 or 4+1 base')
    if not layers['S'].intersection(combinations(c,2)):
        return 'seed'
    if len(c)==4 and not layers['I'].intersection(combinations(c,3)):
        return 'middle'
    return 'visited' if c in layers['T' if len(c)==3 else 'F'] else 'final'


def transition(before, after, layers, starts, tolerance, quota):
    info, support, current = before
    ext = None
    _, following, later = after
    comparison = BatchComparison(current, support, following, tolerance)
    taken = {score(c,support)[1] for _,c,_ in current}
    require(len(taken)==len(current), 'duplicate current projection')
    additional = set()
    stats = Counter(dict.fromkeys(('below','overlap','novel','updates','novel_updates',
                                   'bases31','bases32','bases41','other','seed','middle','final',
                                   'visited','unique','tied','lower','unique_missed','from_triples','from_edges',
                                   'positive_for_32','positive_for_41','edge_triangle','edge_cycle'),0))
    positive = {}
    for old,c,_ in later:
        stats['updates'] += bool(old)
        value, projection = score(c,support)
        require(abs(value-tolerance)>1e-10, 'ambiguous threshold')
        if value<=tolerance:
            stats['below'] += 1
        elif projection in taken:
            stats['overlap'] += 1
        else:
            additional.add(projection)
            stats['novel'] += 1
            stats['novel_updates'] += bool(old)
            kind = f'bases{len(c.c)}{len(c.d)}'
            stats[kind if kind in stats else 'other'] += 1
            if len(current)<quota and kind in ('bases32','bases41'):
                comparison.classify(c)
                status = reach(c.c,layers)
                if ext is None:
                    ext = Extensions(range(1,int(info['n'])+1),starts,support,tolerance)
                triples = tuple(combinations(c.c,3))
                for t in triples:
                    if t not in positive:
                        positive[t] = ext.best_three(t)>ext.eps
                if any(positive[t] for t in triples):
                    stats['positive_for_32' if len(c.c)==3 else 'positive_for_41'] += 1
                if any(ext.screened(t) for t in triples):
                    stats['from_triples'] += 1
                else:
                    matched, upper = ext.residual(c.c)
                    require(matched and upper>ext.eps, 'missing residual customer set')
                    stats['from_edges'] += 1
                    triangle, cycle = ext.residual_motifs(c.c,c.d)
                    require(triangle or cycle, 'residual motif missing')
                    stats['edge_triangle'] += triangle
                    stats['edge_cycle'] += cycle
                result = best_projection(c,support,starts,projection,value,ext)
                stats[status] += 1
                stats[result] += 1
                stats['unique_missed'] += status!='visited' and result=='unique'
    require(sum(stats[k] for k in ('below','overlap','novel'))==len(later), 'transition accounting error')
    comparison.check_repairs(later)
    stats.update(comparison.stats)
    require(sum(stats[k] for k in ('residue_equal','residue_weaker','residue_other')) ==
            stats['from_triples']+stats['from_edges'], 'residue accounting error')
    require(stats['residue_equal']+stats['residue_weaker'] ==
            stats['broken_full']+stats['broken_memory']+stats['kept_limited'], 'witness accounting error')
    return dict(previous=len(current),following=len(later),spare=quota-len(current),
                distinct=len(additional),**stats)


def analyze(summary, exe, contrast):
    # Use the CSV only to locate the signed manifests. All observations are re-read.
    with summary.open(encoding='utf8',newline='') as src:
        inventory = [(r['case'],int(r['stage']),r['arm'],int(r['updates']),r['run'])
                     for r in csv.DictReader(src)]
    names = sorted({v[-1] for v in inventory})
    require(all(Path(name).name==name and name.startswith('paired-') for name in names),'bad replay name')
    records = list(verified([summary.parent/name for name in names],verify=True))
    cells = pair(records,contrast)
    require(sorted(inventory)==sorted((r['case'],r['stage'],r['arm'],r['updates'],r['run']) for r in cells),
            'run inventory differs from paired CSV')
    lm = {(r['case'],r['stage']) for r in cells if r['arm']=='lm' and r['nodes']==1}
    totals = Counter()
    result = []
    for row,identity,config in records:
        case, stage = row['case'], row['stage']
        if row['arm']!='triples' or (case,stage) not in lm or row['nodes']!=1:
            continue
        require(config['lm_base_size']=='5','unexpected template range')
        folder = summary.parent/row['run']/f'{case}-{stage}-triples'
        starts = sorted(int(fields(s)['key']) for s in identity[0]
                        if s.startswith('START ') and fields(s)['kind']=='external')
        quota = row['updates']
        rounds = []
        verify_selections(folder/'selected.txt',{0,*starts},quota,row['mixed_selected'],collect=rounds)
        with (folder/'solve.log').open(encoding='utf8') as src:
            cuts = [fields(s) for s in src if s.startswith('ROOT_CUT ') and int(fields(s)['stage'])==stage]
        require(len(cuts)==len(rounds)==row['root_batches'], 'expected accepted root batches only')
        layers = beam_layers(exe,rounds,starts,config)
        for index,(cut,(info,_,picks),layer) in enumerate(zip(cuts,rounds,layers)):
            require(cut['family']=='lm' and cut['status']=='0' and cut['rolled_back']=='0' and
                    int(cut['index'])==index and cut['active_lm_before']==info['active'] and
                    int(cut['updates'])==len(picks)>0 and len(layer['S'])==int(cut['mixed_seeds']),
                    'root batch or seed mismatch')
            for old,c,_ in picks:
                if not old and len(c.w)==5 and len(c.c) in (3,4):
                    require(reach(c.c,layer)=='visited','selected five-row customer set missing from replay')
                    totals['five_row_checks'] += 1
            if index+1<len(rounds):
                stats = transition(rounds[index],rounds[index+1],layer,starts,
                                   float(config['lm_violation_tolerance']),quota)
                result.append(dict(case=case,stage=stage,batch=index+1,quota=quota,
                                   triple_tests=int(cut['mixed_31_bases']),
                                   triple_hits=int(cut['mixed_31_violated']),**stats))
        totals['stages'] += 1
        totals['batches'] += len(rounds)
    require(result, 'no consecutive root batches')
    print('scope',dict(totals))
    for name, group in [('all',result),('spare',[r for r in result if r['spare']]),
                        ('full',[r for r in result if not r['spare']])]:
        print(name,len(group),'with new projection',sum(bool(r['distinct']) for r in group),
              {k:sum(r[k] for r in group) for k in list(result[0])[4:]})
    return result


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path)
    parser.add_argument('summary',type=Path)
    parser.add_argument('probe',type=Path)
    parser.add_argument('--contrast',type=int,nargs=2,required=True,metavar=('BEAM','TRIPLES'))
    args = parser.parse_args()
    rows = analyze(args.summary,args.probe.resolve(),args.contrast)
    with args.output.open('x',encoding='utf8',newline='') as dest:
        writer = csv.DictWriter(dest,fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
