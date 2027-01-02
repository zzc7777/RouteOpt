"""Can complementary old-order edits help the restricted master?

This is an offline pricing oracle over TRAINING rows only. All variants of
each old order are permitted here (even mutually exclusive actions). The
numbers describe the equality LP over these columns, never an online solve.
"""
from common27 import *
import argparse
from collections import Counter,defaultdict
from math import inf
import numpy as np
from scipy.sparse import csr_matrix,vstack
from scipy.optimize import linprog
import export27,counter27,menu27
from credit26 import ordinary,rowids
from exchange26 import projected,checker,repaired
import policy27,response27

TOL=2.e-6


def master(params,path):
    plan,x,starts,cust,depot=projected(path)
    cost=checker(starts,cust,depot)
    basic=ordinary(starts,cust,cost,plan+repaired(cost,plan,x,starts,cust))
    pos={a:i for i,a in enumerate(rowids(starts,cust))}
    core=np.zeros((len(basic),len(pos)))
    for i,((k,q),value) in enumerate(basic):
        if k:core[i,pos[-k]]=1.
        for t in q:core[i,pos[t]]=1.
    spec,c,A=menu27.enumerate_edits(params)
    m=len(c);d=len(pos)
    req(spec.shape==(m,5)and A.shape==(m,d) and np.isfinite(c).all()
        and A.nnz>=2*m,'old route incidence')
    return spec,np.concatenate([c,np.array([v for r,v in basic])]),vstack([A,csr_matrix(core)],format='csr')


def minimum(problem,allow,required=None):
    spec,c,A=problem
    m=len(spec);d=A.shape[1]
    can=np.ones(len(c),dtype=bool)
    can[:m]=allow
    selected=np.zeros(len(c),dtype=bool)
    selected[m:]=True
    rhs=np.ones(d) if required is None else required
    for it in range(200):
        idx=np.flatnonzero(selected)
        r=linprog(c[idx],A_eq=A[idx].T,b_eq=rhs,method='highs-ds')
        req(r.success and np.max(np.abs(r.eqlin.residual))<1.e-5,'restricted equality LP')
        y=r.eqlin.marginals
        rc=c-A@y
        rc[~can]=np.inf
        if rc.min()>=-TOL:
            active=np.where(r.x>1.e-7)[0]
            req(abs(rhs@y-r.fun)<1.e-5 and np.max(np.abs(A[idx[active]].T@r.x[active]-rhs))<1.e-5
                and abs(r.x[active]@c[idx[active]]-r.fun)<1.e-5,'missing LP support')
            new=active[idx[active]<m]
            return r.fun,idx[new],r.x[new],y
        bad=np.flatnonzero(rc < -TOL)
        req(not selected[bad].any(),'negative cost on active column')
        if len(bad)>4*d:bad=bad[np.argpartition(rc[bad],4*d-1)[:4*d]]
        selected[bad]=True
    raise ValueError('no closure in diagnostic LP')


def proposals(spec,items,z,model):
    v=policy27.predict(model,items,z)
    choices=response27.moves(v,items)
    keys=spec[:,:4].astype(np.int64)
    p=keys[:,0]
    valid=(choices[p]==keys[:,None,1:]).all(axis=-1)
    idx=np.where(valid.any(1),valid.argmax(1),4)
    first=np.full(len(items),4,np.int64)
    np.minimum.at(first,p,idx)
    return (idx<4)&(idx==first[p])


def counts(problem,model,items,z):
    spec,c,A=problem
    whole=spec[:,1]<2
    base=minimum(problem,np.zeros(len(spec),bool))[0]
    intact=minimum(problem,whole)[0]
    joint,who,wt,dual=minimum(problem,np.ones(len(spec),bool))
    fixed=proposals(spec,items,z,model)
    direct=minimum(problem,fixed)[0]
    extra=minimum(problem,fixed|whole)[0]
    req(joint<=min(extra,intact,direct,base)+TOL and extra<=min(intact,direct)+TOL,
        'restricted LP regression')
    primary=spec[who]
    conflicting=len({tuple(t[:4])for t in primary})-len(set(primary[:,0]))
    return dict(routes=len(spec),base=base,intact=intact,joint=joint,direct=direct,extra=extra,
        save=base-intact,space=intact-joint,captured=intact-extra,loss=direct-joint,
        useful=int(base>joint+TOL),missing=int(intact>joint+TOL),zero=int(base<=joint+TOL),
        nn_missed=int(direct>joint+TOL),supp=len(who),delete=int((primary[:,1]>=2).sum()),
        with_x=int((primary[:,1]%2==1).sum()),conflicts=conflicting)


def audit(limit,policy):
    setup()
    roots=f.read(OUT/'native'/'done.json')['support_end']
    pars=policy27.params(policy27.check(policy).read_bytes())
    stats=defaultdict(Counter)
    freq=Counter()
    for case,items,z in export27.load('visits1'):
        parent,key=case[:2]
        if parent not in INNER or (limit and freq[parent]>=limit):continue
        freq[parent]+=1
        params,_,path=counter27.frame(case,items,roots[key])
        problem=master(params,path)
        result=counts(problem,pars,items,z)
        result['states']=1
        stats['total'].update(result)
        stats['large' if len(params[4])-1>=30 else 'small'].update(result)
    print('Training diagnostic',dict(freq),policy)
    for k,c in stats.items():
        print(k,{t:round(float(v),5)if isinstance(v,float)else v for t,v in c.items()})


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--limit',type=int,default=4)
    p.add_argument('--policy',default='margin1')
    args=p.parse_args()
    audit(args.limit,args.policy)
