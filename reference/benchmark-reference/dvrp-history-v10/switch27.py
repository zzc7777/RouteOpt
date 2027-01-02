"""If an order is rewritten only once, how quickly does that choice age?

Apply the same one-edit budget at each recorded usable LP. For each
historical order, freeze its best edit at the FIRST price for which that
order had any profitable edit (a generous rule), or let it change at
each price. Compare the best available gain and the sum over parents,
including ineligible parents as zero. No incumbent or online dual is
changed and no downstream solve time is imputed.
"""
from common27 import *
import counter27 as t,export27
from collections import Counter,defaultdict
import numpy as np
from numba import njit


@njit
def fixed(body,offsets,preferred,x,v,o,d,a,prices,pair,decisions):
    result=np.zeros((len(preferred),len(pair)))
    for p in range(len(preferred)):
        op,i,j=decisions[p]
        if op<0:continue
        q=body[offsets[p]:offsets[p+1]]
        rem=np.concatenate((q[:i],q[j+1:]))if op>=2 else q
        take=op%2
        k1,k2,c=t.realize(rem,x if take else -1,preferred[p],v,o,d,a)
        for r in range(len(pair)):
            h=pair[r,0]
            val=prices[h,x] if take else 0.
            for stop in rem:val+=prices[h,stop]
            for k in (k1,k2):
                if k>=0:
                    result[p,r]=max(result[p,r],val+prices[h,len(v)+k]-c[k])
    return result


def inspect(case,items,cut):
    pars,tags,_=t.frame(case,items,cut)
    # Each distinct observed price only once, including the closure at zero.
    pars=(*pars[:-1],np.repeat(np.arange(len(pars[-2]))[:,None],2,axis=1))
    x,a=t.pay(*pars)
    use=x.argmax(axis=2);v=x.max(axis=2)
    I,J=np.indices(v.shape)
    change=a[I,J,use]
    first=(v>1.e-5).argmax(axis=1)
    initial=change[np.arange(len(first)),first]
    f0=fixed(*pars,initial)
    req((f0<=v+2.e-5).all(),'missed optimum')
    new=np.any(initial[:,None,:]!=change,axis=2)
    ans=defaultdict(Counter)
    for j in range(v.shape[1]):
        live=v[:,j]>1.e-5
        if not live.any():continue
        b=f0[:,j]
        u=v[:,j]
        a=ans['1'if j==0 else '2-3'if j<=2 else 'later']
        a['obs']+=1
        a['lost_all']+=int(b.max()<=1.e-5)
        a['lost_best']+=int(b.max()+1.e-5<u.max())
        a['best_fixed']+=b.max();a['best_live']+=u.max()
        a['parents']+=int(live.sum())
        a['first_active']+=int((first[live]==j).sum())
        a['change']+=int(new[live,j].sum())
        a['strict_improvement']+=int((u>b+1.e-5).sum())
        a['lost']+=int((b[live]<=1.e-5).sum())
        a['sum_fixed']+=b.sum();a['sum_live']+=u.sum()
    return ans


if __name__=='__main__':
    setup()
    counts=Counter()
    tab=defaultdict(Counter)
    cuts=f.read(OUT/'native/done.json')['support_end']
    for case,items,_ in export27.load('visits1'):
        parent,key=case[:2]
        if parent not in INNER or counts[parent]>=4:continue
        counts[parent]+=1
        for group,row in inspect(case,items,cuts[key]).items():tab[group].update(row)
    print(dict(counts))
    for g,a in tab.items():print(g,{k:round(v,3)for k,v in a.items()})
