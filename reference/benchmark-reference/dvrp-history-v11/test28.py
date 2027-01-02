"""Independent oracle for structured repairs. No solver or network needed."""
from common28 import *
import numpy as np


def all_edits(q, take, x, start, dist, first, pi, offset, scale, y):
    """Interval [i,j] in the old order, not in a proposed new tour."""
    vals = []
    old = (0,*q,0)
    def travel(i,j):
        return dist[i,j] if i else first[start,j]
    for i in range(len(q)):
        for j in range(i,len(q)):
            r = q[:i]+q[j+1:]
            if not r or len(r)+take < 2:
                continue
            segment = old[i:j+3]
            delta = sum(travel(a,b) for a,b in zip(segment,segment[1:]))
            if take:
                delta -= travel(segment[0],x)+dist[x,segment[-1]]-(first[0,x]+dist[x,0])
            else:
                delta -= travel(segment[0],segment[-1])
            prior = np.float32(offset+delta-sum(pi[a] for a in q[i:j+1]))
            h = y[i:j+1,4*take:4*take+4].astype(float)
            effect = sum(h[:,0])+h[0,1]+h[-1,2]+h[0,3]*h[-1,3]
            vals.append((i,j,float(prior),float(prior)+scale*effect))
    return vals


def test():
    import targets28
    rng = np.random.default_rng(28)
    for size in range(1,14):
        for k in range(6):
            q = list(range(1,size+1))
            x = size+1
            c = rng.random((x+1,2))*120
            dist = np.round(np.linalg.norm(c[:,None]-c[None,:],axis=2),1)
            first = np.stack([dist[0],dist[1]])
            pi = rng.random(x+1)*30
            val = np.array([k*.1])
            idx,base = targets28.ranges(np.asarray(q),np.array([0,size]),
                np.array([k%2]),x,dist,first,pi,val)
            y = rng.standard_normal((size,8))
            if k==0:
                y.fill(0)
            scale = max(1.,dist[0].max())*.1
            for b in (0,1):
                cand = all_edits(q,b,x,k%2,dist,first,pi,val[0],scale,y)
                got = [(i,j,v) for (_,a,i,j),v in zip(idx,base) if a==b]
                req(len(got)==len(cand),'legal size')
                if not cand:
                    continue
                req(np.allclose(got,[v[:3]for v in cand],rtol=1.e-6,atol=1.e-6),'geometry')
                if not k:
                    req(all(a==t for _,_,a,t in cand),'zero should recover prior')
    print('Complete set of contiguous edits checked on 78 artificial orders')


if __name__=='__main__':
    test()
