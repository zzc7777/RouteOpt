"""Describe completed fixed panels only. No solvers, training or policy selection.

Each observation is the mean of the two predeclared scores, not the faster
run. An ex-post minimum is a diagnostic for the recorded actions only.
Use run-ai25.cmd verify PANEL to rebuild the source table from receipts.
"""
from pathlib import Path
import sys
import math
from collections import defaultdict

sys.path.insert(0,str(Path(__file__).resolve().parent.parent/'dvrp-history-v8'))
from cmd25 import checked_lock,home,report_path,ensure
from build25 import f


PANELS={
    'gh':('paired.csv','a2e669088b74b70ba142cb59dbf8dbc6d33dda829b4fe21c6ffd00cb09f5c58a',
          '80bca3adfe7dfee735d1607b77f0c746c5a9a322574e7e188c1cb91254c55928'),
    'windows':('observations.csv','bc11b16c111c374658e550b3974598988632f9c63002a9ffe545dfa3566a6642',
               'd3d95466a5f959d63bdaf0735e482897f434457c8c586f7bd3ceb32114942aca')
}


def describe(name):
    path=home(name)
    protocol,_=checked_lock(path)
    file,raw,check=PANELS[name]
    result=report_path(name,False)
    ensure(f.sha(path/file)==raw and f.sha(result)==check,'changed completed panel')
    report=f.read(result)
    arms=dict(zip('APRN',protocol['arms'],strict=True))
    keys={(m,j)for m in arms.values() for j in (1,2)}
    pairs=defaultdict(dict)
    for t in f.rows(path/file):
        row=pairs[t['block']]
        k=t['arm'],int(t['rep'])
        ensure(k in keys and k not in row and int(t['stage'])>0,'trial identification')
        elapsed=float(t['bp'])+float(t['copy'])
        score=min(45.,elapsed) if t['status']=='Optimal' else 45.
        ensure(math.isfinite(elapsed)and elapsed>=0. and abs(float(t['score45'])-score)<1.e-6,'stage score')
        row[k]=t
    ensure(len(pairs)==report['dynamic_states'],'size')
    for row in pairs.values():
        ensure(row.keys()==keys and len({t['input_sha'] for t in row.values()})==1,'unpaired')
    def mean(row,m,field='score45'):
        return sum(float(row[arms[m],j][field]) for j in (1,2))/2
    data=[{m:mean(row,m)for m in arms} for row in pairs.values()]
    totals={m:math.fsum(d[m] for d in data)for m in arms}
    ensure(all(abs(totals[m]-report['score45_s'][a])<1.e-5 for m,a in arms.items()),'different estimand')
    print(name,len(data),'seconds',totals)
    delta=[d['A']-d['N'] for d in data]
    print('quicker count, gross savings, gross losses',sum(v>0 for v in delta),
        math.fsum(max(0.,v)for v in delta),math.fsum(max(0.,-v)for v in delta))
    for actions in ('AN','APRN'):
        value=math.fsum(min(d[m] for m in actions) for d in data)
        print('retrospective only',actions,value,100*(1-value/totals['A']))
    key=max(pairs,key=lambda k:mean(pairs[k],'N')-mean(pairs[k],'R'))
    for m in ('R','N'):
        print('largest loss vs rule',key,m,'seconds, initial, offered, nodes, exact calls',
              *(mean(pairs[key],m,q)for q in ('score45','seed_extra_edit','offered_edit','nodes','exact')))


def compare_days():
    """Explain cohort composition separately from changing replay to live dispatch."""
    path=home('gh',True)
    master,sha=checked_lock(home('gh'))
    plan=f.read(path/'plan.json')
    summary=f.read(path/'summary.json')
    ensure(plan['fixed_lock']==sha==summary['fixed_lock'] and
           summary['plan']==f.sha(path/'plan.json') and
           f.sha(path/'summary.json')=='306adb2de97a0d6ef5586f0a39acda059111c60162e8fd9ac2f1eb5f3a5fb1f0',
           'different continuous panel')
    arms=list(master['arms'])
    full=set(summary['arms']['A']['common'])
    days=f.rows(path/'days.csv')
    events=f.rows(path/'events.csv')
    idx={(t['parent'],int(t['pass_id']),t['arm'])for t in days}
    expect={(k,j,m)for k in plan['cases']for j in (1,2)for m in arms}
    ensure(len(idx)==len(days)and idx==expect,'day pairing')
    fixed=f.rows(home('gh')/'paired.csv')
    ensure(len(full)==13 and full=={k for k in plan['cases'] if
           all(int(t['complete'])for t in days if t['parent']==k)},'completion subset')
    for k in full:
        ensure(len({float(t['distance']) for t in days if t['parent']==k})==1,'distance change')
    print('common completed',len(full),'of',len(plan['cases']))
    for letter,arm in zip('APRN',arms,strict=True):
        observed=[t for t in days if t['arm']==arm]
        complete=[t for t in observed if t['parent'] in full]
        d=summary['arms'][arm]
        ensure(set(d['common'])==full and len(complete)==2*len(full),'wrong denominator')
        for name in ('dyn_s','total_s','distance'):
            f.close(d[name],math.fsum(float(t[name])for t in complete)/2,1.e-5)
        live=[t for t in events if t['arm']==arm and int(t['stage'])>0]
        seen={(t['parent'],int(t['stage']),int(t['pass_id']))for t in live}
        replay=[t for t in fixed if t['arm']==arm]
        ensure(len(seen)==len(live)==len(replay)and
               seen=={(t['parent'],int(t['stage']),int(t['rep']))for t in replay},'event keys differ')
        def score(t):
            value=float(t['bp'])+float(t['copy'])
            return min(45.,value)if t['status']=='Optimal'else 45.
        fixed_full=math.fsum(score(t)for t in replay if t['parent']in full)/2
        fixed_partial=math.fsum(score(t)for t in replay if t['parent']not in full)/2
        live_all=math.fsum(score(t)for t in live)/2
        print(letter,'fixed common, fixed remainder, live common, live all reached, live with t0 common',
              fixed_full,fixed_partial,d['dyn_s'],live_all,d['total_s'])


if __name__=='__main__':
    for panel in PANELS:describe(panel)
    compare_days()
