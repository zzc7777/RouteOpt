"""Differentiating a superior repair from simply inheriting a feasible order.

The incumbent at a price is the best keep or insert from ALL previous
orders. Only a genuinely better erasure earns the replacement vote.
A later price transition has the same mass as any earlier transition.
No pricing row, current support or objective is passed into the policy.
"""
from common27 import *
import label27,counter27,export27
from collections import Counter,defaultdict
import numpy as np
import argparse
import time


def source():
    return hashes(['advantage27.py','counter27.py','native27.py', 'export27.py','label27.py'])


def convert(tags,g,action):
    votes=Counter()
    stats=Counter()
    for j,kind in enumerate(tags):
        best=g[:,j,:].max(axis=0)
        use=int(best[1]>best[0]+1.e-5)
        if best[use]<=1.e-5:continue
        idx=np.where(g[:,j,use]>best[use]-1.e-5)[0]
        mat=action[idx,j,use]
        req((mat[:,0]>=2*use).all(),'no usable teacher action')
        if use:
            # Same best attainable price: prefer the smallest change.
            length=mat[:,2]-mat[:,1]
            idx=idx[length==length.min()]
        for i in idx:
            op,l,r=action[i,j,use]
            votes[int(i),int(op),int(l),int(r)]+=1/len(idx)
        stats['usable']+=1
        stats[kind]+=1
        stats[kind+'_replace']+=use
    total=sum(votes.values())
    out=[]
    for key,w in sorted(votes.items()):
        prob=w/total
        out.append([*key,prob])
        stats['op'+str(key[1])]+=prob
        stats['multi']+=prob*int(key[3]>key[2])
    stats['nonempty']=int(bool(out))
    stats['states']=1
    return np.array(out,dtype='<f8').reshape(-1,5),stats


def build(name,graph,verify=False):
    setup()
    start=time.perf_counter()
    out=storage('imitation',name)
    out.mkdir(parents=True,exist_ok=True)
    frozen=source()
    src=label27.source(graph)
    receipt=f.read(OUT/'native'/'done.json')
    cut=receipt['support_end']
    events=Counter()
    mass={'fit':Counter(),'inner':Counter()}
    summary={'fit':defaultdict(Counter),'inner':defaultdict(Counter)}
    raw=bytearray();sizes=[]
    for (case,items,z),row in zip(export27.load(graph),label27.native27.load(),strict=True):
        parent,key,sig,x,_=case
        req((parent,key,sig,x)==tuple(row[k]for k in ('parent','key','sig','x')),'wrong training block')
        part='inner' if parent in INNER else 'fit'
        tags,g,a=counter27.evaluate(case,items,cut[key],events[parent]==0)
        for group,stats in counter27.counts(tags,g,a).items():summary[part][group].update(stats)
        y,stat=convert(tags,g,a)
        events[parent]+=1
        mass[part].update(stat)
        raw.extend(y.tobytes())
        sizes.append([key,len(items),len(y)])
        if len(sizes)%100==0:print(len(sizes),'elapsed',round(time.perf_counter()-start,1),flush=True)
    req(len(sizes)==502 and len(events)==23 and src==label27.source(graph) and frozen==source(),
        'unexpected stage or dependency change')
    f.publish(out/'target.bin',bytes(raw),verify)
    meta=dict(name=name,kind='advantage',graph=graph,source=src,teacher_code=frozen,
              sha=f.digest(raw),sizes=sizes,stats=mass,summary=summary)
    f.publish(out/'done.json',f.encoded(meta),verify)
    label27.read(name)
    for k,s in mass.items():print(k,dict(s))
    print('Digest',meta['sha'],'seconds',time.perf_counter()-start)


def test():
    # A large erasure on a weak parent is not better than storing an
    # equivalent no-op of another order. Same-schema ties share one vote.
    actions=np.array([[[[0,-1,-1],[3,0,0]], [[1,-1,-1],[2,0,0]]],
                      [[[0,-1,-1],[3,0,1]], [[1,-1,-1],[3,1,1]]]])
    g=np.array([[[4.,2.],[0.,5.]],[[1.,4.],[0.,5.]]])
    y,c=convert(['first','exact'],g,actions)
    req(c['op0']==.5 and c['op2']==c['op3']==.25 and c['multi']==0. and
        c['first_replace']==0 and c['exact_replace']==1,'advantage teacher')
    print('Verified counterfactual target, no-op baseline and tied best edits.')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name')
    p.add_argument('--graph',default='visits1')
    p.add_argument('--verify',action='store_true')
    a=p.parse_args()
    test()
    if a.name!='test':
        setup()
        with f.exclusive(OUT):build(a.name,a.graph,a.verify)
