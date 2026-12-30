"""Paired capped timing and mechanism checks for small fixed-state screens."""
import csv,sys,statistics,json,math
from collections import Counter,defaultdict
from pathlib import Path
def report(data,base='A',paired=True,verbose=True):
    def one(v,k):return float(v[k])
    refs={};pairs=defaultdict(dict);by={};raw=Counter()
    events={}
    for row in data:
        name=row['arm'];q=row['block'];i=int(row['repeat'])
        assert (q,i) not in pairs[name]
        assert row['split'] in ('train','val')
        if row['status']=='Optimal':
            ub=one(row,'ub')
            assert int(row['witness'])==1 and abs(ub-refs.setdefault(q,ub))<1e-5
        t=min(one(row,'seconds'),45) if row['status']=='Optimal' else 45.
        assert abs(one(row,'score45')-t)<1e-7
        pairs[name][(q,i)]=row
        events[q]=row['parent']
    assert base in pairs
    tag=sorted(pairs[base]);blocks=sorted(events);pp=sorted(set(events.values()));sums={}
    assert len(tag)==len(blocks)*max(x[1] for x in tag)
    def agg(arm):
        p=pairs[arm];assert sorted(p)==tag
        def add(k,s=tag):return sum(one(p[e],k) for e in s)/reps
        def times(q):return add('score45',q)
        def opt(q):return sum(p[e]['status']=='Optimal' for e in q)
        sec={q:times([e for e in tag if e[0]==q]) for q in blocks}
        days={j:sum(sec[q] for q in blocks if events[q]==j) for j in pp}
        orders=[sum(one(p[e],'score45') for e in tag if e[1]==i) for i in range(1,reps+1)]
        vals=dict(blocks=len(blocks),parents=len(pp),repeats=reps,optimal=opt(tag),tries=len(tag),score_s=times(tag),seconds=add('seconds'),day=days,states=sec,passes=orders)
        vals.update({k:add(k) for k in ['root','root_lp','lp','exact_s','exact','nodes','simplex','it','hadd','xadd','build','offer','addH','addD','copy','genH','genD','bp','active']})
        vals['heur_s']=add('light_s')+add('heavy_s')
        vals['other_s']=vals['seconds']-vals['lp']-vals['heur_s']-vals['exact_s']
        return vals
    reps=len(tag)//len(blocks)
    for arm in pairs:sums[arm]=agg(arm)
    def pct(a,b):return 100*(1-b/a)
    for arm,v in sorted(sums.items()):
        x=sums[base]
        dp={j:pct(x['day'][j],v['day'][j]) for j in pp}
        v.update(saving=pct(x['score_s'],v['score_s']),parent_saving=dp,median=statistics.median(dp.values()),
                 improved=sum(k>0 for k in dp.values()),wins=sum(v['states'][q]<x['states'][q] for q in blocks),
                 pass_saving=[pct(a,b) for a,b in zip(x['passes'],v['passes'])],
                 min_loo=min(pct(x['score_s']-x['day'][j],v['score_s']-v['day'][j]) for j in pp) if len(pp)>1 else None)
        if verbose:print(arm,'s/saved%/med%/wins/n_opt/LP/X/heur/root/other/build/k/add/nodes/simplex',*[round(w,3) for w in (v['score_s'],v['saving'],v['median'],v['wins'],v['optimal'],v['lp'],v['exact_s'],v['heur_s'],v['root'],v['other_s'],v['build'],v['addH'],v['addD'],v['nodes'],v['simplex'])])
    if paired and 'R' in sums:
        for candidate in ['M','V']:
            if candidate not in sums:continue
            a,r,m=[sums[i]['score_s'] for i in (base,'R',candidate)]
            sums[candidate]['increment_vs_rule']=pct(r,m)
            sums[candidate]['fraction']=(r-m)/(a-m) if a>m else None
    return sums
if __name__=='__main__':
    for name in sys.argv[1:]:
        p=Path(__file__).resolve().parents[4]/'build/hp18-pilot/runs'/name
        with (p/'score.csv').open(encoding='utf8') as f:v=report(csv.DictReader(f))
        (p/'summary18.json').write_text(json.dumps(v,indent=2,allow_nan=False),encoding='utf8')
        for arm,r in sorted(v.items()):
            if arm!='A':print(arm,','.join(x+':'+str(round(z,1)) for x,z in r['parent_saving'].items()),'min-loo',(round(r['min_loo'],1) if r['min_loo'] is not None else None),'passes',*[round(z,1) for z in r['pass_saving']])

