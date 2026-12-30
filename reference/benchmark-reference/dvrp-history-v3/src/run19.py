"""Bounded non-test replays. Use Python -B and unique names for each comparison."""
from pathlib import Path
import os,sys,csv,statistics,random,json,argparse
import psutil
from build19 import root,v2,here
import pilot18 as p,panels18
p.exe=root/'build/hp19/x/b/Release/dvrp_solve.exe'
p.lab=Path(os.environ.get('DP19_OUT',str(root/'build/hp19-pilot')))
def panels():
    g=p.read(here/'panel19.json')
    locked=sum(g.values(),[])
    assert len(set(locked))==len(locked)==18
    prev=sum([p.read(v2/(n+'18.json')) for n in ['mini','check','stress']],[])
    assert set(locked).isdisjoint(prev)
    train=p.read(v2/'train18.json')
    data=[r for r in p.rows(p.old/'labels17/score.csv') if r['block'] in train and r['arm']=='A' and r['kind']=='native']
    assert len(data)==len(train)
    z=random.Random(191229)
    def sample(lo,hi,count,sec):
        out=[r['block'] for r in data if lo<=int(r['n'])<=hi and r['status']=='Optimal' and float(r['seconds'])<=sec]
        return z.sample(sorted(out),count)
    light=sample(3,12,7,.03)+sample(13,19,6,.04)+sample(20,28,5,.085)
    mix=sample(18,26,6,.55)+sample(27,38,7,.60)
    return dict(**g,train=train,tiny=light[:2],light=light,mix=mix,dev=locked[:-3],all18=locked,repeat=p.read(v2/'check18.json'))
def flags(name):
    arms=panels18.fixed()
    if name in arms:return arms[name]
    if name=='E':
        return dict(p.flags('E'),HP_ANCESTOR19='1',HP_ANCHOR18='1')
    if name in ('U','L','H','Y'):
        o=dict(arms['R'],HP_ANCESTOR19='1',HP_ANCHOR18='1',HP_SHIFT19='count',HP_TRIES19='3')
        if name=='H':o.update(HP_MODE18='rank')
        if name in ('U','Y'):
            o.update(HP_MODE18='net',HP_MODEL18=str((here/'ancestor19.txt').resolve(strict=True)))
            if name=='Y':o.pop('HP_SHIFT19');o.pop('HP_TRIES19')
        return o
    if name.startswith('F'):
        return dict(flags(name[1:]),HP_AFTER19='feedback')
    if name.startswith('W'):
        return dict(flags(name[1:]),HP_AFTER19='1')
    if name in ('N','Q','C','T','D'):
        base='A' if name=='D' else ('R' if name in ('C','T') else 'V')
        mode='small' if name=='D' else 'learned' if name in ('N','T') else 'count'
        o=dict(arms[base],HP_SHIFT19=mode,HP_TRIES19='3')
        if mode=='learned':o['HP_HEAD19']=str((here/'policy19.txt').resolve(strict=True))
        return o
    key=name[0];steps=int(name[1:])
    if key not in ['X','P','B','H','Z']:raise ValueError(name)
    base=dict(X='A',P='V',B='R',H='M',Z='V')[key]
    mode='direct' if base=='A' else 'size' if key=='Z' else 'transfer'
    return dict(arms[base],HP_SHIFT19=mode,HP_TRIES19=str(steps))
def launch(label,ids,names,reps,seed=191229):
    dataset=p.states()
    assert all(dataset[k]['group'] in ('train','val') for k in ids)
    assert len(set(dataset[k]['group'] for k in ids))==1
    opts={a:flags(a) for a in names}
    assert len(opts)==len(names)
    h=p.digest(here/'policy19.txt') if any('HP_HEAD19' in v for v in opts.values()) else ''
    p.launch(label,ids,opts,reps,seed)
    if h:
        assert h==p.digest(here/'policy19.txt')
        (p.lab/'runs'/label/'policy19.sha').write_text(h)
def report(label):
    d=p.lab/'runs'/label
    data=p.rows(d/'score.csv')
    plan=p.read(d/'plan.json')
    print('arm/solves/stages shifted/early attempts/rootLP count/first exact ms/early pricing ms/heur ms/lp ms/total ms')
    for a in plan['arms']:
        rr=[r for r in data if r['arm']==a]
        assert len(rr)==len(plan['order'])
        aux=[]
        for r in rr:
            assert r['status']!='Optimal' or r['witness']=='1'
            f=d/r['block']/(a if r['repeat']=='1' else a+'-2')/'shift19.csv'
            if f.exists():
                m,=p.rows(f)
                assert m['stage']==r['stage']
                aux.append(m)
        def val(q,c):return sum(float(r[c]) for r in q)
        print(a,len(rr),sum(int(x['early'])>0 for x in aux),int(val(aux,'early')),int(val(rr,'root_it')),*[round(1000*t,2) for t in (val(rr,'first_exact'),val(aux,'early_s'),val(rr,'light_s')+val(rr,'heavy_s'),val(rr,'lp'),val(rr,'score45'))])
    if 'A' in plan['arms']:
        p.stats(data)
if __name__=='__main__':
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
    ap=argparse.ArgumentParser()
    ap.add_argument('label')
    ap.add_argument('panel',nargs='?',default='tiny')
    ap.add_argument('arms',nargs='?',default='A,X3,P3')
    ap.add_argument('--reps',type=int,choices=(1,2),default=1)
    ap.add_argument('--report',action='store_true')
    ar=ap.parse_args()
    if not ar.report:
        launch(ar.label,panels()[ar.panel],ar.arms.split(','),ar.reps)
    report(ar.label)
