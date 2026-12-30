"""Recompute development and small external panels separately. No solver, network or torch."""
from pathlib import Path
import hashlib, json, statistics, csv, collections, math, sys
HERE=Path(__file__).resolve().parent
SRC=HERE/'src'; E=HERE/'evidence'
def read(p):return json.loads(p.read_bytes())
def rows(p):return list(csv.DictReader(p.read_text(encoding='utf-8-sig').splitlines()))
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def require(b,msg):
    if not b:raise ValueError(msg)
def score(x,y):return 100*(1-y/x) if x else None
def verify(name,info,rr):
    pro={};reps=info['reps'];arms=list(info['arms']);states=set();parent={};t={};order=collections.defaultdict(list)
    bad=set()
    for r in rr:
        n=r['arm'];p=int(r['rep']);i=r['block'];key=(n,p,i)
        require(n in arms and 1<=p<=reps and key not in t,'duplicate or unknown trial')
        require(parent.setdefault(i,(r['parent'],r['sha']))==(r['parent'],r['sha']),'unpaired snapshot')
        states.add(i);order[p,i].append((int(r['position']),n))
        s,b,c,v=[float(r[k]) for k in ('seconds','bp','copy','score45')]
        require(abs(s-b-c)<1e-6 and min(s,b,c)>=0,'stage timer')
        cert=r['status']=='Optimal'
        if cert:
            ub=float(r['ub'])
            require(ub>=0 and abs(ub-pro.setdefault(i,ub))<1e-5 and abs(float(r['lb'])-ub)<.00021,'witness objective')
        elif r['status'] not in ['TimeLimit','NodeLimit','IterationLimit','ResourceLimit']:bad.add(r['status'])
        require(abs(v-(min(s,45.) if cert else 45.))<1e-7,'wrong cap')
        t[key]=v
    for day in info.get('dates',[]):
        if day['end'] in ('Error','Infeasible','NumericalUnresolved'):bad.add(day['end'])
    require(len(states)==info['states'] and len(t)==reps*len(arms)*len(states),'incomplete '+name)
    if reps==2:
        for i in states:
            seq=lambda p:[n for k,n in sorted(order[p,i])]
            require(seq(1)==seq(2)[::-1],'not in reverse order')
    assert all(len(parent[i][1])==64 for i in states)
    parents=sorted({v[0]for v in parent.values()});d={}
    for n in arms:
        d[n]={j:math.fsum(t[n,p,i]for i in states if parent[i][0]==j for p in range(1,reps+1))/reps for j in parents}
    total={n:math.fsum(q.values())for n,q in d.items()}
    if bad:
        print(name,'INVALID',','.join(sorted(bad)),len(states),'states. No speed comparison.')
        return
    a=total['A']
    print(name,len(states),'states x',reps,'reps',len(parents),'parents',len(t),'solves')
    print(' '.join(f'{n} {v:.4f}s ({score(a,v):+.2f}%)'for n,v in total.items()))
    if 'primary' in info:
        cand,rule=info['primary'],info['matched']
        m=total[cand]
        y={j:score(d['A'][j],d[cand][j]) for j in parents}
        loo=[score(a-d['A'][j],m-d[cand][j]) for j in parents if a>d['A'][j]]
        print('  '+cand+' parents improved',sum(x>0 for x in y.values()),'median%',round(statistics.median(y.values()),2),'min drop-one%',round(min(loo),2) if loo else None,
              'vs G%',round(score(total['G'],m),2) if 'G'in arms else None,
              'vs '+rule+'%',round(score(total[rule],m),2),
              'matched share%',round(100*(total[rule]-m)/(a-m),2)if m<a else None)
def main():
    paths=read(HERE/'files.json')
    for n,h in paths.items():
        f=HERE/n
        require(f.resolve().is_relative_to(HERE) and f.is_file() and sha(f)==h,'modified file '+n)
    m=read(E/'plans.json');rr=rows(E/'paired.csv')
    train={r['parent'] for r in rows(HERE.parent/'dvrp-history-v1/parents.csv') if r['split']=='train'}
    a,b=[read(SRC/f) for f in ('path18.txt.json','neutral18.txt.json')]
    for q in (a,b):
        require(set(q['fit_parents'])<=train and all(g['parent']in train for g in q['blocks']),'training overlap')
        require(sha(SRC/'fit18.py')==q['fit_sha'],'training code')
    require(a['blocks']==b['blocks'] and not a['mask_columns'] and len(b['mask_columns'])==12,'history ablation')
    require(all(sha(SRC/f)==q['sha256'] for f,q in [('path18.txt',a),('neutral18.txt',b)]),'weights')
    design=read(SRC/'arms18.json')
    require(design['candidate']=='V' and design['rule']=='R','unexpected primary comparison')
    for k in ['finaldev','smallQ']:
        for arm in ('R','G','M','V'):
            require(m[k]['arms'][arm]==design['arms'][arm],k+' configuration mismatch '+arm)
        for f in ['path18.txt','neutral18.txt']:
            require(m[k]['weights'][f]==sha(SRC/f),k+' model mismatch '+f)
    require(m['finaldev']['exe']==m['smallQ']['exe'],'build mismatch')
    require(len({r['parent'] for r in rr if r['panel']=='smallQ'})==6,'missing pilot parent')
    require(not {r['parent'] for r in rr if r['panel']=='smallQ'} &
            {r['parent'] for r in rr if r['panel']!='smallQ'},'exposed pilot parent')
    require({r['panel'] for r in rr}==set(m) and not {r['parent'] for r in rr}&train,'panel leak')
    for name,info in m.items():verify(name,info,[r for r in rr if r['panel']==name])
    print('Recomputed each panel separately. V is the fixed candidate. The formal holdout is not part of this archive.')
if __name__=='__main__':main()
