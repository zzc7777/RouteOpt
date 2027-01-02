"""Training-only decision check: when do the ordered repairs need expansion?

python -B scope25.py extent1
python -B scope25.py selfcheck
python -B scope25.py abstain

All reported timings are time replays of earlier training runs. No deployed
gate is being timed here. The oracle and the probes use no development or
external inputs. Compare to both constant choices and simple cut points.
"""
import os
for k in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','NUMEXPR_NUM_THREADS'):
    os.environ[k]='1'
import argparse, math
from collections import defaultdict
from pathlib import Path
import numpy as np

import bankteach25 as bank
import rankcheck25 as rank
import trainpair25 as pairs
from build25 import OUT, HERE, pr, f

req=pr.req
NAMES=('miss1','choice1')
PAIR=('R0b4p4TR','R5b4p4T')
RIDGE=.05


def routes(name,batch):
    return f'N0b{batch}p4TR_{name}',f'N5b{batch}p4T_{name}'


def inputs(job):
    location=OUT/'training_pairs'/pr.checked(job)
    req(location.resolve()==location,'unexpected training path')
    p=f.read(location/'plan.json')
    states,_=pairs.population()
    req(p['states']==states and p['kind']=='training_pairs' and not p['independent_test'] and
        p['passes']==1 and p['limit']==45,'wrong training sample')
    pairs.run.archive(p['hashes'],True)
    records=defaultdict(dict)
    for z in f.rows(location/'trials.csv'):
        k,m=z['block'],z['arm']
        item=states[k]
        req(z['input_sha']==item['sha'] and z['split']==item['split'] and z['parent']==item['parent']
            and m in p['arms'] and m not in records[k],'changed training pairs')
        value=min(float(z['bp'])+float(z['copy']),45.) if z['status']=='Optimal' else 45.
        req(abs(value-float(z['score']))<1.e-7 and 0<=value<=45,'score accounting')
        records[k][m]=value
    req(records.keys()==states.keys() and all(d.keys()==p['arms'].keys() for d in records.values()),'training coverage')
    cost={m:np.asarray([records[k][m] for k in states]) for m in p['arms']}
    for m,c in cost.items():
        req(abs(float(c.sum())-f.read(location/'summary.json')[m]['score'])<1.e-6,'paired score changed')
    return location,p,cost


def pooled(v,h,order,cap):
    """Input dimensions shared by a threshold rule and a frozen encoder readout."""
    if not len(v):return np.zeros(4+2*rank.H)
    raw=np.asarray([v[0,34],v[0,35],np.log1p(len(v)/cap),np.mean(v[:,8],dtype=np.float64)])
    return np.r_[raw,h.mean(0,dtype=np.float64),h[order[:cap]].mean(0,dtype=np.float64)]


def features(p,name,batches):
    fit,predict=rank.load(name)
    model=Path(p['arms'][routes(name,max(batches))[0]]['HP_MODEL25'])
    req(fit['model']==f.sha(model)==p['hashes'][str(model)],'unpaired policy')
    bank._check_manifest(fit['manifest'])
    lines=model.read_text('ascii').splitlines()
    w=np.fromstring(lines[1],sep=' ',dtype='f').reshape(rank.H,rank.F)
    b=np.fromstring(lines[2],sep=' ',dtype='f')
    result={j:[]for j in batches}
    for i,key,inner,offset,starts,customers,_,edits,x in bank._states():
        entry=p['states'][key]
        req(entry['split']==('inner' if inner else 'fit'),'conflicting partition')
        if len(x):
            h=np.maximum(x@w.T+b,0.)
            s=predict(x,edits)
            req(np.isfinite(s).all(),'bad predictions')
            order=np.asarray(sorted(range(len(s)),key=lambda a:(-s[a],edits[a])))
        else:h=order=None
        for j in batches:
            row=pooled(x,h,order,min(160,j*len(customers)+4))
            result[j].append((key,row))
    arrays={}
    for j,rows in result.items():
        indexed=dict(rows)
        req(indexed.keys()==p['states'].keys(),'changed feature input')
        arrays[j]=np.asarray([indexed[k]for k in p['states']])
    return arrays


def fit_head(features,direct,extended,fit,power=1.):
    """Single logit for extending the same ranked bank. Fit parents only."""
    z=features[fit]
    mu=z.mean(0)
    sigma=np.maximum(z.std(0),1.e-3)
    x=np.column_stack([np.ones(len(z)),(z-mu)/sigma])
    delta=direct[fit]-extended[fit]
    label=(delta>0).astype(float)
    weight=np.abs(delta)**power
    req(weight.sum()>0,'no measured contrast')
    weight/=weight.sum()
    dim=x.shape[1]
    penalty=np.eye(dim)*RIDGE
    penalty[0,0]=RIDGE*.1
    w=np.zeros(dim)
    for _ in range(50):
        s=x@w
        prob=1./(1.+np.exp(-np.clip(s,-40.,40.)))
        g=x.T@(weight*(prob-label))+penalty@w
        h=x.T@((weight*prob*(1.-prob))[:,None]*x)+penalty
        step=np.linalg.solve(h,g)
        w-=step
        if np.linalg.norm(step)<1.e-9:break
    slope=w[1:]/sigma
    result=np.r_[w[0]-mu@slope,slope]
    req(np.isfinite(result).all(),'bad learned cutoff')
    return result


def threshold(features,d,g,fit,dimensions=(0,2,3)):
    """Learn a single interpretable break from fit timings, including constants."""
    options=[(0,-1.,1),(0,-1.,-1)]
    for i in dimensions:
        x=np.unique(features[fit,i])
        # At most 20 candidate cut points per physical statistic.
        if len(x)>21:x=x[np.linspace(0,len(x)-1,21,dtype=int)]
        for limit in (x[1:]+x[:-1])/2.:
            for direction in (1,-1):options.append((i,float(limit),direction))
    def decide(choice):
        j,cut,direction=choice
        return direction*(features[:,j]-cut)>0.
    def value(choice):return float(np.where(decide(choice),g,d)[fit].sum())
    ans=min(options,key=value)
    return ans,decide(ans)


def performance(d,g,features,cold,fit,inner,tag,other=None):
    head=fit_head(features,d,g,fit)
    smooth=fit_head(features,d,g,fit,.5)
    chosen=lambda h:features@h[1:]+h[0]>0.
    r,rule=threshold(features,d,g,fit)
    size,by_n=threshold(features,d,g,fit,(0,))
    policies=dict(direct=np.zeros(len(g),bool),expand=np.ones(len(g),bool),current=by_n,
                  cut=rule,regret=chosen(head),sqrt=chosen(smooth),oracle=g<d)
    print(tag,'cut',r,'size',size)
    for key,mask in [('fit',fit),('inner',inner)]:
        ref=cold[mask].sum()
        for k,c in policies.items():
            t=np.where(c,g,d)[mask].sum()
            if key=='inner' or k in ('cut','regret','oracle'):
                print(key,k,round(float(t),4),round(float(100*(1-t/ref)),2),int(c[mask].sum()),'of',int(mask.sum()))
    if other is not None:
        rr,rg=other
        rrchoice=threshold(features,rr,rg,fit)
        print('R pilot fit threshold',rrchoice[0],'inner sec',round(float(np.where(rrchoice[1],rg,rr)[inner].sum()),4))


def selfcheck():
    x=np.arange(8,dtype=float)[:,None]*np.ones((8,6))*.1
    fit=np.array([i not in (2,5)for i in range(8)])
    d=np.array([1.]*4+[4.]*4)
    g=5.-d
    a=fit_head(x,d,g,fit)
    req(np.array_equal(x@a[1:]+a[0]>0,g<d),'inverted gate')
    _,h=threshold(x,d,g,fit)
    req(np.array_equal(h,g<d),'inverted threshold')
    d[~fit]+=70
    g[~fit]-=1
    req(np.array_equal(a,fit_head(x,d,g,fit)),'inner targets changed weights')
    print('Passed threshold, sign, and unused-inner checks.')


def abstain():
    """How useful is abstention, including leaving one fitting parent out?

    This selects recorded costs for a diagnostic. There is no deployable
    abstention action here. The neural ranking itself was fitted on the fit
    parents. Holding out a parent only holds out its runtime for this head.
    """
    _,p,cost=inputs('extent1')
    fit=np.array([v['split']=='fit' for v in p['states'].values()])
    req(fit.sum()==321 and (~fit).sum()==184,'wrong partition')
    parent=np.array([v['parent'] for v in p['states'].values()])
    x=features(p,'miss1',[4])[4]
    cold,edit=cost['A'],cost['N5b4p4T_miss1']
    performance(cold,edit,x,cold,fit,~fit,'cold vs edit')
    applied=np.zeros(len(x),bool)
    active={method:np.zeros(len(x),bool) for method in ('weighted','sqrt','cut')}
    for group in sorted(set(parent[fit])):
        keep=parent==group
        req(np.all(fit[keep]) and not applied[keep].any(),'parent overlap')
        learn=fit & ~keep
        for method,ex in (('weighted',1.),('sqrt',.5)):
            h=fit_head(x,cold,edit,learn,ex)
            active[method][keep]=x[keep]@h[1:]+h[0]>0
        active['cut'][keep]=threshold(x,cold,edit,learn)[1][keep]
        applied |= keep
    req(np.array_equal(fit,applied),'incomplete validation of time predictor')
    for name,mask in active.items():
        t=float(np.where(mask,edit,cold)[fit].sum())
        print('one fitting parent out',name,'cost %.5f'%t,'cold %.5f'%cold[fit].sum(),
              'edit %.5f'%edit[fit].sum(),'edited',int(mask.sum()))


def main(job):
    if job=='abstain':
        abstain()
        return
    if job=='selfcheck':
        selfcheck()
        return
    location,p,cost=inputs(job)
    train=np.asarray([v['split']=='fit' for v in p['states'].values()])
    req(train.sum()==321 and (~train).sum()==184,'wrong numbers')
    for name in NAMES:
        batches=[j for j in (2,4) if all(m in cost for m in routes(name,j))]
        if not batches:continue
        matrices=features(p,name,batches)
        if set(batches)=={2,4}:
            for depth in (1,0):
                a,b=[routes(name,j)[depth]for j in (2,4)]
                performance(cost[a],cost[b],matrices[4],cost['A'],train,~train,name+' budget 2 vs 4 '+('expanded' if depth else 'direct'))
        for j,x in matrices.items():
            a,b=routes(name,j)
            performance(cost[a],cost[b],x,cost['A'],train,~train,name+' b'+str(j),
                        [cost[m]for m in PAIR] if j==4 else None)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('job')
    main(cli.parse_args().job)
