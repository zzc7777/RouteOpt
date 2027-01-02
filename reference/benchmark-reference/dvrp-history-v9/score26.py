"""Compare signed v9 fixed-stage tables. Run run26.py ... --verify first.

One input carries one weight even when repeated in reverse order.
Parents are the sampling units for descriptive paired uncertainty.
No filtering on success or on observed time is allowed.
"""
from build26 import f,pr,req,OUT
from collections import defaultdict,Counter
from math import fsum,isfinite
import argparse
import numpy as np


def read(names):
    merged={}
    layout=None
    seen=set()
    methods=None
    for name in names:
        p=OUT/'runs'/pr.checked(name)
        req(p.resolve()==p,'run path')
        meta=f.read(p/'plan.json')
        req(meta['kind']=='fixed' and not meta['trace'] and meta['limit']==45 and
            meta['passes']==2 and meta['development_only'],'expect paired development')
        spec=meta['hashes'],meta['arms']
        if layout is None:layout=spec
        req(layout==spec,'do not pool different builds, weights or arms')
        methods=list(meta['arms'])
        data=f.rows(p/'trials.csv')
        req(len(data)==2*len(methods)*len(meta['states']),'missing trials')
        tmp=defaultdict(dict)
        for t in data:
            block=t['block'];r=meta['states'][block]
            pair=(t['arm'],int(t['pass_id']))
            req(pair not in tmp[block]and t['input_sha']==r['sha']and t['parent']==r['parent']and
                pr.SPLIT[t['parent']]=='val'and int(t['stage'])==r['stage']>0,'unpaired input')
            value=float(t['bp'])+float(t['copy'])
            req(isfinite(value)and value>=0,'invalid clock')
            score=min(value,45.)if t['status']=='Optimal'else 45.
            f.close(score,t['score'],1.e-7)
            tmp[block][pair]=t
        for key,group in tmp.items():
            req(set(group)=={(m,j)for m in methods for j in (1,2)},'incomplete schedule')
            origin=group['A',1]
            req(key not in merged and origin['input_sha']not in seen,'duplicate event')
            seen.add(origin['input_sha'])
            best=[float(t['ub'])for t in group.values()if t['status']=='Optimal']
            if best:req(max(best)-min(best)<=2.e-4,'paired optimum conflict')
            merged[key]=group
        totals=f.read(p/'paired.json')['all']
        for m in methods:
            f.close(totals[m]['score'],fsum(float(r[m,j]['score'])for r in tmp.values()for j in (1,2))/2,1.e-6)
    return merged,methods


def report(names,ai,rule,controls):
    d,arms=read(names)
    req(set(controls)<=set(arms)and {'A',rule}<=set(controls)and ai not in controls and ai in arms,
        'incomplete baseline declaration')
    parents=sorted(set(g['A',1]['parent']for g in d.values()))
    req(set(parents)==set(pr.MAIN),'incomplete development parent mix')
    denom=len(d)
    def table(keys):
        matrix=np.array([[fsum(float(d[b][m,j]['score']) for b in keys
                                 if d[b]['A',1]['parent']==p for j in (1,2))/2. for m in arms]for p in parents])
        return matrix
    X=table(d)
    def cast(Y):
        a,y,z=[Y[...,arms.index(k)]for k in ['A',ai,rule]]
        best=np.min(Y[...,[arms.index(k) for k in controls]],axis=-1)
        return np.stack((100*(1-y/a),100*(1-y/z),best-y, best-y-.5*(a-y)),axis=-1)
    totals=X.sum(axis=0)
    print('Positive stages, paired means',denom,parents,arms,
          'incumbent rule',rule,'control set',controls)
    for j,m in enumerate(arms):
        a=totals[arms.index('A')];money=totals[j]
        pairs=[(g['A',i],g[m,i])for g in d.values()for i in (1,2)]
        lost=sum(t['status']=='Optimal'and v['status']!='Optimal'for t,v in pairs)
        gained=sum(t['status']!='Optimal'and v['status']=='Optimal'for t,v in pairs)
        repeat=[round(100*(1-fsum(float(g[m,i]['score'])for g in d.values())/
                                  fsum(float(g['A',i]['score'])for g in d.values())),2)for i in (1,2)]
        print(m,round(money,5),round(100*(1-money/a),2),'% passes',repeat,'lost gained',lost,gained,
              'proofs',sum(v['status']=='Optimal'for t,v in pairs),'of',len(pairs))
    total=cast(totals)
    omit=cast(totals-X)
    rng=np.random.default_rng(2602)
    boot=cast(X[rng.integers(0,len(X),size=(10000,len(X)))].sum(axis=1))
    print('Savings vs A %, vs match %, vs best control seconds, AI majority margin seconds')
    print('point',np.round(total,5),'omitting one parent',np.round(omit.min(axis=0),4),np.round(omit.max(axis=0),4))
    print('descriptive parent bootstrap',np.round(np.percentile(boot,[2.5,97.5],axis=0),4))
    for p,r in zip(parents,X,strict=True):print(p,'seconds',np.round(r,4),'delta',np.round(cast(r),4))
    for label,pred in [('small',lambda k:int(d[k]['A',1]['n'])<30),
                       ('large',lambda k:int(d[k]['A',1]['n'])>=30)]:
        keys=[k for k in d if pred(k)]
        if keys:
            y=table(keys).sum(0)
            print(label,len(keys),'seconds',np.round(y,4),'delta',np.round(cast(y),4))
    for j in (ai,rule):
        diffs=Counter()
        for k,g in d.items():
            for i in (1,2):
                diffs['different_optimal_routes']+=g['A',i]['signature']!=g[j,i]['signature'] and all(
                    g[m,i]['status']=='Optimal'for m in ('A',j))
                diffs['net']+=int(g[j,i]['net'])
                diffs['active']+=int(g[j,i]['calls'])>0
            diffs['repeated_route_diff']+=g[j,1]['signature']!=g[j,2]['signature']
        print(j,dict(diffs))
    return total


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('runs',nargs='+')
    p.add_argument('--candidate',default='net')
    p.add_argument('--match',default='ref')
    p.add_argument('--controls',nargs='+',default=['A','plan','ref','R'])
    a=p.parse_args()
    report(a.runs,a.candidate,a.match,a.controls)
