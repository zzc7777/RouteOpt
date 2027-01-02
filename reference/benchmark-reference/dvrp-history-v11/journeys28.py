"""Portable arithmetic for the paired replay and the autonomous three-day probe.

No solver or model imports. 100 ns is the recording unit, not a precision claim.
A local rebuild checks the original summaries and the released route-cost records.
"""
import argparse
import csv
from hashlib import sha256
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
RUNS = HERE.parents[2]/'build/hp28/runs'
ARCHIVE = HERE/'journeys28.json'
PARENTS = ('c107', 'r109', 'rc107')
ARMS = ('A', 'insert', 'mix')
SCOPE = 'Development only, r12, one pass, 3 Solomon parents, 300 positive events'
FACT = 10_000_000


def need(cond, label):
    if not cond:
        raise ValueError(label)


def ticks(v):
    x = float(v)*FACT
    need(x>=0 and abs(round(x)-x)<1.e-3,'unexpected clock resolution')
    return round(x)


def near(x,y):
    need(abs(float(x)-float(y))<1.e-6,'amount mismatch')


def source(autonomous='flow12', fixed='same12'):
    proof = {}
    def read(h, file):
        path = RUNS/h/file
        need(path.resolve()==path,'redirected run')
        raw = path.read_bytes()
        proof[h+'/'+file] = sha256(raw).hexdigest()
        if file.endswith('.csv'):
            return list(csv.DictReader(raw.decode('utf-8-sig').splitlines()))
        return json.loads(raw)

    values = {p:{m:{} for m in ARMS} for p in PARENTS}
    plans = [read(h,'plan.json') for h in (autonomous,fixed)]
    for a in plans:
        need(a['rep']==12 and a['passes']==1 and a['development_only'] and a['limit']==45 and
             a['kernel']=='delta' and tuple(a['arms'])==ARMS,'wrong controls')
    need(plans[0]['arms']=={k:dict(v,HP_DAY20='1')for k,v in plans[1]['arms'].items()},
         'not the same methods')
    for ext in ('dvrp_solve.exe', 'policy.txt'):
        pairs=[{p:v for p,v in plan['hashes'].items() if p.endswith(ext)} for plan in plans]
        need(pairs[0]==pairs[1] and len(pairs[0])==1,'changed program or model')
    results = read(autonomous,'days.csv')
    trace = read(autonomous,'events.csv')
    stages = read(autonomous,'event_times.csv')
    trials = read(fixed,'trials.csv')
    for file, h in plans[1]['cold_flow'].items():
        need(proof[autonomous+'/'+file]==h,'changed reference path')
    need(len(results)==9 and len(trace)==len(stages)==909 and len(trials)==900,
         'incomplete probe, do not filter failures')
    need(all(t['status']=='Optimal'for t in trace+trials+stages),'nonoptimal, retain original penalty tables')
    durations = {}
    for j,t in enumerate(stages):
        u = trace[j]
        k = t['parent'],t['arm'],int(t['stage'])
        need(k==(u['parent'],u['arm'],int(u['stage'])) and k not in durations,'duplicate or mismatched day')
        durations[k]=ticks(t['bp'])+ticks(t['copy'])
        near(t['time'],durations[k]/FACT)
        near(u['seconds'],t['time'])
    for t in results:
        p,m=t['parent'],t['arm']
        need(int(t['complete'])==1 and int(t['positive_optimal'])==int(t['reached'])==100 and
             int(t['served'])==100,'incomplete day')
        rows=[r for r in trace if r['parent']==p and r['arm']==m]
        need([int(r['stage'])for r in rows]==list(range(101)), 'missing day event')
        v=values[p][m]
        need(not v,'duplicate day')
        v.update(initial=durations[p,m,0],distance=float(t['distance']),
                 day=[durations[p,m,j]for j in range(1,101)],
                 state=[r['state_signature']for r in rows[1:]],
                 new_day=sum(int(r['submitted'])for r in stages if r['parent']==p and r['arm']==m))
        near(t['t0_s'],v['initial']/FACT)
        near(t['dyn_s'],sum(v['day'])/FACT)
    reference={(r['parent'],int(r['stage'])):r for r in trace if r['arm']=='A'}
    for p in PARENTS:
        for m,v in values[p].items():
            group=sorted((t for t in trials if t['parent']==p and t['arm']==m),key=lambda t:int(t['stage']))
            need([int(t['stage'])for t in group]==list(range(1,101)),'missing paired input')
            v['fixed']=[]
            v['new_fixed']=sum(int(t['changed28'])for t in group)
            for i,t in enumerate(group,1):
                item=plans[1]['states'][t['block']]
                need(t['input_sha']==item['sha'] and item['parent']==p and int(item['stage'])==i
                     and t['block']==f'{p}_r12_{i}', 'different input')
                near(t['ub'],reference[p,i]['ub'])
                near(t['score'],float(t['bp'])+float(t['copy']))
                v['fixed'].append(ticks(t['score']))
    for h,field in ((fixed,'fixed'),(autonomous,'day')):
        summary=read(h,'summary.json')
        for m,z in summary.items():
            total=sum(sum(values[p][m][field])for p in PARENTS)/FACT
            near(total,z['score' if field=='fixed' else 'dyn_s'])
    return dict(scope=SCOPE,unit='100 ns',proof=proof,parents=values)


def report(x):
    rows=x['parents']
    need(x['scope']==SCOPE and x['unit']=='100 ns'and tuple(rows)==PARENTS,'wrong scope')
    def sha(s):
        return isinstance(s,str) and len(s)==64 and all(c in '0123456789abcdef' for c in s)
    need(len(x['proof'])==8 and all(sha(v)for v in x['proof'].values()),'evidence manifest')
    for p,row in rows.items():
        need(tuple(row)==ARMS,'unmatched arms')
        for m,d in row.items():
            need(d['initial']>=0 and math.isfinite(d['distance']) and d['distance']>0 and
                 len(d['state'])==100 and all(sha(t)for t in d['state']),'incomplete day')
            for k in ['fixed','day']:
                need(len(d[k])==100 and all(type(t)==int and t>0 for t in d[k]),'bad times')
                need(type(d['new_'+k])==int and d['new_'+k]>=0 and
                     (m=='mix' or not d['new_'+k]),'unexpected neural repairs')
    print(x['scope'])
    for scope in (('all',PARENTS), *((p,(p,)) for p in PARENTS)):
        name,which=scope
        print(name,'  fixed_s save   own_day_s save    with_t0_s  distance  same_states_as_A  new_fixed/day')
        for m in ARMS:
            v=[rows[p][m] for p in which]
            def total(field,arm):
                return sum(sum(rows[p][arm][field]) for p in which)/FACT
            f,d=(total(k,m)for k in ('fixed','day'))
            same=sum(a==b for p in which for a,b in zip(rows[p]['A']['state'],rows[p][m]['state']))
            print(m,f'{f:.6f} {1-f/total("fixed","A"):.2%}', f'{d:.6f} {1-d/total("day","A"):.2%}',
                  f'{d+sum(t["initial"]for t in v)/FACT:.6f}',f'{sum(t["distance"]for t in v):.1f}',same,
                  str(sum(t['new_fixed']for t in v))+'/'+str(sum(t['new_day']for t in v)))


def counter(x,check_local):
    """Cold solver on two logged trajectories, not six new cases."""
    archive=HERE/'evidence/counter.csv'
    raw=archive.read_text(encoding='ascii')
    if check_local:
        need(raw==(RUNS/'counter12/pairs.csv').read_text(encoding='ascii'),'changed cold-control evidence')
    need(sha256(raw.encode('ascii')).hexdigest()=='3c8f40c23b19ab3c5d04ef9612210f3e7395132ef965d8e1a506fcbad828fc6a','counter archive')
    rows=list(csv.DictReader(raw.splitlines()))
    need(len(rows)==600,'both paths must have 300 states')
    keys=set()
    for t in rows:
        p,m,i=t['parent'],t['origin'],int(t['stage'])
        need(p in PARENTS and m in ('A','mix') and 1<=i<=100 and
             t['block']==f'{p}_r12_{i}' and (p,m,i) not in keys,'wrong recorded state')
        keys.add((p,m,i))
        q=x['parents'][p][m]
        need(t['state_sha']==q['state'][i-1] and ticks(t['own_s'])==q['day'][i-1] and
             t['status']=='Optimal' and 0<ticks(t['cold_s'])<=45*FACT,'not a matched proven case')
        if m=='A':
            need(t['same_work']=='1' and all(t[k]==t['own_'+k] for k in ('root_it','nodes','exact')),
                 'different cold work on A states')
    print('Diagnostic only. Cold on A states, cold on AI states, and prior AI day (separate timing).')
    for p in ('all',*PARENTS):
        def total(origin,key):
            return sum(ticks(t[key]) for t in rows if t['origin']==origin and p in ('all',t['parent']))/FACT
        a=total('A','cold_s')
        b=total('mix','cold_s')
        c=total('mix','own_s')
        print(p,f'{a:.6f} {b:.6f} {c:.6f}  cold workload time shift {b/a-1:+.2%}',
              f'cross-run saving at AI states {1-c/b:.2%}')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    group=cli.add_mutually_exclusive_group()
    group.add_argument('--export',action='store_true')
    group.add_argument('--check-local',action='store_true')
    cli.add_argument('--counter',action='store_true',help='cold diagnostics on previously realized paths')
    a=cli.parse_args()
    obj=source() if a.export else json.loads(ARCHIVE.read_bytes())
    if a.check_local:
        need(obj==source(),'archive differs from local evidence')
    report(obj)
    if a.counter:counter(obj,a.check_local)
    if a.export:
        with ARCHIVE.open('x',encoding='utf-8')as out:
            print(json.dumps(obj,separators=(',',':'),allow_nan=False),file=out)
