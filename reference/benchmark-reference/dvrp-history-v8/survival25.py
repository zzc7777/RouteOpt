"""Fit on archived *training* root prices only. Never invoked by a solver.

At the same root, observe the true master prices before consecutive
heuristic calls (including an optional final transition to exact). Edits
still negative after a price change stand a chance of complementing the
native batch. Consecutive negative prices do not certify LP improvement.
"""
import os
import collections
for var in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS'):
    os.environ.setdefault(var,'1')

import numpy as np
from build25 import f,pr
req=pr.req


def _values(raw):
    return {int(i):float(v) for i,v in (j.split('=') for j in raw.split('|') if j)}


def persistence(key,hashes,routes,cost):
    from train25 import prior
    folder=prior.LAB/'teach'/pr.checked(key)
    note=f.read(folder/'record.json')
    path=folder/note['folder']/'prices.csv'
    req(note['block']==key and note['split']=='train' and pr.SPLIT[note['parent']]=='train' and
        f.sha(path)==hashes['prices.csv']==note['files']['prices.csv'],'different training prices')
    prices=[]
    for r in f.rows(path):
        if r['late']!='1':continue
        if r['valid']!='1':break
        y=_values(r['y'])
        y.update({-k:v for k,v in _values(r['u']).items()})
        # Reusing the identical vector for the next heuristic level
        # does not by itself demonstrate a persistent opportunity.
        if not prices or y!=prices[-1]:prices.append(y)
        if r['exact']=='1':break
    if len(prices)<2:return np.empty((len(cost),0),dtype=bool)
    keys=sorted(prices[0])
    positions={k:i for i,k in enumerate(keys)}
    req(all(p.keys()==positions.keys() for p in prices),'price domain changed')
    incidence=np.zeros((len(routes),len(positions)),dtype=np.float64)
    for i,(k,q) in enumerate(routes):
        if k:incidence[i,positions[-k]]=1
        for j in q:incidence[i,positions[j]]=1
    array=np.array([[p[k] for k in keys] for p in prices],dtype=np.float64)
    rc=cost[:,None]-incidence@array.T
    req(np.all(np.isfinite(rc)),'non-finite price')
    negative=rc<-1.e-5
    return negative[:,1:] & negative[:,:-1]


def weights(still):
    """Give each nonempty transition total mass one, split across survivors."""
    n=still.sum(axis=0)
    live=n>0
    if not live.any():return np.zeros(len(still))
    return (still[:,live]/n[live]).mean(axis=1)


def check():
    a=np.array([[1,0,1],[1,0,0],[0,0,1]],dtype=bool)
    np.testing.assert_allclose(weights(a),[.5,.25,.25])
    np.testing.assert_allclose(weights(a[:,1:2]),0)
    np.testing.assert_allclose(weights(a[:,:0]),0)


def diagnostic(names):
    import rankcheck25 as r
    nets={m:r.load(m)for m in names}
    fit=next(iter(nets.values()))[0]
    for meta,_ in nets.values():
        req(all(meta['manifest'][k]==fit['manifest'][k] for k in ('inputs','edits','features')),
            'unequal training templates')
    records=collections.Counter()
    for key,sig,fresh,hashes,edits,x in r.states(fit):
        c=np.round(x[:,10].astype('float64')*200.,1)
        still=persistence(key,hashes,edits,c)
        records['states']+=1
        records['pairs']+=still.shape[1]
        records['nonnull']+=int(still.any(0).sum())
        records['edits']+=int(still.any(1).sum())
        records['active_states']+=int(still.any())
        if not still.any():continue
        raw={'rule':r.rule(x)}
        raw.update({k:fn(x,edits)for k,(_,fn)in nets.items()})
        for rate in (1,2,4):
            limit=min(160,rate*round(60*float(x[0,34]))+4)
            for name,score in raw.items():
                best=sorted(range(len(edits)),key=lambda j:(-score[j],edits[j]))[:limit]
                suffix=name+'/'+str(rate)
                records['hit '+suffix]+=int(still[best].any(0).sum())
                records['mass '+suffix]+=float(weights(still)[best].sum())
    print({k:v for k,v in records.items()if not k.startswith(('mass ','hit '))})
    for name in raw:
        for rate in (1,2,4):
            suffix=name+'/'+str(rate)
            print(suffix,records['hit '+suffix],round(100*records['mass '+suffix]/records['active_states'],2))


if __name__=='__main__':
    import sys
    check()
    if len(sys.argv)>1:diagnostic(sys.argv[1:])
