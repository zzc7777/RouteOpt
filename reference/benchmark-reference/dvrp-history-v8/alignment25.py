"""Retrospective ordered alignment of an inherited action to a current LP.

The only caller that reads solutions uses the 505 pinned training examples.
No solution or oracle value enters the native generator or pricing process.
"""
from collections import defaultdict,Counter
import os
if __name__=='__main__':
    for k in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','NUMEXPR_NUM_THREADS'):
        os.environ[k]='1'
import argparse
import numpy as np
from build25 import pr,f

req=pr.req


def solution(key,hashes):
    from train25 import prior
    home=prior.LAB/'teach'/pr.checked(key)
    meta=f.read(home/'record.json')
    path=home/meta['folder']/'target17.txt'
    req(meta['block']==key and meta['split']=='train' and pr.SPLIT[meta['parent']]=='train'
        and f.sha(path)==hashes['target17.txt']==meta['files']['target17.txt'],
        'unverified training solution')
    active=[]
    for line in path.read_text('ascii').splitlines()[1:]:
        amt,origin,*ids=line.split()
        a=float(amt)
        req(np.isfinite(a) and -1.e-6<=a<=1.000001,'bad target usage')
        if a>1.e-7 and len(ids)>=2:
            active.append((a,int(origin),tuple(map(int,ids))))
    return active


def usage(routes,fresh,active,exact=False):
    """A current route votes for at most one modification of an old order.

    For F_s erase all other customers of a solved current route q, retaining
    exactly s and x in their actual visitation order. The vehicle must match.
    A projection is a training signal only, never a dispatch or new column.
    """
    by_first=defaultdict(list)
    for mass,k,seq in active:
        for v in set(seq)-{fresh}:by_first[k,v].append((mass,seq))
    values=np.zeros(len(routes))
    for j,(k,seq) in enumerate(routes):
        lead=seq[0] if seq[0]!=fresh else seq[1]
        options=by_first.get((k,lead))
        if not options:continue
        keys=set(seq)
        keys.add(fresh)
        for mass,current in options:
            if len(current)<len(seq):continue
            if len(current)==len(seq):
                match=current==seq
            elif exact:continue
            else:
                match=tuple(i for i in current if i in keys)==seq
            if match:values[j]+=mass
    return values


def selfcheck():
    # Three historical orders, a newly disclosed 9, and two vehicles.
    edits=[(0,(1,2)),(1,(1,2)),(1,(1,9,2)),(1,(9,1,2)),
           (1,(2,9,1)),(1,(1,9)),(1,(1,6,9,2))]
    active=[(.6,1,(1,6,9,2)),(.25,0,(1,2)),(.15,1,(2,9,1))]
    np.testing.assert_allclose(usage(edits,9,active),[.25,0,.6,0,.15,.6,.6])
    np.testing.assert_allclose(usage(edits,9,active,True),[.25,0,0,0,.15,0,.6])
    # An x present in q cannot be silently removed. A repeated old stop
    # in q is not an elementary repair of that stop.
    np.testing.assert_allclose(usage(edits,9,[(.5,1,(1,2,1,9,2))]),0.)
    print('Passed event position, vehicle, ordered projection and repeated stop checks.')


def report():
    import bankteach25 as bank
    from train25 import prior
    sets=[Counter(),Counter()]
    data=prior.sources(dual=True)
    for j,key,inner,_,_,_,_,routes,x in bank._states():
        parent,t,_,_,event,hashes=data[j]
        req(key==t and key.startswith(parent+'_'),'misaligned input')
        active=solution(key,hashes)
        hard=usage(routes,event,active,True)
        soft=usage(routes,event,active)
        req(np.all(soft>=hard),'missing full match')
        by=defaultdict(float)
        for s,(_,q)in zip(soft,routes,strict=True):
            if s:by[tuple(i for i in q if i!=event)]+=s
        req(max(by.values(),default=0.)<=1.+1.e-5,'family mass')
        ct=sets[inner]
        ct.update(dict(states=1,rankable=int(len(routes)>=2),full=int((hard>0).sum()),
                       aligned=int((soft>0).sum()),changed=int((soft>hard).sum()),
                       event=int((soft*(x[:,7]>.5)>0).sum()),families=len(by)))
    print('fit',dict(sets[0]),'inner',dict(sets[1]))


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('action',choices=['selfcheck','report'])
    if parser.parse_args().action=='selfcheck':selfcheck()
    else:report()
