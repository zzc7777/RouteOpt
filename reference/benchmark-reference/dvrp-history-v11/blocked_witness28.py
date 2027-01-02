"""Recheck every possible insertion and vehicle before reconstructing the graph."""
from types import FunctionType
from math import isfinite
import event_witness28 as base
from common28 import f, req
from exchange26 import checker
import test25


def masks(path,folder,env,t,parents,starts,cust,depot):
    _,x,*_=test25.projected(path)
    cost=checker(starts,cust,depot)
    where=[]
    for i,(_,k,q,_) in enumerate(parents):
        if len(q)<2:continue
        if not any(isfinite(cost(s,q[:j]+(x,)+q[j:]))for j in range(len(q)+1)for s in starts):
            where.append(i)
    active=[parents[i]for i in where]
    subsequences,error=base.masks(path,folder,env,t,active,starts,cust,depot)
    retained=[q for _,_,q,_ in parents]
    for i,body in zip(where,subsequences,strict=True):
        retained[i]=body
    return retained,error


def replay(home,plan,verify):
    req(plan['kernel']=='blocked','wrong diagnostic kernel')
    # Reuse the event trace format, with an independent conditional mask.
    # The trial receipt is still bound to the original on-disk plan SHA.
    check=FunctionType(base.audit.__code__,dict(vars(base),masks=masks))
    trial=FunctionType(base.replay.__code__,dict(vars(base),audit=check))
    trial(home,dict(plan,kernel='event'),verify)
    for r in f.rows(home/'event_cases.csv'):
        req(r['no_direct_any_start']=='1','changed an intact feasible insertion')
