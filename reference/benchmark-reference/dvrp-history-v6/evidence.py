"""Recompute paired development results. Python standard library, no solver.

The csv inside the archive contains one observation per state per method.
Panels can overlap. No combined estimate is defined.
"""
import csv
import hashlib
import io
import json
import math
import zipfile
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
PANELS = ('all09', 'next09', 'fixed07', 'fixed10', 'seed15', 'training16', 'direction17', 'pressure17', 'fullgate07', 'learn23', 'recheck09', 'price23')
SPLIT = HERE.parent / 'dvrp-history-v1' / 'parents.csv'
ARCHIVE = HERE / 'evidence.zip'
FIELDS = ('block parent stage input_sha arm repeat n ext status score bp copy root root_lp '
          'lp light_s heavy_s exact_s exact nodes root_cols it simplex lb ub addH network20 outer '
          'graphs neural_calls source_use light_masks heavy_masks x_packets x_candidates x_sent '
          'witnesses cut_candidates extra_eligible').split()


def expect(ok, why):
    if not ok:
        raise ValueError(why)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def evaluate(rows, panel, manifest, dev):
    groups = defaultdict(dict)
    methods = manifest['methods']
    expect(methods[0] == 'A' and len(methods) == len(set(methods)) > 1, panel)
    for r in rows:
        key, name = r['block'], r['arm']
        expect(name in methods and name not in groups[key] and r['repeat'] == '1', 'duplicate')
        expect(int(r['stage']) > 0 and r['parent'] in dev, 'not development')
        for col in ('score', 'bp', 'copy', 'lp', 'root', 'light_s', 'heavy_s', 'exact_s', 'outer'):
            x = float(r[col])
            expect(math.isfinite(x) and x >= 0, 'invalid timer')
        secs = float(r['bp']) + float(r['copy'])
        good = r['status'] == 'Optimal'
        expect(good or r['status'] in ('TimeLimit', 'NodeLimit', 'ResourceLimit', 'IterationLimit'), 'status')
        expect(abs(float(r['score']) - (min(secs, 45.) if good else 45.)) < 1e-7, 'invalid score')
        if good:
            expect(abs(float(r['lb']) - float(r['ub'])) < 1e-4, 'gap')
        flags = manifest['options'][name]
        if panel == 'fixed07':
            # This older build only logged aggregate inference time.
            expect(all(r[k] == '' for k in FIELDS[FIELDS.index('graphs'):]), 'unknown legacy counters')
            expect((float(r['network20']) > 0) == (flags.get('HP_LINK22') == 'net'), 'legacy network timing')
        else:
            graphs, calls = int(r['graphs']), int(r['neural_calls'])
            expect(graphs in (0, 1) and calls == graphs * int(flags.get('HP_LINK22') == 'net'), 'network calls')
            expect(not graphs or 'HP_LINK22' in flags, 'unintended graph')
            expect(not int(r['extra_eligible']) or flags.get('HP_POST22') == 'rows', 'unexpected post-cut')
            expect(0 <= int(r['x_packets']) <= int(r['witnesses']) <= int(r['x_sent']) <= int(r['x_candidates']),
                   'missing witness')
        groups[key][name] = r
    expect(len(groups) == manifest['states'] > 0, 'missing state')
    used = set()
    for block in groups.values():
        expect(set(block) == set(methods), 'incomplete comparison')
        expect(len({(r['input_sha'], r['parent'], r['stage'], r['n'], r['ext'])
                    for r in block.values()}) == 1, 'different inputs')
        used.add(block['A']['input_sha'])
        solved = [float(r['ub']) for r in block.values() if r['status'] == 'Optimal']
        expect(not solved or max(solved)-min(solved) < 1e-4, 'disagreeing objectives')
        for r in block.values():
            if solved and r['status']!='Optimal':
                if r['lb']:expect(float(r['lb']) <= min(solved)+1.e-4, 'invalid lower bound')
                if r['ub']:expect(float(r['ub']) >= max(solved)-1.e-4, 'invalid upper bound')
    expect(len(used) == len(groups), 'repeated input')
    return groups


def read(path=ARCHIVE):
    dev = {r['parent'] for r in csv.DictReader(io.StringIO(SPLIT.read_text('utf-8-sig')))
           if r['split'] == 'val'}
    result = {}
    with zipfile.ZipFile(path) as archive:
        meta = json.loads(archive.read('panels.json'))
        expect(sha(SPLIT.read_bytes().replace(b'\r\n', b'\n')) == meta['parents_sha'], 'split changed')
        expect(set(meta['panels']) == set(PANELS), 'missing panel')
        for tag in PANELS:
            info = meta['panels'][tag]
            raw = archive.read(tag+'.csv')
            expect(sha(raw) == info['csv_sha'], 'data changed')
            result[tag] = evaluate(csv.DictReader(io.StringIO(raw.decode('utf-8'))), tag, info, dev)
    return result, meta


def show(tag, groups, methods=None):
    def total(name, field='score'):
        return math.fsum(float(g[name][field]) for g in groups.values())
    def optimal(r):
        return int(r['status'] == 'Optimal')
    a = total('A')
    print('\n', tag, len(groups), '| arm    seconds    saving%   solved  lost  gain   wins   root_s_saved  remainder_s_saved')
    for name in methods or next(iter(groups.values())):
        b = total(name)
        proved = sum(optimal(g[name]) for g in groups.values())
        lost = sum(optimal(g['A']) > optimal(g[name]) for g in groups.values())
        gained = sum(optimal(g['A']) < optimal(g[name]) for g in groups.values())
        wins = sum(float(g['A']['score']) > float(g[name]['score']) for g in groups.values())
        delta = total('A', 'root')-total(name, 'root')
        print(f'{name:8} {b:9.3f} {100*(1-b/a):8.2f} {proved:7} {lost:5} {gained:5} {wins:6}'
              f' {delta:11.3f} {a-b-delta:11.3f}')


def time_envelope(groups, candidates, control='QF8R'):
    """Lower bounds on observed time if past choices could have been made for free.
    No learned or deployable policy can access these observations when solving.
    """
    expect(groups and candidates and len(set(candidates)) == len(candidates), 'menu')
    by_parent = defaultdict(list)
    for g in groups.values():
        by_parent[g['A']['parent']].append(g)
    def total(m, part):
        return math.fsum(float(g[m]['score']) for g in part)
    rows = list(groups.values())
    base = total('A', rows)
    rule = total(control, rows)
    choices = {m: total(m, rows) for m in candidates}
    fixed = min(choices.values())
    parent = math.fsum(min(total(m, p) for m in candidates) for p in by_parent.values())
    each = math.fsum(min(float(g[m]['score']) for m in candidates) for g in rows)
    expect(each <= parent+1.e-8 and parent <= fixed+1.e-8 and base > 0, 'inconsistent envelope')
    return dict(A=base, rule=rule, fixed=fixed, parent=parent, each=each,
                half_threshold=2*rule-base, best=min(choices, key=choices.get))


def learning_effect(groups, method, controls):
    def total(m, part):
        return math.fsum(float(g[m]['score']) for g in part)
    rows = list(groups.values())
    a, n = [total(m, rows) for m in ('A', method)]
    family = 'Q12' if method == 'L22N' else method[:-1]
    for ref in controls:
        b = total(ref, rows)
        # Only a matched rule supports this ordered decomposition.
        matched = method.endswith('N') and ref in (family+'R',family+'R2')
        share = (round(100*(b-n)/(a-n),2) if n < a and matched else None)
        print(method, 'against', ref, 'seconds saved', round(b-n, 3), 'percent', round(100*(1-n/b),2),
              'points of A', round(100*(b-n)/a,2), 'ordered share %', share)
    for p in sorted({g['A']['parent'] for g in rows}):
        sub = [g for g in rows if g['A']['parent'] != p]
        print(method, 'without', p, 'saving %', round(100*(1-total(method, sub)/total('A', sub)),2))


def day_audit(days, events, info, dev):
    methods, parents = info['methods'], info['parents']
    expect(methods[0]=='A' and set(parents) <= dev and len(set(methods))==len(methods), 'day frame')
    paths, logs = {}, defaultdict(list)
    for d in days:
        key = (d['parent'], d['arm'])
        expect(d['pass_id']=='1' and int(d['rep'])==info['rep'] and key not in paths, 'duplicate day')
        paths[key] = d
    for r in events:
        expect(r['pass_id']=='1' and int(r['rep'])==info['rep'], 'wrong day record')
        logs[r['parent'],r['arm']].append(r)
    expect(set(logs)==set(paths)=={(p,m) for p in parents for m in methods}, 'missing day')
    for k, d in paths.items():
        rows = logs[k]
        expect([int(r['stage']) for r in rows]==list(range(1+int(d['reached']))), 'event gap')
        expect(rows[0]['chosen']=='cold' and float(rows[0]['network20'])==0., 'time zero')
        for j,r in enumerate(rows):
            expect(float(r['bp']) >= 0 and float(r['copy']) >= 0 and
                   abs(float(r['bp'])+float(r['copy'])-float(r['seconds']))<1.e-7, 'day clock')
            expect(r['status']=='Optimal' or j==len(rows)-1, 'continued on failure')
            if j:
                expect(int(r['fresh'])==1 and float(r['t'])>float(rows[j-1]['t']), 'event order')
                expect(r['oldpool']==rows[j-1]['newpool'], 'history handover')
        expect(sum(r['status']=='Optimal' for r in rows[1:])==int(d['positive_optimal']), 'completion count')
        if d['complete']=='1':
            expect(d['positive_optimal']==d['reached']==d['positive_planned'] and int(d['served'])==100
                   and d['status']=='Optimal' and math.isfinite(float(d['distance'])), 'incomplete day')
        else:
            expect(d['complete']=='0' and rows[-1]['status']!='Optimal', 'invalid terminal status')
        init = float(rows[0]['seconds'])
        dyn = math.fsum(float(r['seconds']) for r in rows[1:])
        expect(all(abs(float(d[k])-v)<1.e-6 for k,v in [('t0_s',init),('dyn_s',dyn),('total_s',init+dyn)])
               and float(d['outer_s'])+1.e-5>=init+dyn, 'daily time')
    common = [p for p in parents if all(paths[p,m]['complete']=='1' for m in methods)]
    stats = {}
    for m in methods:
        result = dict(complete=sum(paths[p,m]['complete']=='1' for p in parents),common=len(common))
        for field in ['dyn_s','t0_s','total_s','outer_s','distance']:
            result[field] = math.fsum(float(paths[p,m][field]) for p in common) if common else None
        stats[m] = result
    return stats


def daily_configs(main, other):
    for key in ('parents','rep','cases'):
        expect(main[key]==other[key], 'daily inputs differ')
    ref, test=main['options'], other['options']
    expect(set(ref)=={'A','FG','QF8R','Q12N','Q12R','Q12R2','Q12X'} and
           set(test)=={'A','QF8R','Q12N','Q12CN','Q12CR','Q12CR2','Q12CX'}, 'daily arms')
    for m in ('A','QF8R','Q12N'):
        expect(test[m]==ref[m], 'different reference method')
    for suffix in ('N','R','R2','X'):
        flags=ref['Q12'+suffix]
        expect(flags['HP_PACK22']=='prob' and test['Q12C'+suffix]==dict(flags,HP_PACK22='rc'),
               'unmatched ranking control')


def day_read(path=ARCHIVE, prefix=''):
    dev = {r['parent'] for r in csv.DictReader(io.StringIO(SPLIT.read_text('utf-8-sig'))) if r['split']=='val'}
    with zipfile.ZipFile(path) as z:
        meta = json.loads(z.read('panels.json'))
        info = meta[prefix+'days']
        if prefix:
            daily_configs(meta['days'],info)
        files = []
        for key in ('days.csv','events.csv'):
            raw = z.read(prefix+key)
            expect(sha(raw)==info[key], 'changed day file')
            files.append(list(csv.DictReader(io.StringIO(raw.decode('utf-8')))))
    out=day_audit(*files,info,dev)
    by={(r['parent'],r['arm'],int(r['stage'])):r for r in files[1]}
    opt={}
    for (p,m,i),r in by.items():
        s=r['state_signature']
        expect(len(s)==64,'missing state signature')
        if i==0:expect(s==by[p,'A',i]['state_signature'],'different initial conditions')
        if r['status']=='Optimal':
            v=float(r['ub'])
            expect(abs(opt.setdefault((p,s),v)-v)<1.e-4,'two objectives in identical state')
        elif i==0:
            expect(math.isfinite(float(r['seconds'])),'missing time')
    for m,v in out.items():
        common=[(p,i) for p,k,i in by if k=='A' and i>0 and (p,m,i) in by]
        v.update(overlap=len(common),equal_inputs=sum(by[p,m,i]['state_signature']==by[p,'A',i]['state_signature']
                                                     for p,i in common))
    return out


def day_repeat(path=ARCHIVE):
    """Descriptive comparison of the common controls under two separate builds."""
    with zipfile.ZipFile(path) as z:
        meta = json.loads(z.read('panels.json'))
        daily_configs(meta['days'],meta['price_days'])
        def events(prefix):
            raw=z.read(prefix+'events.csv')
            expect(sha(raw)==meta[prefix+'days']['events.csv'],'daily event digest')
            return {(r['parent'],r['arm'],int(r['stage'])):r for r in
                    csv.DictReader(io.StringIO(raw.decode())) if int(r['stage'])>0}
        left, right = events(''), events('price_')
    metrics={}
    work=('nodes','it','simplex','exact','root_cols','addH')
    for m in ('A','Q12N','QF8R'):
        keys=[k for k in left.keys() & right.keys() if k[1]==m]
        same=[k for k in keys if left[k]['state_signature']==right[k]['state_signature']]
        solved=[k for k in same if left[k]['status']==right[k]['status']=='Optimal']
        expect(all(abs(float(left[k]['ub'])-float(right[k]['ub']))<1.e-4 for k in solved),
               'different optimum in common daily controls')
        metrics[m]=dict(shared=len(keys),equal_inputs=len(same),both_optimal=len(solved),
            equal_work=sum(all(left[k][a]==right[k][a] for a in work) for k in solved),
            equal_solutions=sum(left[k]['signature']==right[k]['signature'] for k in solved))
    return metrics


def diagnostic(path=ARCHIVE):
    with zipfile.ZipFile(path) as z:
        meta = json.loads(z.read('panels.json'))['training']
        raw = z.read('coverage.csv')
        expect(sha(raw)==meta['sha'], 'training summary')
        holdout = {r['parent'] for r in csv.DictReader(io.StringIO(SPLIT.read_text('utf-8-sig'))) if r['split']=='train'}
        data = z.read('layouts.csv')
        expect(sha(data)==meta['layout_sha'], 'layout table changed')
        layouts = list(csv.DictReader(io.StringIO(data.decode('utf-8'))))
        fit, inner, dev = [[v for v in layouts if v['role']==role] for role in ('fit','inner','dev')]
        expect([len(x) for x in (fit,inner,dev)]==[17,6,8] and len(layouts)==31 and
               len({v['parent'] for v in layouts})==len({v['static'] for v in layouts})==31,'overlap by instance')
        expect(all(v['parent'] in holdout for v in fit+inner) and
               {v['parent'] for v in dev}=={r['parent'] for r in csv.DictReader(
                   io.StringIO(SPLIT.read_text('utf-8-sig'))) if r['split']=='val'},'roles')
        expect(len({v['layout'] for v in fit})==4 and
               {v['layout'] for v in fit}=={v['layout'] for v in dev},'unexpected layout coverage')
        counts = defaultdict(lambda:[0,0,0])
        for r in csv.DictReader(io.StringIO(raw.decode('utf-8'))):
            expect(r['parent'] in {v['parent'] for v in inner}, 'not an inner validation parent')
            n,s,b = map(int, (r['calls'],r['hits'],r['best']))
            expect(0<=b<=s<=n, 'coverage')
            dst = counts[r['method']]
            for i,x in enumerate((n,s,b)):
                dst[i] += x
        expect(all(v[0]==910 for v in counts.values()) and len(counts)==5,'wrong training cohort')
    return dict(counts)


def opportunity(path=ARCHIVE):
    with zipfile.ZipFile(path) as z:
        raw = z.read('transitions.csv')
        meta = json.loads(z.read('panels.json'))['training']
        expect(sha(raw)==meta['transition_sha'], 'changed contribution')
        table = list(csv.DictReader(io.StringIO(raw.decode('utf-8'))))
        layouts = list(csv.DictReader(io.StringIO(z.read('layouts.csv').decode('utf-8'))))
    expect(len(table)==23 and {(r['role'],r['parent']) for r in table}==
           {(r['role'],r['parent']) for r in layouts if r['role']!='dev'}, 'training roster')
    for r in table:
        expect(int(r['total_pairs'])>=int(r['both'])>=int(r['simple'])>=int(r['prev'])>=
               int(r['prev_old'])>=int(r['prev_plan'])>=0 and
               int(r['prev'])==int(r['new_only'])+int(r['prev_old']), 'invalid history match')
        expect(0<=float(r['eligible_s'])<=float(r['own_s'])<=float(r['observed_bp_s']), 'teacher clocks')
    result = {}
    for role in ('fit','inner'):
        cases = [r for r in table if r['role']==role]
        fields = 'states total_pairs both simple prev prev_old prev_plan new_only prev_activity prev_rule prev_reachfull'.split()
        result[role] = {k:sum(int(r[k]) for r in cases) for k in fields}
        for k in ('own_s','eligible_s','observed_bp_s'):
            result[role][k] = round(math.fsum(float(r[k]) for r in cases),4)
        result[role]['parents_with_new'] = sum(int(r['new_only'])>0 for r in cases)
    return result



def batch_audit(rows, fitting):
    """Training-only intervention. Compare discrete work in both orders, without selecting a time winner."""
    results = defaultdict(dict)
    for r in rows:
        k,m,b = r['block'],r['arm'],int(r['repeat'])
        expect(r['parent'] in fitting and k.startswith(r['parent']+'_') and int(r['stage'])>0, 'wrong fitting case')
        expect(m in 'NRC' and len(m)==1 and b in (1,2) and (m,b) not in results[k], 'duplicate action')
        expect(r['status'] in ('Optimal','TimeLimit') and int(r['simplex'])>=0 and int(r['exact'])>=0, 'work')
        n,h,w = (int(r[t]) for t in ('candidates','held','forced'))
        cap=max(16,2*int(r['n']))
        expect((not n and not h and not w and not r['digest'] and not int(r['packets'])) or
               (n>cap and h==max(w,cap) and 0<w<=h<=n and r['digest'] and int(r['packets'])>0), 'quota')
        results[k][m,b]=r
    expect(len(results)==len(fitting) and {v['parent'] for z in results.values() for v in z.values()}==fitting,
           'one state per fitting parent')
    info = dict(states=len(results),eligible=0,complete=0,same_work=0,changed_work=0)
    paired = {x:dict(changed=0,network=0,other=0,equal=0,tradeoff=0) for x in ('R','C')}
    def work(v):return int(v['simplex']),int(v['exact'])
    def dominates(a,b):
        return a!=b and a[0]<=b[0] and a[1]<=b[1]
    for k,z in results.items():
        expect(len(z)==6,'incomplete action group')
        expect(all(len({r[c] for r in z.values()})==1 for c in (
            'input_sha','stage','n','digest','candidates','held','forced','addH','reprice')), 'mismatched initial packet')
        solved=[float(r['ub']) for r in z.values() if r['status']=='Optimal']
        expect(not solved or max(solved)-min(solved)<1.e-4,'different optimal costs')
        for (m,b),r in z.items():
            expect(r['selection']==z[m,3-b]['selection'],'unstable choice')
            for j in 'NRC':
                swaps=int(r['replace_'+j])
                expect(swaps==int(z[j,b]['replace_'+m]) and 0<=swaps<=int(r['held'])-int(r['forced']) and
                       (swaps==0)==(r['selection']==z[j,b]['selection']),'different replacement counts')
        if not z['N',1]['digest']:continue
        info['eligible']+=1
        if len(solved)!=6:continue
        info['complete']+=1
        if all(work(z[m,1])==work(z[m,2]) for m in 'NRC'):
            info['same_work']+=1
            info['changed_work']+=int(len({work(z[m,1]) for m in 'NRC'})>1)
        for m,s in paired.items():
            if not int(z[m,1]['replace_N']):continue
            s['changed']+=1
            pairs=[(work(z['N',b]),work(z[m,b])) for b in (1,2)]
            if all(dominates(a,b) for a,b in pairs):s['network']+=1
            elif all(dominates(b,a) for a,b in pairs):s['other']+=1
            elif all(a==b for a,b in pairs):s['equal']+=1
            else:s['tradeoff']+=1
    return info,paired


def first_read(path=ARCHIVE):
    with zipfile.ZipFile(path) as z:
        meta=json.loads(z.read('panels.json'))
        raw=z.read('first.csv')
        layouts=z.read('layouts.csv')
        expect(sha(raw)==meta['first']['sha'] and sha(layouts)==meta['training']['layout_sha'],'intervention files')
        fitting={r['parent'] for r in csv.DictReader(io.StringIO(layouts.decode())) if r['role']=='fit'}
        expect(len(fitting)==17,'fitting mothers')
        return batch_audit(csv.DictReader(io.StringIO(raw.decode())),fitting)


def supply_audit(rows, expected):
    methods=('N','R2','S')
    cells=defaultdict(dict)
    order={1:[],2:[]}
    for z in rows:
        k,r,m=z['block'],int(z['repeat']),z['arm']
        expect(k in expected and (z['parent'],z['input_sha'],z['stage'])==expected[k], 'unexpected fitting state')
        expect(m in methods and r in order and (r,m) not in cells[k], 'duplicate trial')
        expect(0<=int(z['size'])==int(z['addH'])<=min(160,4*int(z['n'])+4), 'different amount accepted')
        x=float(z['bp'])+float(z['copy'])
        good=z['status']=='Optimal'
        expect((good or z['status']=='TimeLimit') and x>=0 and
               abs(float(z['score'])-(min(45.,x) if good else 45.))<1e-7, 'invalid score')
        if good:
            expect(abs(float(z['ub'])-float(z['lb']))<1.e-4, 'gap')
        order[r].append((k,m))
        cells[k][r,m]=z
    expect(set(cells)==set(expected) and order[1]==order[2][::-1], 'missing input or reversed order')
    for k,g in cells.items():
        expect(len(g)==6 and len({(v['frame'],v['size'],v['n']) for v in g.values()})==1, 'different candidate frame')
        opt=[float(z['ub']) for z in g.values() if z['status']=='Optimal']
        expect(not opt or max(opt)-min(opt)<1.e-4,'optimal value mismatch')
        for m in methods:
            expect(g[1,m]['action']==g[2,m]['action'],'changed choice')
            for b in methods:
                sizes={int(g[i,d]['replace_'+o]) for i in (1,2) for d,o in ((m,b),(b,m))}
                expect(len(sizes)==1 and 0<=min(sizes)<=int(g[1,m]['size']) and
                       (min(sizes)==0)==(g[1,m]['action']==g[1,b]['action']), 'changed replacements')
    return cells


def supply_read(path=ARCHIVE):
    with zipfile.ZipFile(path) as z:
        meta=json.loads(z.read('panels.json'))
        raw,first=z.read('supply.csv'),z.read('first.csv')
        expect(sha(raw)==meta['supply']['sha'] and sha(first)==meta['first']['sha'], 'supply files')
        expected={r['block']:(r['parent'],r['input_sha'],r['stage']) for r in csv.DictReader(io.StringIO(first.decode()))}
        expect(len(expected)==17, 'different fitting set')
        g=supply_audit(csv.DictReader(io.StringIO(raw.decode())),expected)
    def time(k,m):
        return sum(float(g[k][i,m]['score']) for i in (1,2))/2
    totals={}
    for m in ('N','R2','S'):
        rows=[v[i,m] for v in g.values() for i in (1,2)]
        stats={key:math.fsum(float(r[key]) for r in rows)/2 for key in
               ('score','lp','exact_s','simplex','exact','nodes','size','replace_N')}
        stats.update(complete=sum(z['status']=='Optimal' for z in rows),
                     stable=sum(all(v[1,m][k]==v[2,m][k] for k in
                           ('status','nodes','simplex','it','exact')) for v in g.values()))
        totals[m]=stats
    differences={}
    for b in ('R2','S'):
        d={k:time(k,b)-time(k,'N') for k in g}
        win=[sum(float(v[t,'N']['score'])<float(v[t,b]['score']) for t in (1,2)) for v in g.values()]
        diffs={k:math.fsum(d.values())-v for k,v in d.items()}
        differences[b]=dict(delta=math.fsum(d.values()),absolute=math.fsum(map(abs,d.values())),
            both_faster=win.count(2),both_slower=win.count(0),changed_order=win.count(1),
            drop_low=min(diffs.values()),drop_high=max(diffs.values()),
            largest=max(d,key=lambda k:abs(d[k])),max_effect=d[max(d,key=lambda k:abs(d[k]))])
    return totals,differences


def supply_overlap(path=ARCHIVE):
    """Match each selected fitting set to a receipt, then compare directed arcs within a state."""
    from collections import Counter
    with zipfile.ZipFile(path) as z:
        meta=json.loads(z.read('panels.json'))['supply']
        raw,log=z.read('fitting_actions.json'),z.read('supply.csv')
        expect(sha(raw)==meta['actions'] and sha(log)==meta['sha'], 'supply action files')
        actions=json.loads(raw)
        rows={(v['block'],v['arm']):v for v in csv.DictReader(io.StringIO(log.decode())) if v['repeat']=='1'}
    methods=('N','R2','S')
    expect(len(actions)==17 and set(rows)=={(k,m) for k in actions for m in methods}, 'fitting action frame')
    sets={}
    for k,unit in actions.items():
        fresh=unit['fresh']
        for m in methods:
            routes=unit[m]
            entry=rows[k,m]
            expect(len(routes)==int(entry['addH']) and
                   sha((json.dumps(routes,indent=2)+'\n').encode())==entry['action'],'first action digest')
            sets[k,m]={(origin,tuple(seq)) for origin,seq in routes}
            expect(len(sets[k,m])==len(routes),'repeated column')
        for m in methods:
            for b in methods:
                expect(len(sets[k,m]-sets[k,b])==int(rows[k,m]['replace_'+b]),'unmatched action difference')
    summary={}
    for new in (False,True):
        by={}
        for k in actions:
            x=actions[k]['fresh']
            for m in methods:
                by[k,m]=Counter((a,b) for _,seq in sets[k,m] for a,b in zip(seq,seq[1:]) if (x in (a,b))==new)
        ratios={}
        for m in ('S','R2'):
            pairs={k:(sum((by[k,'N']&by[k,m]).values()),sum(by[k,'N'].values())+sum(by[k,m].values()))
                   for k in actions}
            a,b=map(sum, zip(*pairs.values()))
            ratios[m]={k:i/j if j else None for k,(i,j) in pairs.items()}
            summary['new' if new else 'old',m]=(a,b,200*a/b if b else None)
        diffs=[ratios['S'][k]-ratios['R2'][k] for k in actions
               if None not in (ratios['S'][k],ratios['R2'][k])]
        summary['new' if new else 'old','state counts']=(len(diffs),sum(x>0 for x in diffs))
    return summary


def main():
    groups, meta = read()
    for tag in PANELS:
        if tag!='recheck09':
            show(tag, groups[tag])
    whole, grid = groups['all09'], groups['next09']
    expect(set(grid) < set(whole) and len(grid) == 47 and len(whole) == 587, 'disclosure grid changed')
    expect(meta['panels']['all09']['binary'] == meta['panels']['next09']['binary'], 'different kernels')
    failures, stress = groups['recheck09'], groups['learn23']
    for tag,frame in [('r09',whole),('route-loss',stress)]:
        complete = {k:g for k,g in frame.items() if all(r['status']=='Optimal' for r in g.values())}
        if complete and len(complete)<len(frame):
            show(tag+'-all-complete-sensitivity',complete)
    expected = {k for k,g in whole.items() if any(r['status']!='Optimal' for r in g.values())}
    expected.add(max(sorted(whole), key=lambda k:float(whole[k]['F12N']['score'])-float(whole[k]['A']['score'])))
    expect(len(expected)==4 and set(failures)==expected and all(
           failures[k]['A']['input_sha']==whole[k]['A']['input_sha'] for k in failures), 'failure set')
    print('r09 diagnostic, selected by prior failures. No aggregate.', list(next(iter(failures.values()))))
    for k,g in sorted(failures.items()):
        print(k,*[str(round(float(r['score']),3))+('' if r['status']=='Optimal' else '*') for r in g.values()])
    before, after = groups['fixed10'], groups['fullgate07']
    expect(len({g['A']['input_sha'] for panel in [after,stress] for g in panel.values()})==416,
           'different frame overlap')
    expect(len(after) == 400 and set(after) == set(before), 'changed r07 frame')
    expect(all(after[k]['A']['input_sha'] == before[k]['A']['input_sha'] for k in before), 'changed states')
    legacy = groups['fixed07']
    expect(meta['panels']['fixed07']['source_sha'] ==
           '9f9e299d553e5d0cd0f0349047189c3874a345228e8494f74cd66f595fd8b42e', 'legacy source')
    legacy_keys = {k for k,v in after.items() if v['A']['parent'] in ('c107','rc107','r109')}
    expect(set(legacy) == legacy_keys and len(legacy) == 300 and all(
        r['A']['input_sha'] == after[k]['A']['input_sha'] for k,r in legacy.items()), 'changed early r07 state')
    show('r07 current on earlier 300', {k:after[k] for k in sorted(legacy_keys)},
         ('A', 'FG', 'Q12N', 'Q12R', 'Q12R2', 'QF8R'))
    for key in grid:
        for m, r in whole[key].items():
            for col in ('input_sha', 'status', 'nodes', 'root_cols', 'it', 'simplex'):
                expect(grid[key][m][col] == r[col], 'not a repeat: ' + col)
    show('r09-same-grid', {k: whole[k] for k in grid})
    show('r09-other', {k: v for k, v in whole.items() if k not in grid})
    # Use the cold solver only for this breakdown. The split is descriptive
    # and never used to choose a method for any observed stage.
    for name in ('all09', 'next09', 'direction17', 'pressure17', 'fullgate07', 'learn23', 'price23'):
        frame = groups[name]
        for kind, branch in [('A-root', False), ('A-branched', True)]:
            part = {k: g for k, g in frame.items() if (int(g['A']['nodes']) > 1) == branch}
            if part:
                show(name+'-'+kind, part, [m for m in ('A', 'FG', 'QF8R', 'QF8N', 'F12R', 'F12N', 'F12X', 'J17N', 'Q12N', 'Q12R', 'Q12R2', 'Q12X', 'L22N', 'L22X', 'Q12CN', 'Q12CR', 'Q12CR2', 'Q12CX')
                                           if m in next(iter(part.values()))])
    for name in ('direction17', 'pressure17', 'fullgate07'):
        frame = groups[name]
        active = {k: g for k, g in frame.items() if int(g['J17N']['extra_eligible']) > 0}
        if active:
            show(name+'-postcut-used', active, ('A', 'F12N', 'J17N'))
    exposed = {k:g for k,g in whole.items() if int(g['F12N']['cut_candidates'])}
    show('r09-large-postcut-F12N',exposed)
    show('r09-other-F12N',{k:g for k,g in whole.items() if k not in exposed})
    for m in ('F12N','QF8R'):
        print(m, 'r09 leave-one-parent-out %', end=' ')
        for p in sorted({g['A']['parent'] for g in whole.values()}):
            r=[g for g in whole.values() if g['A']['parent']!=p]
            a=math.fsum(float(g['A']['score']) for g in r)
            b=math.fsum(float(g[m]['score']) for g in r)
            print(p,round(100*(1-b/a),2),end=' ')
        print()
    # Exclude the one training16 block straddling the restart for this sensitivity only.
    show('training16-before-interruption',
         {k: v for k, v in groups['training16'].items() if k != 'rc107_r04_79'})
    learning_effect(whole, 'F12N', ('F12R','F12R2','F12X','QF8R'))
    learning_effect(before, 'F7N', ('F7R','F7X','QF8R'))
    learning_effect(after, 'Q12N', ('Q12R','Q12R2','Q12X','QF8R'))
    menu = ('QF8N','F12N','J17N','Q12N')
    for baseline in ('Q12R','Q12R2','QF8R'):
        print('Observed r07 selection bound only, reference',baseline,time_envelope(after,menu,baseline))
    show('r07 sensitivity without RC107 event 52', {k:g for k,g in after.items() if k!='mem07_rc107_r07_52'})
    for p in sorted({g['A']['parent'] for g in after.values()}):
        show('r07 '+p,{k:g for k,g in after.items() if g['A']['parent']==p},
             ('A','Q12R','Q12R2','Q12X','Q12N','QF8R'))
    for c in ('A', 'FG','QF8R','QF8N'):
        same = sum(all(after[k][c][v]==before[k][c][v] for v in
                       ('nodes','it','root_cols','simplex','status','addH')) for k in after)
        print(c, 'r07 duplicate discrete work matches',same,'of',len(after))
    learned, old = groups['learn23'], groups['pressure17']
    expect(len(learned)==23 and set(learned)==set(old) and all(
        g['A']['input_sha']==old[k]['A']['input_sha'] for k,g in learned.items()),'stress sample changed')
    learning_effect(learned, 'L22N', ('Q12R','Q12R2','L22X','Q12N','QF8R'))
    learning_effect(learned, 'Q12N', ('Q12R','Q12R2','Q12X','QF8R'))
    learning_effect(learned, 'Q12R', ('Q12D',))
    learning_effect(learned, 'QF8R', ('QF8D',))
    reduced = groups['price23']
    spec = meta['panels']['price23']
    expect(set(reduced)==set(learned) and spec['binary']==meta['panels']['learn23']['binary'] and
           all(r['A']['input_sha']==learned[k]['A']['input_sha'] for k,r in reduced.items()), 'ablation inputs')
    for prefix in ('N','R','R2','X'):
        method='Q12'+prefix
        ablated='Q12C'+prefix
        expect(spec['options'][ablated]==dict(spec['options'][method],HP_PACK22='rc') and
               spec['options'][method]['HP_PACK22']=='prob','ablation includes unrelated changes')
        expect(all(g[method]['addH']==g[ablated]['addH'] for g in reduced.values()), 'different first supply')
    learning_effect(reduced,'Q12CN',('Q12CR','Q12CR2','Q12CX','Q12N','QF8R'))
    shared={k:r for k,r in reduced.items() if all(v['status']=='Optimal' for v in r.values())}
    if shared and len(shared)!=len(reduced):
        show('admission common certificates sensitivity',shared)
    show('admission without R209 r07 event 48', {k:g for k,g in reduced.items() if k!='late07_r209_r07_48'})
    probe = 'more09_rc207_r09_72'
    print('RC207 r09 event 72 · supplied columns, exact calls, exact seconds, outcome')
    for m in ('Q12R','Q12CR','Q12R2','Q12CR2','Q12N','Q12CN','Q12X','Q12CX'):
        r=reduced[probe][m]
        print(m,r['addH'],r['exact'],round(float(r['exact_s']),3),r['status'])
    for tag,frame in [('main fixed',after),('admission',reduced)]:
        print(tag, 'heuristic, LP, exact and simplex totals')
        for m in next(iter(frame.values())):
            def total(field):
                return math.fsum(float(r[m][field]) for r in frame.values())
            print(m,round(total('light_s')+total('heavy_s'),3),round(total('lp'),3),
                  round(total('exact_s'),3),int(total('simplex')))
    print('Training-internal calls / hits / best', diagnostic())
    print('Training-only prior dual diagnostic', opportunity())
    print('One training batch changed, two orders', first_read())
    print('Training-only initial supply and draw control', supply_read())
    print('Training-only arc overlap', supply_overlap())
    for name in ('all09','fullgate07','learn23'):
        ns = sorted(int(g['A']['n']) for g in groups[name].values())
        mid = (ns[(len(ns)-1)//2]+ns[len(ns)//2])/2
        print(name, 'uncommitted customers min/median/max', min(ns),mid,max(ns),'at least 50',sum(n>=50 for n in ns))
    print('No duplicate static table. All 4 development coordinate/demand layouts occur in fitting.')
    print('Repeated daily controls',day_repeat())
    print('Complete days, seconds over the common completed subset only')
    for prefix in ('','price_'):
        table=day_read(prefix=prefix)
        print('Daily ranking control' if prefix else 'Original daily comparison')
        for m,values in table.items():
            base=table['A']['dyn_s']
            if base:
                values['dyn_saved_pct']=100*(1-values['dyn_s']/base)
            print(m, {k:(round(v,4) if isinstance(v,float) else v) for k,v in values.items()})
    print('\nPanels overlap. All are development results. No pooled percentage.')


if __name__ == '__main__':
    main()
