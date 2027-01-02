"""Inner check of what an edit policy can actually communicate with K slots.

Use the online model's actions and the independent feasible menu. Before
running any timed solver, compare the uncut master available under either
one edit per mother or admissions/emissions open to global competition.
Tie handling is canonicalized by row signature; this is an offline check
of balance, not byte-for-byte emulation of solver initial column order.
"""
from common27 import *
import numpy as np
import export27,counter27,together27,policy27,response27
from collections import Counter,defaultdict
import argparse


def selected(spec,cost,A,v,items,mode,stop):
    keys=spec[:,:4].astype(np.int64)
    p,op=keys[:,0],keys[:,1]
    lens=np.array([len(row[-1]) for row in items])
    ranking=np.add.reduceat(v[:,:4],lens.cumsum()-lens,axis=0)/lens[:,None]
    logits=ranking[p,op]
    moves=response27.moves(v,items)
    match=(moves[p]==keys[:,None,1:]).all(axis=-1)
    order=np.where(match.any(1),match.argmax(1),4)
    use=order<4
    if mode=='single':
        first=np.full(len(items),4,np.int64)
        np.minimum.at(first,p,order)
        use&=(order==first[p])
    elif mode=='uncut':use&=op<2
    else:req(mode=='list','menu action control')
    candidates=np.flatnonzero(use)
    seen={}
    for r in range(len(spec),len(cost)):
        ident=A.indices[A.indptr[r]:A.indptr[r+1]].tobytes()
        seen[ident]=min(seen.get(ident,float('inf')),cost[r])
    choice=np.zeros(len(spec),dtype=bool)
    count=0
    for r in candidates[np.argsort(-logits[candidates],kind='stable')]:
        ident=A.indices[A.indptr[r]:A.indptr[r+1]].tobytes()
        if seen.get(ident,float('inf'))<=cost[r]+1.e-6:continue
        choice[r]=True
        seen[ident]=cost[r]
        count+=1
        if count==stop:break
    return choice


def run(names):
    setup()
    roots=f.read(OUT/'native'/'done.json')['support_end']
    pars={k:policy27.params(policy27.check(k).read_bytes())for k in names}
    groups=defaultdict(Counter)
    freq=Counter()
    for case,items,z in export27.load('visits1'):
        parent,key=case[:2]
        if parent not in INNER or freq[parent]>=4:continue
        freq[parent]+=1
        params,_,path=counter27.frame(case,items,roots[key])
        n=len(params[4])-1
        problem=together27.master(params,path)
        spec,c,A=problem
        base=together27.minimum(problem,np.zeros(len(spec),bool))[0]
        best=together27.minimum(problem,np.ones(len(spec),bool))[0]
        k=min(2*n+4,160)
        for name,model in pars.items():
            v=policy27.predict(model,items,z)
            for mode in ('single','uncut','list'):
                chosen=selected(spec,c,A,v,items,mode,k)
                val=together27.minimum(problem,chosen)[0]
                part=groups[name,mode]
                part.update(dict(count=int(chosen.sum()),cut=int((spec[chosen,1]>=2).sum()),
                        with_x=int((spec[chosen,1]%2==1).sum()),improved=int(base>val+1.e-5),
                        reached=int(best>val-1.e-5),gap=float(val-best),delta=float(base-val)))
        del problem
    req(len(freq)==6 and sum(freq.values())==24,'screen inputs')
    for k,v in groups.items():print(*k,{j:round(t,5)for j,t in v.items()})


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('models',nargs='+')
    run(parser.parse_args().models)
