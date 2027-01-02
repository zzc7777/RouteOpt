"""Offline joint edit targets. The solver never reads prices of the new event."""
from common28 import *
import argparse
from collections import defaultdict
from numba import njit
import numpy as np
import counter27, export27, native27


def history(path,items,customers):
    """Reconstruct old prices and descriptor offsets, including coalesced copies."""
    lines = path.read_text('ascii').splitlines()
    n,m,used,total,dual = map(int,lines[0].split()[6:11])
    begin = n+m+2
    pooled = defaultdict(list)
    for i,row in enumerate(lines[begin:begin+used+total]):
        s = row.split()
        ids = tuple(dict.fromkeys(t for t in map(int,s[2 if i<used else 4:]) if t in customers))
        if ids:
            pooled[ids].append((0.,1.) if i<used else (float(s[0]),float(s[1])))
    start = begin+used+total
    duals = {int(a):float(b) for a,b in (s.split() for s in lines[start:start+dual])}
    req(len(pooled)==len(items) and all(q in pooled for _,j,k,q in items),'source projection')
    offset = []
    for _,_,_,q in items:
        v = pooled[q]
        offset.append(-min(r for r,w in v)+20.*max(w for r,w in v)+.01*np.log1p(len(v)))
    pi = np.array([0.]+[duals.get(c,0.) for c in sorted(customers)])
    return pi,np.array(offset)


@njit
def ranges(body,off,pref,x,d,a,pi,base):
    # Legal moves indexed by occurrence, then by the admission bit.
    size = 0
    for h in np.diff(off):
        if h>=2:
            size += h*(h+1)-4
    edits = np.empty((size,4),np.int32)
    energy = np.empty(size,np.float32)
    solo = a[0,x]+d[x,0]
    out = 0
    for p in range(len(pref)):
        q = body[off[p]:off[p+1]]
        m = len(q)
        k = max(pref[p],0)
        for b in (0,1):
            for i in range(m):
                l = q[i-1] if i else 0
                price = length = 0.
                for j in range(i,min(m,i+m-2+b)):
                    prev = q[j-1] if j else 0
                    tail = q[j+1] if j+1<m else 0
                    length += d[prev,q[j]] if prev else a[k,q[j]]
                    price += pi[q[j]]
                    cross = d[l,tail] if l else a[k,tail]
                    if b:
                        cross = (d[l,x] if l else a[k,x])+d[x,tail]-solo
                    energy[out] = base[p]+length+d[q[j],tail]-cross-price
                    edits[out,0] = p
                    edits[out,1] = b
                    edits[out,2] = i
                    edits[out,3] = j
                    out += 1
    assert size==out
    return edits,energy


@njit
def opportunities(body,off,pref,x,v,o,d,a,prices,pairs,edits):
    # The two origins are those returned by the execution routine. The
    # intersection of adjacent negative prices suppresses transient gains.
    u = np.zeros((len(edits),4),np.float32)
    tmp = np.empty(len(v),np.int64)
    for row in range(len(edits)):
        p,b,i,j = edits[row]
        q = body[off[p]:off[p+1]]
        tmp[:i] = q[:i]
        tmp[i:len(q)-j+i-1] = q[j+1:]
        part = tmp[:len(q)-j+i-1]
        k1,k2,dist = counter27.realize(part,x if b else -1,pref[p],v,o,d,a)
        if k1<0:
            continue
        u[row,0] = 1.
        for first,second in pairs:
            r1 = prices[first,x] if b else 0.
            r2 = prices[second,x] if b else 0.
            for c in part:
                r1 += prices[first,c]
                r2 += prices[second,c]
            gain = 0.
            for k in (k1,k2):
                if k>=0:
                    val = min(r1+prices[first,len(v)+k],r2+prices[second,len(v)+k])-dist[k]
                    gain = max(gain,val)
            if gain>1.e-5:
                u[row,1] += gain
                u[row,2] += 1.
            u[row,3] = gain
    return u


def target(case,items,cut,check):
    params,tags,path = counter27.frame(case,items,cut)
    if check:
        counter27.crosscheck(params,path,items)
    body,off,pref,x,v,o,d,a,price,pair = params
    _,_,_,customers,_ = counter27.projected(path)
    pi,base = history(path,items,customers)
    edits,prior = ranges(body,off,pref,x,d,a,pi,base)
    # Offline compute guard. Sample entire choice sets, never individual
    # ends. Membership depends only on old data and on the disclosed event.
    group = 2*edits[:,0]+edits[:,1]
    top = np.full(2*len(items),-np.inf)
    np.maximum.at(top,group,prior)
    k = min(160,2*len(customers)+4)
    use = np.argsort(-top,kind='stable')[:2*k]
    mask = np.isin(group,use)
    edits,prior = edits[mask],prior[mask]
    u = opportunities(*params,edits)
    req(tags[-1]=='exact' and (not len(u) or u[:,3].max()<1.e-4) and
        np.isfinite(u).all() and np.isfinite(prior).all(),'ordinary root not closed')
    scale = .1*max(1.,float(d[:,0].max()))
    return edits,prior,u[:,:3],scale


def provenance():
    return dict(code=source(['common28.py','targets28.py']),
                old=legacy.hashes(['counter27.py','native27.py','export27.py']),
                cases=f.sha(legacy.OUT/'graph/visits1/done.json'),
                teachers=f.sha(legacy.OUT/'native/done.json'))


def run(name):
    setup()
    path = storage('targets',name)
    path.mkdir(parents=True,exist_ok=False)
    info = provenance()
    meta = f.read(legacy.OUT/'native/done.json')
    seen = set()
    proof = {}
    total = live = 0
    for idx,(row,graph) in enumerate(zip(native27.load(),export27.load('visits1'),strict=True)):
        case,items,z = graph
        parent,key,sig,x,_ = case
        req(key==row['key'] and sig==row['sig'] and pr.SPLIT[parent]=='train','mixed input')
        edits,prior,u,scale = target(case,items,meta['support_end'][key],parent not in seen)
        seen.add(parent)
        total += len(edits)
        live += int((u[:,1]>0).sum())
        file = path/(pr.checked(key)+'.npz')
        np.savez(file,edits=edits,prior=prior,u=u,scale=scale)
        proof[key] = f.sha(file)
        if idx%50==0:
            print(idx,key,'intervals',total,'priced',live,flush=True)
    req(info==provenance() and len(proof)==502 and len(seen)==23 and live>0,'incomplete target archive')
    f.publish(path/'done.json',f.encoded(dict(source=info,files=proof,intervals=total,live=live)))
    print('Training only',len(proof),'states',total,'legal edits',live,'positive')


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        run(args.name)
