"""Post-hoc sensitivity of the training LP to a particular historical edit.

At equal plain LP value compare the entire optimal dual face, rather than
one solver's prices. Directions are fixed before testing inclusion: the
new customer and the most negative elementary route actually submitted
at each hard exact call in a cold training trace. No production solver,
test state or unpublished customer. No training or online use of probes.
"""
from common27 import *
from collections import Counter,defaultdict
import numpy as np
from scipy.optimize import linprog
import argparse
import counter27,export27,native27,together27

TOL=2.e-6


class Face:
    def __init__(self,problem,allowed,value,support):
        spec,self.cost,self.A=problem
        self.value=value
        self.valid=np.ones(len(self.cost),bool)
        self.valid[:len(spec)]=allowed
        self.use=np.zeros_like(self.valid)
        self.use[len(spec):]=True
        self.use[support]=True
        req(not (self.use&~self.valid).any(),'support outside permitted edits')

    def high(self,q):
        # Max q'y over unrestricted equality-row prices, at the LP optimum.
        # Only separate physically feasible edits allowed in this menu.
        for step in range(300):
            sub=self.A[self.use]
            rhs=self.cost[self.use]
            obj=-q
            res=linprog(obj,A_ub=sub,b_ub=rhs,A_eq=np.ones((1,len(q))),
                        b_eq=[self.value],bounds=(None,None),method='highs-ds')
            if res.status==3:
                if (self.valid&~self.use).any():
                    self.use=self.valid.copy()
                    continue
                return np.inf,None
            req(res.success,'dual face infeasible')
            y=res.x
            violation=self.A@y-self.cost
            bad=np.flatnonzero((violation>TOL)&self.valid)
            if not len(bad):
                # Primal and dual witnesses for the directional maximum.
                w=-res.ineqlin.marginals
                beta=-res.eqlin.marginals[0]
                req(abs(y.sum()-self.value)<1.e-5 and w.min()>-1.e-5 and
                    np.max(np.abs(sub.T@w+beta-q))<1.e-5 and
                    abs(w@rhs+beta*self.value-y@q)<1.e-5,'support witness')
                active=np.flatnonzero(self.use)
                self.proof=(active[w>1.e-7],w[w>1.e-7],float(beta))
                return float(y@q),y
            req(not self.use[bad].any(),'price violation in active set')
            stop=3*len(q)
            if len(bad)>stop:bad=bad[np.argpartition(-violation[bad],stop-1)[:stop]]
            self.use[bad]=True
        raise RuntimeError('diagnostic limit')


def selfcheck():
    # Three customers, units cost 1. Old route (1,2,3) costs 2.
    # Removing 2 gives (1,3) at cost 1, no change of optimum, but
    # the worst reduced cost of that direction rises from -1 to 0.
    from scipy.sparse import csr_matrix
    spec=np.array([[0,0,-1,-1,0],[0,2,1,1,0]])
    problem=spec,np.array([2.,1.,1.,1.,1.]),csr_matrix(
        [[1.,1.,1.],[1.,0.,1.],[1.,0.,0.],[0.,1.,0.],[0.,0.,1.]])
    for ok in (False,True):
        valid=np.array([True,ok])
        v,idx,_,_=together27.minimum(problem,valid)
        face=Face(problem,valid,v,idx)
        val,_=face.high(np.array([1.,0.,1.]))
        low,_=face.high(np.array([0.,-1.,0.]))
        req(abs(v-2)<TOL and abs(val-(1 if ok else 2))<TOL and
            abs(low+(1 if ok else 0))<TOL,'face example')

    # Six unit routes, full route costs 4. Two different deletions
    # constrain (1,2) and (3,4) to 1 each. No single one implies 2.
    target=np.array([1.,1.,1.,1.,0.,0.])
    for expected,price in [('direct',2.),('joint',2.),('single_other',3.)]:
        B=np.array([[1.,1.,1.,1.,1.,1.],[1.,1.,0.,0.,0.,0.],[0.,0.,1.,1.,0.,0.]])
        c=np.array([4.,1.,1.])
        if expected=='direct':
            B=np.vstack((B,target))
            c=np.append(c,2.)
        info=np.zeros((len(B),5),int);info[1:,1]=2
        menu=info,np.r_[c,np.ones(6)],csr_matrix(np.vstack((B,np.eye(6))))
        full=np.ones(len(B),bool)
        old=info[:,1]==0
        v,o,_,_=together27.minimum(menu,old)
        v2,n,_,_=together27.minimum(menu,full)
        left=Face(menu,old,v,o)
        a,y=left.high(target)
        b,_=Face(menu,full,v2,n).high(target)
        req(abs(v-4.)<TOL and abs(v-v2)<TOL and abs(a-4.)<TOL and abs(b-2.)<TOL
            and explanation(menu,left,target,price,b,y)==expected,'wrong exclusion type')




def explanation(problem,old,vec,cost,low,worst):
    """Direct equivalent, one different constraint, or genuinely joint?

    Maintain only edits that cut ALL known counterexamples. A potentially
    sufficient single edit must separate the old violating maximizer.
    Each remaining candidate is tested against the same face plus that
    single constraint. On failure recycle the new violating maximizer to
    reject other single edits. Cap the work and report unknowns honestly.
    """
    spec,c,A=problem
    ids=np.flatnonzero((A@worst>c+1.e-7)&~old.valid)
    req(len(ids)>0,'no separating repair')
    ix=A.indices;ip=A.indptr
    match=np.flatnonzero(vec)
    short=ids[(c[ids]<=cost+TOL)&((ip[ids+1]-ip[ids])==len(match))]
    if any(np.array_equal(ix[ip[j]:ip[j+1]],match)for j in short):
        return 'direct'
    for t in range(50):
        if not len(ids):return 'joint'
        j=ids[(A[ids]@worst-c[ids]).argmax()]
        allow=old.valid[:len(spec)].copy()
        allow[j]=True
        face=Face(problem,allow,old.value,np.flatnonzero(old.use))
        top,y=face.high(vec)
        req(np.isfinite(top)and top>=low-1.e-5,'invalid single-edit maximum')
        if top<=cost+TOL:return 'single_other'
        # The active constraints already satisfied are genuine refutations
        # of sufficiency as long as the probe still has negative cost.
        ids=ids[(A[ids]@y>c[ids]+1.e-7)&(ids!=j)]
    return 'unresolved' if len(ids)else 'joint'


def observe(case,items,record,stop,scope):
    info=Counter(events=1)
    params,_,path=counter27.frame(case,items,stop)
    plan,x,starts,cust,depot=together27.projected(path)
    keys=together27.rowids(starts,cust)
    problem=together27.master(params,path)
    spec,c,A=problem
    all_ok=np.ones(len(spec),bool)
    keep=spec[:,1]<2
    wh,wi,_,_=together27.minimum(problem,keep)
    full,fi,_,_=together27.minimum(problem,all_ok)
    info['objective_gain']=wh-full
    req(wh>=full-TOL,'inclusion')
    if wh>full+TOL:
        info['different']=1
        return info
    info['same']=1
    old=Face(problem,keep,wh,wi)
    new=Face(problem,all_ok,full,fi)
    basis=np.array([float(i==x)for i in keys])
    req(basis.sum()==1 and keys[params[3]-1]==x,'fresh position')
    for sign,label in [(1,'upper'),(-1,'lower')]:
        a,_=old.high(sign*basis)
        b,_=new.high(sign*basis)
        if not (np.isfinite(a)and np.isfinite(b)):
            info['unbounded_'+label]+=1
            continue
        req(a>=b-1.e-5,'price range widened')
        info['width_'+label]+=a-b
        info['x_tighter']=max(info['x_tighter'],int(a>b+TOL))
    seen=set()
    for kind,(level,rows)in zip(scope[:stop],record['calls'][:stop],strict=True):
        if kind!='H'or level!=2:continue
        info['hard']+=1
        if not rows:continue
        k,r,cost,rc=min(rows,key=lambda t:(t[3],t[0],t[1]))
        req(rc<0 and len(set(r))==len(r)>=2,'invalid candidate')
        vec=np.array([float(i in r or (k and i==-k))for i in keys])
        req(vec.sum()==len(r)+int(k!=0),'route mismatch')
        a,y=old.high(vec)
        b,_=new.high(vec)
        if not (np.isfinite(a)and np.isfinite(b)):
            info['unbounded_probe']+=1
            continue
        req(b<=a+1.e-5,'nesting')
        v=max(0.,a-cost);u=max(0.,b-cost)
        info['probes']+=1
        info['possible']+=int(v>TOL)
        info['left']+=int(u>TOL)
        info['smaller']+=int(v>u+TOL)
        info['no_longer_negative']+=int(v>TOL and u<=TOL)
        info['before']+=v;info['after']+=u
        if v>u+TOL:
            req(np.max(A@y-c)>TOL,'no separating repair')
            info['separated']=1
            if u<=TOL:
                info['closed']=1
                why=explanation(problem,old,vec,cost,b,y)
                info[why]+=1
                info[why+'_state']=1
                info['with_x']+=int(x in r)
                signature=k,tuple(sorted(r)),cost
                if signature not in seen:
                    info[why+'_unique']+=1
                    seen.add(signature)
    return info


def audit(replicate=False):
    setup()
    freq=Counter()
    total=Counter()
    native=f.read(OUT/'native/done.json')
    selected=set()
    if replicate:
        # One example per fitting parent at the upper median of n.
        # Use only the number of current visits, no time or outcome.
        schools=defaultdict(list)
        for case,_,z in export27.load('visits1'):
            parent,key=case[:2]
            if parent not in INNER:
                schools[parent].append((round(float(z[0,16])*60),key))
        req(len(schools)==17,'fitting parents')
        selected={sorted(arr)[len(arr)//2][1]for arr in schools.values()}
    for (case,items,_),record in zip(export27.load('visits1'),native27.load(),strict=True):
        parent,key=case[:2]
        req(record['key']==key and record['parent']==parent,'pair mismatch')
        if replicate:
            if key not in selected:continue
        elif parent not in INNER or freq[parent]>=4:continue
        freq[parent]+=1
        z=observe(case,items,record,native['support_end'][key],native['price_scope'][key])
        total.update(z)
        print(key,'diff',round(z['objective_gain'],5),'trials/negative/tighter/none',
              *(z[n]for n in ('probes','possible','smaller','no_longer_negative')),
              'direct/other/joint/open',*(z[n]for n in ('direct','single_other','joint','unresolved')),flush=True)
    req((len(freq),total['events'])==((17,17)if replicate else (6,24)),'incorrect training slice')
    req(sum(total[k]for k in ('direct','single_other','joint','unresolved'))==
        total['no_longer_negative'],'classification totals')
    print('All', {k:round(float(v),6) for k,v in sorted(total.items())})


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--self-test',action='store_true')
    p.add_argument('--fit-check',action='store_true',help='one state per fitting mother, median n')
    a=p.parse_args()
    selfcheck()
    print('Four directional examples passed.')
    if not a.self_test:audit(a.fit_check)
