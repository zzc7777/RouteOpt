"""Recompute two-pass, optimal-only development results. No solver.

From this directory, after verifying the original runs with their drivers:
  python summary28.py --runs gain16 arr16 arr13
  python summary28.py --export gain16 arr16 arr13 --out timings28.json
  python summary28.py [timings28.json] [--check-local]
  python summary28.py --runs d13 d16 --pool d13 d16
  python summary28.py --runs tgh tnds
Without --out the export goes to stdout. Local checks read only named runs.
Each transfer panel retains its unreached slots. Pooling never crosses sources.
"""
import argparse
import csv
from hashlib import sha256
from io import StringIO
import json
from math import isfinite
from pathlib import Path
import re


ROOT = Path(__file__).resolve().parent
PARENTS = ('c107', 'c207', 'r109', 'r209', 'rc107', 'rc207')
# The two transfers are the frozen validation panels in transfer28.py.
# Pin the sorted JSON of their source manifests. No source files are opened.
TRANSFER = {
    'gh': (12,8,'d8e49ce946762d96d5453d335ce20d6f14415e373b3a136a9ac7ef58e1bdfe10'),
    'nds': (8,3,'ea3ebfeeb23ec9fbd73d632e8f773c3d4de99f32d2619910b010de6f54ec1c00'),
}
EVENTS = ('event','blocked','delta','front','anchor','roster')
DETAIL = ('delta','front','anchor','roster')
ROSTER = ('roster28','rostertag28')
COUNTERS = ('nsource28','ncut28','skip28','novel28','seed_extra','frontx28','frontnew28',
            'addH','event28','changed28','net') + ROSTER
SOURCES = 'Separate development sources, fixed positive stages, all reached inputs optimal'
UNIT = '100 ns'
SCOPE = 'Solomon development, fixed positive stages, all optimal'
SHA = re.compile('[0-9a-f]{64}')
NAME = re.compile('[A-Za-z0-9][A-Za-z0-9_-]{0,63}')


def need(condition, reason):
    if not condition:
        raise ValueError(reason)


def source(panel):
    return panel if panel in TRANSFER else 'solomon'


def groups(out, panel):
    if panel in TRANSFER:
        meta = out['transfer'][panel]
        return tuple(meta['planned']), {k:slot[0] for k,slot in meta['slots'].items()}
    return PARENTS, {k:k.split('_')[0] for k in out['panels'][panel]}


def check_transfer(panel, meta, keys):
    count, points, pin = TRANSFER[panel]
    planned, slots = meta['planned'], meta['slots']
    expected = [1+((2*j+1)*100)//(2*points) for j in range(points)]
    need(sha256(json.dumps(meta['pinned'],sort_keys=True).encode()).hexdigest()==pin and
         len(planned)==count and all(v==expected for v in planned.values()), 'changed transfer plan')
    complete = {(p,i) for p in planned for i in expected}
    missed = [(s['parent'],s['stage']) for s in meta['unreached']]
    observed = [tuple(s) for s in slots.values()]
    need(keys==sorted(slots) and set(observed+missed)==complete and
         len(observed)+len(missed)==len(complete) and {p for p,i in observed}==planned.keys(),
         'missing, duplicate or unplanned transfer input')
    for key,(p,i) in slots.items():
        if panel=='gh':
            need(re.fullmatch(r'hg_(c|r|rc)[12]_[28]_1',p) and
                 key==f"s_legacy{p.split('_')[2]}00_{p}_{i}", 'unexpected GH development case')
        else:
            need(re.fullmatch(r'nds100_valid_[0-9]{5}',p) and
                 key==f"v28_d{sorted(planned).index(p):02}_{i:03}", 'unexpected NDS development case')


def check_roster(rows, arms):
    """Plan coverage and graph intervention are orthogonal comparisons."""
    need(arms.keys()=={'A','insert','edit','mix'} and
         {m for m,e in arms.items() if e.get('HP_ROSTER28')=='1'}=={'insert','edit'} and
         {m for m,e in arms.items() if e.get('HP_MIX28')=='1'}=={'edit','mix'},
         'unexpected roster arms')
    by = {(r['pass_id'],r['block'],r['arm']):r for r in rows}
    for r in rows:
        if r['arm']!='edit':
            continue
        p,k = r['pass_id'],r['block']
        control,plain = by[p,k,'insert'],by[p,k,'mix']
        need(all(r[h]==plain[h] for h in ('bank28','kept','ncut28','skip28','novel28','net')),
             'changed repair bank '+k)
        need(int(r['kept'])==int(control['kept'])+int(r['novel28']) and
             (int(r['novel28']) or r['bank28']==control['bank28']), 'lost insertion bank '+k)
        if not int(r['roster28']):
            need(r['signature']==plain['signature'] and r['quote_tag']==plain['quote_tag'],
                 'different plan-free solve '+k)
        if not int(r['changed28']):
            need(all(r[h]==control[h] for h in ('quote_tag','signature','root_it','nodes','addH','simplex','exact')),
                 'change without pricing a novel column '+k)
        else:
            need(r['quote_tag']!=control['quote_tag'], 'unchanged quote with new column '+k)


def extract(name, out):
    need(NAME.fullmatch(name), 'invalid run name')
    home = ROOT.parents[2]/'build/hp28/runs'/name

    def read(file):
        path = home/file
        need(path.resolve() == path, 'redirected run')
        return path.read_bytes()

    plan = read('plan.json')
    p = json.loads(plan)
    arms, states = p['arms'], p['states']
    order = sorted(states)
    need(p['kind']=='fixed' and not p['trace'] and p['development_only'] and
         p['positive_stages'] and p['passes']==2 and p['limit']==45 and
         arms['A']['HP_METHOD']=='cold' and len(arms)>1, name+' scope')
    need(all(s['split']=='val' and s['stage']>0 for s in states.values()), name+' non-development input')
    panel = p.get('source','solomon')
    if panel=='solomon':
        rep = p['rep']
        need(12<=rep<=16 and all(s['parent'] in PARENTS and key==f"{s['parent']}_r{rep}_{s['stage']}"
             for key,s in states.items()), name+' unexpected Solomon input')
        panel = f'r{rep}x{len(order)//len(PARENTS)}'
    else:
        need(panel in TRANSFER, name+' unknown transfer')
        meta = {k:p[k] for k in ('planned','unreached','pinned')}
        meta['slots'] = {k:[s['parent'],s['stage']] for k,s in states.items()}
        check_transfer(panel,meta,order)
        need(out.setdefault('transfer',{}).setdefault(panel,meta)==meta, name+' changed transfer panel')
        out['scope'] = SOURCES
    need(order==out['panels'].setdefault(panel, order), name+' changed panel')
    tab = read('trials.csv')
    rows = list(csv.DictReader(StringIO(tab.decode('utf-8-sig'))))
    expected = [(i,m,k) for i,keys,ms in p['schedule'] for m in ms for k in keys]
    first = [(m,k) for i,m,k in expected if i==1]
    need(expected==[(1,m,k) for m,k in first]+[(2,m,k) for m,k in reversed(first)]
         and len(first)==len(arms)*len(order)
         and set(first)=={(m,k) for m in arms for k in order}, name+' unpaired schedule')
    kernel = p.get('kernel','legacy')
    if kernel=='roster':
        check_roster(rows,arms)
        matched = ['insert','edit','mix']
    elif kernel in ('anchor','front'):
        matched = ['insert','edit'] + (['now'] if kernel=='front' and 'now' in arms else [])
        need(set(matched)<=arms.keys(), name+' missing intervention')
    else:
        matched = [m for m,e in arms.items() if kernel!='legacy' and m not in ('A','oldrank')
                   and (kernel not in ('arrival',*EVENTS) or 'HP_LIVE28' in e)]
    activity = {}
    ticks, banks, quotes, routes = {}, {}, {}, {}
    max_gap = 0.
    for r, idx in zip(rows,expected,strict=True):
        i,m,k = idx
        s = states[k]
        msg = f'{name} {m} {k} pass {i}'
        need((int(r['pass_id']),r['arm'],r['block'])==idx and r['parent']==s['parent']
             and int(r['stage'])==s['stage'] and r['input_sha']==s['sha'], msg+' input')
        ub, lb, bp, copy, score = (float(r[h]) for h in ('ub','lb','bp','copy','score'))
        need(r['status']=='Optimal' and abs(ub-lb)<=1.e-4 and abs(ub-round(ub,4))<1.e-6,
             msg+' nonoptimal or open bounds; do not drop the row')
        max_gap = max(max_gap,abs(ub-lb))
        desc = [int(r['n']),s['sha'],round(ub,4)]
        need(desc==out['inputs'].setdefault(k,desc), msg+' input or optimum mismatch')
        need(isfinite(score) and score>0 and min(bp,copy)>=0 and abs(score-bp-copy)<1.e-9
             and abs(round(score*1.e7)*1.e-7-score)<1.e-9, msg+' clock')
        ticks[idx] = round(score*1.e7)
        need(routes.setdefault((m,k),r['signature'])==r['signature'], msg+' route changed')
        if kernel!='legacy' and m!='A':
            bank = tuple(int(r[h]) for h in ('bank28','starter_tag','seed_extra','kept','variants'))
            if kernel in EVENTS:
                inputs = int(r['input28']),int(r['nsource28'])
                bank += inputs
            if kernel in DETAIL:
                counts = {h:int(r[h]) for h in COUNTERS if h in r}
                by_key = activity.setdefault(m,{})
                need(counts==by_key.setdefault(k,counts), msg+' inconsistent repair counts')
            quote = int(r['quote_tag'])
            need(banks.setdefault((m,k),bank)==bank and quotes.setdefault((m,k),quote)==quote,
                 msg+' library, startup or quote changed across passes')
            if m in matched:
                if kernel in ('front','anchor'):
                    # A front seed changes the initial LP. For anchor the any
                    # control uses its own parents and is outside matched.
                    bank = inputs
                elif kernel in EVENTS:
                    bank = inputs + tuple(int(r[h]) for h in ('starter_tag','seed_base','seed_extra'))
                need(banks.setdefault(k,bank)==bank, msg+' unmatched inputs or startup')
    def policy(env):
        normalized={k:p['hashes'].get(v,v) for k,v in env.items()}
        return sha256(json.dumps(normalized,sort_keys=True).encode()).hexdigest()
    actions={}
    if kernel in EVENTS:
        for r in rows:
            if r['arm']=='edit':
                z=[int(r[h])for h in ('nsource28','ncut28','event28','changed28','addH','net')]
                need(actions.setdefault(r['block'],z)==z,'changed actions between passes')
    binary, = [v for k,v in p['hashes'].items() if k.lower().endswith('dvrp_solve.exe')]
    batch = dict(panel=panel, kernel=kernel, plan_sha256=sha256(plan).hexdigest(),
        policies={m:policy(env)for m,env in arms.items()},actions=[actions[k]for k in order] if actions else [],
        trials_sha256=sha256(tab).hexdigest(), binary_sha256=binary, optimal=len(rows), max_gap=max_gap,
        times={m:[[ticks[i,m,k] for k in order] for i in (1,2)] for m in arms},
        quotes={m:[quotes[m,k] for k in order] for m in matched})
    if activity:
        batch['activity'] = {m:{h:[by_key[k][h] for k in order] for h in by_key[order[0]]}
                             for m,by_key in activity.items()}
    return batch


def local(names):
    need(names and len(set(names))==len(names), 'supply distinct run names')
    out = dict(unit=UNIT, scope=SCOPE, inputs={}, panels={}, batches={})
    for name in names:
        out['batches'][name] = extract(name,out)
    validate(out)
    return out


def validate(out):
    cases, panels, batches = out['inputs'],out['panels'],out['batches']
    transfers = panels.keys() & TRANSFER.keys()
    need(transfers==out.get('transfer',{}).keys(), 'transfer metadata mismatch')
    need(out['unit']==UNIT and out['scope']==(SOURCES if transfers else SCOPE) and batches and {b['panel'] for b in batches.values()}==panels.keys()
         and {k for keys in panels.values() for k in keys}==cases.keys(), 'incomplete record')
    for panel, keys in panels.items():
        if panel in TRANSFER:
            check_transfer(panel,out['transfer'][panel],keys)
            continue
        rep,count = panel.split('x')
        need(12<=int(rep[1:])<=16 and rep.startswith('r') and int(count)>0 and
             keys==sorted(set(keys)) and len(keys)==int(count)*len(PARENTS) and
             all(sum(k.startswith(p+'_'+rep+'_') for k in keys)==int(count) for p in PARENTS),
             'unbalanced panel '+panel)
    for n,digest,cost in cases.values():
        need(type(n)==int and n>0 and SHA.fullmatch(digest) and isfinite(cost), 'input metadata')
    for name,b in batches.items():
        size = len(panels[b['panel']])
        need(NAME.fullmatch(name) and 'A' in b['times'] and len(b['times'])>1 and
             all(SHA.fullmatch(b[k+'_sha256']) for k in ('plan','trials','binary')), 'run metadata')
        need(b['optimal']==size*2*len(b['times']) and 0<=b['max_gap']<=1.e-4, 'unverified solves')
        need(b['policies'].keys()==b['times'].keys() and all(SHA.fullmatch(h)for h in b['policies'].values()),
             'invalid policy fingerprint')
        need(len(b['actions'])==(size if b['kernel'] in EVENTS else 0),'activity panel mismatch')
        for u,c,x,t,h,k in b['actions']:
            need(0<=c<=u and 0<=t<=x<=h and t<=2*c and k==int(u>0),'invalid activation')
        if b['kernel']=='roster':
            act = b['activity']
            need(act.keys()==b['quotes'].keys()=={'edit','insert','mix'} and
                 all(act['insert'][h]==act['edit'][h] for h in ROSTER) and
                 act['insert']['nsource28']==act['edit']['nsource28']==act['mix']['nsource28'],
                 'different initial roster or projected orders')
        if 'activity' in b:
            need(b['kernel'] in DETAIL and b['activity'].keys()==b['times'].keys()-{'A'},
                 'missing method activity')
            for m,counts in b['activity'].items():
                need(all(h in COUNTERS and len(v)==size and all(type(z)==int and z>=0 for z in v)
                         for h,v in counts.items()), 'invalid activity counter')
                required = set(COUNTERS)-{'frontx28','frontnew28',*ROSTER}
                if b['kernel']=='roster':
                    required.update(ROSTER)
                if b['kernel']=='front':
                    required.update(('frontx28','frontnew28'))
                need(required<=counts.keys(), 'incomplete edit counters')
                for i in range(size):
                    v = {h:c[i] for h,c in counts.items()}
                    skip,cut,new = v['skip28'],v['ncut28'],v['novel28']
                    front = v.get('frontnew28',0)
                    if b['kernel']=='roster':
                        count,tag = (v[h] for h in ROSTER)
                        n = cases[panels[b['panel']][i]][0]
                        need(count<=n//2 and tag<2**64 and bool(count)==bool(tag) and
                             (m!='mix' or not count), 'invalid roster coverage')
                    need(skip<=cut<=v['nsource28'] and new<=2*(cut-skip)
                         and front<=v.get('frontx28',0)<=v['seed_extra']
                         and v['changed28']<=v['event28']<=v['addH']
                         and front+v['changed28']<=new and v['net']<=1, 'bad repair counters')
                    if m=='edit':
                        need(b['actions'][i]==[v[h] for h in ('nsource28','ncut28','event28','changed28','addH','net')],
                             'inconsistent edit totals')
        for pair in b['times'].values():
            need(len(pair)==2 and all(len(row)==size and all(type(t)==int and t>0 for t in row)
                                      for row in pair), 'missing or invalid ticks')
        for m,tags in b['quotes'].items():
            need(m in b['times'] and len(tags)==size and all(type(x)==int and 0<=x<2**64 for x in tags),
                 'invalid quote signature')


def activity_summary(chosen,methods):
    if not all('activity' in b for b in chosen):
        return
    print('Repair counts, one pass. Activated states include new initial or later columns.')
    for m in methods:
        if m=='A':
            continue
        counts = [b['activity'][m] for b in chosen]
        totals = {h:sum(sum(c[h]) for c in counts) for h in COUNTERS
                  if h in counts[0] and h!='rostertag28'}
        if 'roster28' in totals:
            totals['stages_with_roster'] = sum(n>0 for c in counts for n in c['roster28'])
        changed = sum(x+y>0 for c in counts
                      for x,y in zip(c['changed28'],c.get('frontnew28',[0]*len(c['changed28']))))
        print(m,totals,'activated',changed)
    if chosen[0]['kernel']=='roster':
        def total(m):
            return sum(sum(row) for b in chosen for row in b['times'][m])
        print('Edit savings vs insert (same dispatch)',f'{1-total("edit")/total("insert"):.2%}',
              'vs mix (same graph editor)',f'{1-total("edit")/total("mix"):.2%}')


def show(out):
    validate(out)
    print(out['scope']+'. Savings use the sum of both passes against A within each run.')
    print('Per-parent cells give own savings / savings with this parent excluded.')
    for name,b in out['batches'].items():
        keys = out['panels'][b['panel']]
        panel = b['panel']
        parents,owner = groups(out,panel)
        print(f"\n{name} [{source(panel)}, {b['kernel']}, {panel}] {len(keys)} inputs, {b['optimal']} optimal solves")
        if panel in TRANSFER:
            missed = out['transfer'][panel]['unreached']
            print('Reached',len(keys),'of',len(keys)+len(missed),'unreached',missed)
        print('method     seconds  save_A   pass1   pass2')
        base = b['times']['A']
        a = list(map(sum,base))
        for m,pair in b['times'].items():
            t = list(map(sum,pair))
            print(f'{m:9} {sum(t)/2.e7:8.5f} {1-sum(t)/sum(a):7.2%} '
                  f'{1-t[0]/a[0]:7.2%} {1-t[1]/a[1]:7.2%}')
        print('parent'.ljust(18),' n',*(f'{m:>15}' for m in b['times']))
        for parent in parents:
            ix = [i for i,k in enumerate(keys) if owner[k]==parent]
            cells = []
            x = sum(row[i] for row in base for i in ix)
            for pair in b['times'].values():
                y = sum(row[i] for row in pair for i in ix)
                cells.append(f'{1-y/x:7.2%}/{1-(sum(map(sum,pair))-y)/(sum(a)-x):7.2%}')
            print(f'{parent:18} {len(ix):2}',*cells)
        activity_summary([b],b['times'])
        q = b['quotes']
        if len(q)>1:
            ref = 'edit' if 'edit' in q else next(iter(q))
            print('Different quote signatures vs '+ref,
                  {m:sum(a!=c for a,c in zip(tags,q[ref])) for m,tags in q.items() if m!=ref})
        else:
            print('No matched quote comparison.')



def pooled(out, names):
    """Compute common arms on disjoint input states with the same policy."""
    validate(out)
    chosen=[out['batches'][x] for x in names]
    need(len({source(b['panel']) for b in chosen})==1, 'cannot pool distinct sources')
    need(chosen and len({(b['kernel'],b['binary_sha256']) for b in chosen})==1,
         'different builds or pricing policies')
    keys=[k for b in chosen for k in out['panels'][b['panel']]]
    need(len(keys)==len(set(keys)), 'overlapping panels')
    common=[m for m in chosen[0]['times'] if all(m in b['times'] for b in chosen)]
    need('edit'in common,'missing intervention')
    for m in common:
        need(len({b['policies'][m]for b in chosen})==1,'incompatible policy: '+m)
    parents,_ = groups(out,chosen[0]['panel'])
    owner = {k:p for b in chosen for k,p in groups(out,b['panel'])[1].items()}
    panel = chosen[0]['panel']
    print('Pooled batches',source(panel),', '.join(names),'inputs',len(keys))
    if panel in TRANSFER:
        missed = out['transfer'][panel]['unreached']
        print('Reached',len(keys),'of',len(keys)+len(missed),'unreached',missed)
    print('Parent order',*parents)
    print('Method, seconds, saved, forward, reverse, faster states, parents, leave-one-parent-out range')
    def scores(m):
        return [sum(pair)for b in chosen for pair in zip(*b['times'][m])]
    base=scores('A')
    for m in common:
        values=scores(m)
        def rate(test):
            pair=[(a,x) for key,a,x in zip(keys,base,values) if test(key)]
            return 1-sum(x for a,x in pair)/sum(a for a,x in pair)
        rates=[rate(lambda k:owner[k]==p) for p in parents]
        loo=[rate(lambda k:owner[k]!=p) for p in parents]
        def times(i,method):
            return sum(sum(b['times'][method][i])for b in chosen)
        print(m,f'{sum(values)/2.e7:.6f}',f'{1-sum(values)/sum(base):.2%}',
              *(f'{1-times(i,m)/times(i,"A"):.2%}'for i in (0,1)),
              sum(x<a for x,a in zip(values,base)),
              *(f'{v:.2%}'for v in rates),f'[{min(loo):.2%}, {max(loo):.2%}]')
    activity_summary(chosen,common)
    if all(b.get('actions') for b in chosen):
        cols=('nsource28','ncut28','event28','changed28','addH','net')
        rows=[t for b in chosen for t in b['actions']]
        print('Event edits, first pass',dict(zip(cols,map(sum,zip(*rows)))))
        print('States with edited columns submitted at current prices',sum(t[3]>0 for t in rows))
        print('States with a different quote than insertion',
              sum(q!=r for b in chosen for q,r in zip(b['quotes']['insert'],b['quotes']['edit'])))

def main():
    cli = argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument('archive',type=Path,nargs='?')
    group = cli.add_mutually_exclusive_group()
    group.add_argument('--runs',nargs='+',metavar='RUN')
    group.add_argument('--export',nargs='+',metavar='RUN')
    group.add_argument('--check-local',action='store_true')
    cli.add_argument('--out',type=Path,help='create a new file with --export')
    cli.add_argument('--pool',nargs='+',metavar='RUN',help='total common methods across disjoint named runs')
    a = cli.parse_args()
    if a.pool and a.export:cli.error('--pool cannot be used with --export')
    if (a.out and not a.export) or (a.archive and (a.export or a.runs)):
        cli.error('use --out with --export only, and no input archive with local runs')
    if a.export:
        data = json.dumps(local(a.export),separators=(',',':'),allow_nan=False)
        if a.out:
            with a.out.open('x',encoding='utf-8') as file:
                print(data,file=file)
        else:
            print(data)
        return
    record = local(a.runs) if a.runs else json.loads((a.archive or ROOT/'timings28.json').read_bytes())
    if a.check_local:
        fresh = local(list(record['batches']))
        # Old Solomon delta archives did not carry per-method detail.
        for name,b in record['batches'].items():
            if b['kernel']=='delta' and source(b['panel'])=='solomon' and 'activity' not in b:
                fresh['batches'][name].pop('activity',None)
        need(record==fresh, 'archive differs from local evidence')
    if a.pool:pooled(record,a.pool)
    else:show(record)


if __name__=='__main__':
    main()
