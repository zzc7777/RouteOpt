"""Read-only paired timing summary for completed, compatible HP24 fixed runs."""
import argparse
import csv
import hashlib
import json
import math
import re
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[2]/'build/hp24'
STAGE = 'status stage bp copy lb ub lp light_s heavy_s exact_s build offer it nodes addH'.split()
EDIT = 'infer plans first best'.split()

def require(ok, msg):
    if not ok:
        raise ValueError(msg)

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def read(path):
    return json.loads(path.read_bytes())

def rows(path):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        return list(csv.DictReader(stream))

def check_trial(folder, key, stamp, flags, row):
    receipt = read(folder/'receipt.json')
    require(receipt['hash'] == stamp and receipt['key'] == key and receipt['code'] == 0
            and re.fullmatch('[0-9a-f]{8}', receipt['folder']), 'receipt mismatch')
    def record(file):
        path = folder/receipt['folder']/file
        require(digest(path) == receipt['raw'][file], 'hash mismatch '+str(path))
        item, = rows(path)
        return item
    z = record('stages.csv')
    require(z['method'] == flags['HP_METHOD'] and all(row[k] == z[k] for k in STAGE), 'stage mismatch')
    if 'HP_REPAIR24' in flags:
        edit = record('repair.csv')
        require(edit['mode'] == flags['HP_REPAIR24'] and edit['width'] == flags['HP_WIDTH24']
                and edit['accepted'] == z['addH'] and all(row[k] == edit[k] for k in EDIT), 'repair mismatch')
    else:
        require(all(float(row[k]) == 0 for k in EDIT), 'cold with edits')
    for k in STAGE[2:]+EDIT+['score']:
        row[k] = float(row[k])
        require(math.isfinite(row[k]), 'invalid number')
    elapsed = row['bp']+row['copy']
    row['ok'] = z['status'] == 'Optimal'
    require(abs(row['score'] - (min(45., elapsed) if row['ok'] else 45.)) < 1e-7, 'wrong score')
    row['heur'] = row['light_s']+row['heavy_s']
    row['repair'] = row['build']+row['offer']

def load(names):
    design = None
    reps = set()
    groups = defaultdict(dict)
    valid = {x['parent'] for x in rows(HERE.parent/'dvrp-history-v1/parents.csv') if x['split']=='val'}
    for name in names:
        require(re.fullmatch('[a-z0-9][a-z0-9_-]*', name), 'run name')
        home = OUT/'runs'/name
        spec = read(home/'plan.json')
        require(spec['kind']=='fixed' and not spec['trace'], 'fixed timing runs only')
        rep, arms, passes = spec['rep'], spec['arms'], spec['passes']
        require(rep not in reps, 'duplicate disclosure replicate')
        reps.add(rep)
        require('A' in arms and arms['A']=={'HP_ARM10':'A','HP_METHOD':'cold'} and passes in (1,2),
                'missing cold control or invalid pass count')
        states = spec['states']
        counts = Counter(s['parent'] for s in states.values())
        complete = all(all(f'{p}_r{rep:02d}_{i}' in states for i in range(1,n+1)) for p,n in counts.items())
        identity = (arms, passes, spec['hashes'], set(counts) if complete else counts)
        if design is None:
            design = identity
            for path, pin in spec['hashes'].items():
                p = Path(path)
                require(any(q.is_file() and digest(q)==pin for q in [p, *(OUT/'revisions').glob('*/'+p.name)]),
                        'unverified build or model '+path)
            require(all(s['HP_MODEL24'] in spec['hashes'] for s in arms.values() if 'HP_MODEL24' in s),
                    'unverified model')
        require(design==identity, 'different methods, build, model, pass count or panel')
        for block, meta in states.items():
            require(meta['parent'] in valid and meta['split']=='val' and meta['stage']>0 and
                    block == f"{meta['parent']}_r{rep:02d}_{meta['stage']}" and
                    digest(OUT/'inputs'/(block+'.dat'))==meta['sha'], 'bad input '+block)
        schedule = [(i,b,m) for i,b,order in spec['schedule'] for m in order]
        expected = {(i,b,m) for i in range(1,passes+1) for b in states for m in arms}
        require(len(schedule)==len(expected) and set(schedule)==expected, 'incomplete schedule')
        stamp = digest(home/'plan.json')
        trials = rows(home/'trials.csv')
        for (i,b,m), row in zip(schedule,trials,strict=True):
            meta = states[b]
            require((int(row['pass_id']),row['block'],row['arm'])==(i,b,m) and
                    (row['input_sha'],row['parent'],int(row['stage']))==
                    (meta['sha'],meta['parent'],meta['stage']), 'unpaired or reordered data')
            check_trial(home/f'p{i}'/b/m, [i,b,m], stamp, arms[m], row)
            groups[b,i][m] = row
        summary = read(home/'summary.json')
        require(set(summary)==set(arms), 'wrong summary arms')
        for m,s in summary.items():
            data = [r for r in trials if r['arm']==m]
            require(s['count']==len(data) and s['optimal']==sum(r['ok'] for r in data)
                    and abs(s['score']-math.fsum(r['score'] for r in data))<1e-7, 'wrong summary')
    for g in groups.values():
        values = [r['ub'] for r in g.values() if r['ok']]
        require(not values or max(values)-min(values)<1e-4, 'unequal certified objectives')
    return arms, groups

def report(arms, groups):
    def total(m, field='score', skip=None, parent=None):
        return math.fsum(g[m][field] for (b,_),g in groups.items() if b!=skip and
                         (parent is None or g[m]['parent']==parent))
    def saving(m, ref, skip=None):
        base = total(ref,skip=skip) if ref else 0
        return f'{100*(1-total(m,skip=skip)/base):+.2f}%' if base else '-'
    durations = Counter()
    for (block,_),g in groups.items():
        durations[block] += g['A']['score']
    slow = max(durations,key=durations.get)
    print('Fixed development only.', len(durations), 'states,', len(groups), 'paired passes per arm.')
    print('Seconds summed over passes. No t0. Uncertified = 45 s. Sensitivity excludes all passes of',slow)
    print('Arm  optimal/paired  seconds  vs_A  vs_A_without_slowest  matched_rule  vs_rule  same_best/comparable  first<=K/active')
    for m,flags in arms.items():
        want = {k:v for k,v in flags.items() if k!='HP_MODEL24'}
        want['HP_REPAIR24'] = 'rule'
        rule = next((n for n,z in arms.items() if z==want),None) if flags.get('HP_REPAIR24')=='learn' else None
        data = [g[m] for g in groups.values()]
        pairs = [(g[m],g[rule]) for g in groups.values() if rule and min(g[m]['plans'],g[rule]['plans'])>0]
        active = [r for r in data if r['first']>0]
        print(m, f"{sum(r['ok'] for r in data)}/{len(data)}",f'{total(m):.5f}',saving(m,'A'),
              saving(m,'A',slow),rule or '-',saving(m,rule),
              f"{sum(abs(x['best']-y['best'])<1e-5 for x,y in pairs)}/{len(pairs)}" if pairs else '-',
              f"{sum(r['first']<=int(flags['HP_WIDTH24']) for r in active)}/{len(active)}" if active else '-')
    print('Arm  LP_s  LIGHT+HEAVY_s  EXACT_s  repair_s(includes_infer)  infer_s  copy_s  iterations  nodes')
    for m in arms:
        print(m,*(f'{total(m,k):.6f}' for k in ('lp','heur','exact_s','repair','infer','copy')),
              int(total(m,'it')),int(total(m,'nodes')))
    print('Parent seconds',*arms)
    for p in sorted({g['A']['parent'] for g in groups.values()}):
        print(p,*(f'{total(m,parent=p):.5f}' for m in arms))

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runs',nargs='+')
    try:
        report(*load(parser.parse_args().runs))
    except (OSError,ValueError,KeyError,TypeError) as exc:
        parser.error(str(exc))
