"""Training-side counterfactuals on the *same* historical route and price.

Use the original master prices of the cold training trace. This is never
called by the solver. Independent origins and insertion gaps are evaluated
only while making targets, including edits never submitted by that teacher.
The counterfactual is local to fixed prices; it is not an LP or time bound.
"""
from common27 import *
from numba import njit
from credit26 import locate
from exchange26 import projected,checker
import export27,native27
from collections import Counter,defaultdict
import numpy as np
import argparse


@njit
def realize(q,x,chosen,v,o,d,a):
    """Best feasible insertion cost for each start. A negative x means no admission."""
    nk=len(o)
    m=len(q)
    lengths=np.full(nk,np.inf)
    for j in range(m+1 if x>=0 else 1):
        total=0.
        load=0.
        due=v[0,4]
        last=0
        ok=True
        for h in range(m+int(x>=0)-1,-1,-1):
            u=q[h] if x<0 or h<j else (x if h==j else q[h-1])
            length=d[u,last]
            total+=length
            due=min(v[u,4],due-length-v[u,5])
            load+=v[u,2]
            if due<v[u,3]-1.e-8:ok=False;break
            last=u
        if not ok:continue
        for k in range(nk):
            leg=a[k,last]
            if o[k,2]+leg<=due+1.e-8 and o[k,3]+1.e-8>=load:
                lengths[k]=min(lengths[k],round(total+leg,1))
    top=-1;other=-1
    for k in range(nk):
        if not np.isfinite(lengths[k]):continue
        if top<0 or k==chosen or (top!=chosen and lengths[k]<lengths[top]):
            other=top;top=k
        elif other<0 or lengths[k]<lengths[other]:
            other=k
    return top,other,lengths


@njit
def pay(body,offsets,preferred,x,v,o,d,a,prices,pair):
    """For each order/price, the two best children, with/without erasures."""
    mothers=len(preferred)
    nt=len(pair)
    gains=np.zeros((mothers,nt,2),np.float64)
    action=np.full((mothers,nt,2,3),-1,np.int32)
    w=np.empty(len(v),np.int64)
    for p in range(mothers):
        q=body[offsets[p]:offsets[p+1]]
        m=len(q)
        for size in range(m):
            kind=int(size>0)
            for i in range(m-size+1 if size else 1):
                w[:i]=q[:i]
                w[i:m-size]=q[i+size:]
                old=w[:m-size]
                for take in (0,1):
                    if len(old)+take<2:continue
                    k1,k2,lengths=realize(old,x if take else -1,preferred[p],v,o,d,a)
                    if k1<0:continue
                    for t in range(nt):
                        first,second=pair[t]
                        b1=prices[first,x] if take else 0.
                        b2=prices[second,x] if take else 0.
                        for h in old:
                            b1+=prices[first,h];b2+=prices[second,h]
                        g=0.
                        for k in (k1,k2):
                            if k>=0:
                                g=max(g,min(b1+prices[first,len(v)+k],
                                            b2+prices[second,len(v)+k])-lengths[k])
                        if g>gains[p,t,kind]+1.e-5:
                            gains[p,t,kind]=g
                            action[p,t,kind,0]=kind*2+take
                            action[p,t,kind,1]=i if kind else -1
                            action[p,t,kind,2]=i+size-1 if kind else -1
    return gains,action


def frame(case,items,cut):
    parent,key,sig,x,_=case
    path,folder=locate(case)
    plan,fresh,starts,cust,depot=projected(path)
    req(fresh==x and pr.SPLIT[parent]=='train','unexpected event')
    ids=[0,*sorted(cust)]
    index={c:i for i,c in enumerate(ids)}
    cars=sorted(starts)
    origin={c:i for i,c in enumerate(cars)}
    v=np.array([(*depot[:2],0.,0.,depot[2],0.),*(cust[i]for i in ids[1:])],np.float64)
    o=np.array([starts[k]for k in cars],np.float64)
    d=np.array([[f.distance(r,s) for s in v]for r in v],np.float64)
    a=np.array([[f.distance(r,s) for s in v]for r in o],np.float64)
    p=[];tp=[];tag=[]
    # Record the first distinct LP transition through the first exact
    # call as in v8, and all later transitions and hard exact as diagnostics.
    early=True
    for row in f.rows(folder/'prices.csv')[1:cut+1]:
        z=native27.prices(row,cust,starts)
        req(z is not None,'missing LP price before closure')
        y,u=z
        vec=[y.get(i,0.)for i in ids]+[u.get(k,0.)for k in cars]
        if not p or vec!=p[-1]:
            if p:
                tp.append((len(p)-1,len(p)))
                tag.append('first' if early else 'later')
            p.append(vec)
        if row['exact']=='1':
            early=False
            if row['soft']=='0':
                tp.append((len(p)-1,len(p)-1))
                tag.append('exact')
    req(p and tag and tag[-1]=='exact','missing final closure')
    offsets=np.cumsum([0,*[len(r[-1]) for r in items]],dtype=np.int64)
    body=np.array([index[c] for r in items for c in r[-1]],dtype=np.int64)
    preferred=np.array([origin.get(r[2],-1)for r in items],dtype=np.int64)
    return (body,offsets,preferred,index[x],v,o,d,a,np.array(p),np.array(tp)),tag,path


def crosscheck(params,path,items):
    body,off,pref,xx,v,o,d,a,prices,pair=params
    plan,x,starts,cust,depot=projected(path)
    cost=checker(starts,cust,depot)
    cars=sorted(starts)
    for t in np.linspace(0,len(items)-1,min(len(items),4),dtype=int):
        q=items[t][-1]
        for lo,hi in [(0,0),(0,1),(len(q)//2,len(q)//2+1)]:
            old=q[:lo]+q[hi:]
            if not old:continue
            raw=body[off[t]:off[t+1]]
            w=np.concatenate((raw[:lo],raw[hi:]))
            for take in (0,1):
                if len(old)+take<2:continue
                first,second,lengths=realize(w,xx if take else -1,pref[t],v,o,d,a)
                ref=[]
                for idx,k in enumerate(cars):
                    c=(min(cost(k,old[:h]+(x,)+old[h:]) for h in range(len(old)+1))
                       if take else cost(k,old))
                    req(abs(c-lengths[idx])<1.e-6 if np.isfinite(c) else np.isinf(lengths[idx]),
                        'different feasible gap')
                    if np.isfinite(c):ref.append((idx!=pref[t],c,idx))
                req([k for k in (first,second)if k>=0]==[r[2]for r in sorted(ref)[:2]],'different origin')


def evaluate(case,items,cut,verify=False):
    params,tag,path=frame(case,items,cut)
    if verify:crosscheck(params,path,items)
    g,act=pay(*params)
    req(np.isfinite(g).all() and np.min(g)>=0 and np.max(g[:,-1])<1.e-4,
        'positive violation at recorded ordinary root closure')
    req(((g>0)==(act[:,:,:,0]>=0)).all(),'missing action')
    return np.asarray(tag),g,act


def counts(tag,g,act):
    out=defaultdict(Counter)
    for j,kind in enumerate(tag):
        v,w=g[:,j].T
        c=out[kind]
        c['calls']+=1
        c['old_live']+=int(v.max()>0)
        c['any_live']+=int(max(v.max(),w.max())>0)
        c['only_cut']+=int(v.max()==0 and w.max()>0)
        c['cut_better']+=int(w.max()>v.max()+1.e-5)
        c['bounded_gain']+=max(0.,w.max()-v.max())
        c['baseline']+=v.max()
        c['best']+=max(v.max(),w.max())
        c['parents_active']+=int(np.count_nonzero(np.maximum(w,v)>0.))
        c['parents_gain']+=int(np.count_nonzero(w>v+1.e-5))
    return out


def audit(graph,all_inner):
    setup()
    cuts=f.read(OUT/'native'/'done.json')['support_end']
    seq=Counter()
    accum=defaultdict(Counter)
    for case,items,_ in export27.load(graph):
        parent,key=case[:2]
        if parent not in INNER or (not all_inner and seq[parent]>=4):continue
        seq[parent]+=1
        tag,g,act=evaluate(case,items,cuts[key],True)
        for t,c in counts(tag,g,act).items():accum[t].update(c)
    print('Inner observations',dict(seq))
    for t,c in accum.items():print(t,dict(c))


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--graph',default='visits1')
    ap.add_argument('--all-inner',action='store_true')
    a=ap.parse_args()
    audit(a.graph,a.all_inner)
