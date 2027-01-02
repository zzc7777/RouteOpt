"""Training data for simultaneous admission and retention on physical old orders."""
from common28 import *
import arrival_build28
from arrival_build28 import guard,PROGRAM
import argparse
import numpy as np
import counter27, export27, test25, live_data28, order_teacher28
from live_data28 import describe, prior
from types import FunctionType
from numba import njit


def dump(root):
    fn = live_data28.dump
    return FunctionType(fn.__code__,dict(fn.__globals__,PROGRAM=PROGRAM))(root)


@njit
def place(seq,off,orig,x,d,leg):
    """Place a virtual observation. It is not a committed insertion."""
    shifted = off+np.arange(len(off))
    draft = np.empty(len(seq)+len(orig),np.int64)
    for p,k in enumerate(orig):
        q = seq[off[p]:off[p+1]]
        best = np.inf
        gap = 0
        for j in range(len(q)+1):
            left = q[j-1] if j else 0
            right = q[j] if j<len(q)else 0
            detour = (d[left,x]if left else leg[k,x])+d[x,right]-(d[left,right]if left else leg[k,right])
            if detour<best-1.e-8:
                best = detour
                gap = j
        b,e = shifted[p:p+2]
        draft[b:b+gap] = q[:gap]
        draft[b+gap] = x
        draft[b+gap+1:e] = q[gap:]
    return draft,shifted


@njit
def observe(seq,off,orig,x,d,leg,prev,y,v,o):
    z = np.zeros((len(seq),36),np.float32)
    D = max(1.,np.max(d[:,0]))
    Q = max(1.,o[0,3])
    for p,k in enumerate(orig):
        s,t = off[p:p+2]
        margin = y[len(d)+k]-d[seq[t-1],0]
        load = 0.
        for j in range(s,t):
            margin += y[seq[j]]-(d[seq[j-1],seq[j]] if j>s else leg[k,seq[j]])
            load += v[seq[j],2]
        time = o[k,2]
        for j in range(s,t):
            u = seq[j]
            l = seq[j-1] if j>s else 0
            h = seq[j+1] if j+1<t else 0
            a,b = d[l,u] if l else leg[k,u], d[u,h]
            saved = a+b-(d[l,h] if l else leg[k,h])
            time += a
            feat = (y[u]/D,prev[u]/D,(y[u]-saved)/D,a/D,b/D,1. if u==x else 0.,
                    d[u,x]/D,(v[u,4]-time)/D,(v[u,3]-time)/D,
                    (o[k,3]-load)/Q,v[u,2]/Q,margin/D)
            time = max(time,v[u,3])+v[u,5]
            for i in range(12):
                z[j,12+i] = max(-5.,min(5.,feat[i]))
                if j>s:z[j-1,24+i] = z[j,12+i]
                if j+1<t:z[j+1,i] = z[j,12+i]
    return z


def source_data():
    return dict(scripts=source(['arrival_data28.py','order_teacher28.py','arrival_build28.py','arrival28.inc',
            'live_data28.py','../dvrp-history-v10/counter27.py','../dvrp-history-v10/export27.py']),
            program=f.sha(PROGRAM),native=f.sha(legacy.OUT/'native/done.json'),manifest=prior.PIN)


def build(name):
    guard()
    root = storage('graphs',name)
    root.mkdir(parents=True,exist_ok=False)
    src = source_data()
    cases,banks = dump(root)
    closure = f.read(legacy.OUT/'native/done.json')['support_end']
    proof = {}
    size = graphs = 0
    for i,(case,items,z)in enumerate(export27.load('visits1')):
        family,key,sig,x = case[:4]
        req(tuple(cases[i][:4])==tuple(case[:4]),'observation mismatch')
        if not banks[i]:
            continue
        params,tags,path = counter27.frame(case,items,closure[key])
        prices,pairs = params[-2:]
        rows = [(k,q)for _,k,q in banks[i]]
        old,_ = test25.parents(path)
        _,fresh,starts,cust,depot = test25.projected(path)
        req(fresh==x and len(rows)==len(set(rows))<=min(160,4*len(cust)+4),'source budget')
        for parent,k,q in banks[i]:
            other = iter(dict.fromkeys(c for c in old[parent] if c in cust and c!=x))
            req(x not in q and len(q)==len(set(q))>=2 and all(c in other for c in q if c!=x),'wrong parent')
            f.visit(starts[k],q,cust,depot)
        state,ids,srcs = describe(path,rows)
        seq,off,orig,loc,d,leg,prev = state
        req(loc==params[3] and np.array_equal(d,params[6]) and np.array_equal(leg,params[7])
            and prev[loc]==0.,'input numbering')
        # Real transitions only. No duplicates from the closure records.
        use = [(a,b)for a,b in pairs if a!=b]
        if not use:continue
        take = np.linspace(0,len(use)-1,min(4,len(use)),dtype=int)
        fields = [[],[],[]]
        v,o = params[4:6]
        draft,shifted = place(seq,off,orig,loc,d,leg)
        def mask(y):
            keep,admit = order_teacher28.teach(seq,off,orig,loc,v,o,d,leg,y)
            res = np.empty(len(draft),np.uint8)
            res[draft!=loc] = keep
            res[draft==loc] = admit
            return res
        for idx in take:
            a,b = use[idx]
            fields[0].append(observe(draft,shifted,orig,loc,d,leg,prev,prices[a],v,o))
            fields[1].append(mask(prices[a]))
            fields[2].append(mask((prices[a]+prices[b])*.5))
        file = root/(pr.checked(key)+'.npz')
        np.savez(file,z=np.asarray(fields[0]),pure=np.asarray(fields[1]),
                 smooth=np.asarray(fields[2]),seq=draft,off=shifted)
        proof[key] = f.sha(file)
        graphs += len(take)
        size += len(draft)*len(take)
        if i%100==0:print('Training',i,key,graphs,size,flush=True)
    req(src==source_data() and len(proof)>450,'incomplete outcome')
    f.publish(root/'done.json',f.encoded(dict(source=src,graphs=graphs,visits=size,files=proof,
         cases=f.sha(root/'cases.json'),bank=f.sha(root/'bank/edits.txt'),input=f.sha(root/'input.dat'))))
    print('States, price graphs, visits',len(proof),graphs,size)


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        build(args.name)
