"""Offline check of priorities at prices that change after an actual edit.

Example: python -B -u gain25.py compare
Only the six *inner* model selection parents from the pinned training split.
No calls to the online B&P solver. This is not an end-to-end latency test.
Every policy starts with the same singletons, empty returns, and retained
plan columns present in the finite bank. Subset LPs use HiGHS. A degenerate
dual need not match the CPLEX pricing log. Never pass target weights online.
"""
import os
for key in ('OMP_NUM_THREADS','OPENBLAS_NUM_THREADS','MKL_NUM_THREADS','NUMEXPR_NUM_THREADS'):
    os.environ[key]='1'
import argparse
from collections import Counter,defaultdict
from pathlib import Path

import numpy as np
import bankteach25 as bank
from bankteach25 import req,f
import rankcheck25 as rank

def priorities(scores,rc,mode):
    if mode=='old':return scores['rule']
    if mode=='price':return -rc
    product=mode.startswith('gain_')
    z=scores[mode[5:] if product else mode].astype(float)
    if product:z=z+np.log(np.maximum(-rc,1.e-30))
    return z


def trajectory(matrix,cost,base,projected,full,usage,edits,scores,policy,budget):
    count=len(edits)
    in_master=np.zeros(count,bool)
    in_master[projected]=True
    out=Counter()
    best=None
    for t in range(5):
        subset=np.r_[np.arange(base),base+np.flatnonzero(in_master)]
        lp=bank._solve(matrix[:,subset],cost[subset],allow_infeasible=True)
        if lp is None:
            req(t==0,'adding columns lost feasibility')
            return None
        value,_,dual,_=lp
        gap=value-full
        req(gap>=-bank.TOL and (best is None or best+bank.TOL>=value),'inconsistent optimal values')
        best=value
        out['gap'+str(t)]=max(0.,gap)
        rc=cost[base:]-matrix[:,base:].T@dual
        req(np.all(rc[in_master]>=-bank.TOL),'negative incumbent')
        contribution=usage*np.maximum(-rc,0.)
        # Full bank optimal lambda and a current dual give this ceiling.
        bound=float(contribution.sum())
        req(gap<=bound*(1.+2.e-6)+matrix.shape[0]*bank.TOL,'violated gap bound')
        eligible=np.flatnonzero((rc<bank.NEG)&~in_master)
        if not len(eligible) or t==4:
            for s in range(t+1,5):out['gap'+str(s)]=max(0.,gap)
            out['at_optimum']=int(gap<=bank.TOL)
            out['no_negative']=int(not len(eligible))
            break
        weights=priorities(scores,rc,policy)
        req(np.isfinite(weights).all(),'invalid score')
        ordered=sorted(eligible,key=lambda j:(-weights[j],-scores['rule'][j] if policy=='price' else 0.,edits[j]))
        selected=ordered[:budget]
        in_master[selected]=True
        out['supplied']+=len(selected)
        if not t:
            out['available_bound']=bound
            out['captured_bound']=float(contribution[selected].sum())
            out['capacity_bound']=float(np.sort(contribution[eligible])[-budget:].sum())
            out['first_count']=len(selected)
    return out


def compare(budgets):
    targets=bank.read_targets(bank.PINS)
    meta=f.read(bank.HOME/'record.json')['cases']
    networks={}
    for name in ('choice1','miss1'):
        fit,predict=rank.load(name)
        bank._check_manifest(fit['manifest'])
        networks[name]=predict
    agg=defaultdict(Counter)
    count=unmatched=empty=0
    for i,key,inner,offset,starts,customers,depot,edits,x in bank._states(inner=True):
        if len(edits)<2:continue
        item=meta[i]
        req(item['key']==key and inner and item['offset']==offset,'different teacher position')
        usage=targets[offset:offset+len(x),0].astype(float)
        a,c,base=bank._matrix(starts,customers,depot,edits,x)
        plan=rank.prior.projected(rank.prior.LAB/'inputs'/(key+'.dat'))[0]
        old={(k,q) for k,q in plan if len(q)>1}
        starter=[j for j,r in enumerate(edits) if r in old]
        unmatched+=len(old)-len(starter)
        scores={'rule':rank.rule(x)}
        for name,model in networks.items():scores[name]=model(x,edits)
        req(np.all(scores['choice1']<=1.e-5),'not log-mass')
        count+=1
        done=set()
        for b in budgets:
            cap=min(160,b*len(customers)+4)
            for mode in ['old','price','choice1','gain_choice1','miss1','gain_miss1']:
                row=trajectory(a,c,base,starter,item['value'],usage,edits,scores,mode,cap)
                done.add(row is not None)
                if row is not None:agg[b,mode].update(row)
        req(len(done)==1,'unequal starts')
        if not done.pop():empty+=1
    req(count==183,'missing training states')
    print('Internal only, eligible stages',count,'infeasible starts',empty,'missing projected plan routes',unmatched)
    print('b method first_count captured_ceiling_pct remaining_gap_pct_1/2/3/4 at_optimum no_negative supplied')
    for k,v in agg.items():
        print(*k,v['first_count'],round(100*v['captured_bound']/v['capacity_bound'],3),
              *[round(100*v['gap'+str(t)]/v['gap0'],3)for t in range(1,5)],
              v['at_optimum'],v['no_negative'],v['supplied'])


def selfcheck():
    # Negative priced alternatives cover the same two stops. Selecting
    # by predicted weight, RC, and their product can all differ.
    s={'rule':np.zeros(3),'pred':np.log([.6,.3,.1])}
    rc=np.array([-3.,-9.,-15.])
    req([int(np.argmax(priorities(s,rc,m))) for m in ['pred','price','gain_pred']]==[0,2,1],'product')
    from scipy.sparse import csc_matrix
    a=csc_matrix(np.array([[1.,0.,1.,1.],[0.,1.,1.,1.]]))
    c=np.array([5.,5.,7.,8.])
    out=trajectory(a,c,2,[],7.,np.array([1.,0.]),[(0,(1,2)),(0,(2,1))],
                   {'rule':np.zeros(2),'pred':np.log([.5,.4])},'gain_pred',1)
    req(out['gap0']==3. and out['gap1']==0. and out['first_count']==1,'subset or ceiling')
    print('Passed product priorities and finite repair LP checks.')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('mode',choices=['selfcheck','compare'])
    cli.add_argument('--budget',type=int,nargs='+',choices=[1,2,4],default=[1,4])
    opt=cli.parse_args()
    if opt.mode=='selfcheck':selfcheck()
    else:compare(list(dict.fromkeys(opt.budget)))
