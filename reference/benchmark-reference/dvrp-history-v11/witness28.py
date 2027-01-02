"""Verify the actual old-order masks and count differences among submitted columns."""
from common28 import *
import numpy as np
import policy27,export27,cross_witness27,test25,targets28,test28
import queue_witness27 as q
from types import FunctionType
from collections import Counter


def check(key,m,folder,env,t,ref,path):
    if 'HP_INTERVAL28' not in env:
        return cross_witness27.crossed(key,m,folder,env,t,ref,path)
    # First check occurrence provenance, both origins, minimum feasible
    # insertion cost, root budgets and physical routes independent of logits.
    result = q.check(key,m,folder,dict(env,HP_ACTION27='rule'),t,ref,path)
    if not result:
        return
    items,z = export27.view(folder/'orders27.txt',folder/'inputs27.bin')
    y = np.fromfile(folder/'out27.bin',dtype='<f4').reshape(-1,D)
    independent = policy27.predict(policy27.params(Path(env['HP_MODEL27']).read_bytes()),items,z)
    result['maxdiff'] = float(np.max(np.abs(y-independent)))
    req(np.isfinite(y).all() and np.allclose(y,independent,rtol=2.e-4,atol=2.e-4),'graph prediction')
    _,x,starts,cust,depot = test25.projected(path)
    pi,base = targets28.history(path,items,cust)
    ids = {v:i+1 for i,v in enumerate(sorted(cust))}
    origin = {k:i for i,k in enumerate(sorted(starts))}
    req(origin[0]==0,'missing original origin')
    v = [depot]+[cust[i]for i in sorted(cust)]
    dist = np.array([[f.distance(s,r)for r in v]for s in v])
    legs = np.array([[f.distance(starts[k],r)for r in v]for k in sorted(starts)])
    scale = .1*max(1.,dist[0].max()) if m!='zero' else 0.
    offset = 0
    idx = {}
    for p,(_,j,k,order) in enumerate(items):
        old = [ids[h] for h in order]
        idx[j] = (old,origin.get(k,0),base[p],y[offset:offset+len(old)])
        offset += len(old)
    cache = {}
    for row in f.rows(folder/'actions27.csv'):
        j,op,l,r = [int(row[k])for k in ('mother','op','left','right')]
        if op<2:
            continue
        if (j,op) not in cache:
            old,start,bias,scores = idx[j]
            moves = test28.all_edits(old,op%2,ids[x],start,dist,legs,pi,bias,scale,scores)
            cache[j,op] = {(a,b):(v,u) for a,b,v,u in moves}
        moves = cache[j,op]
        req((l,r) in moves,'illegal mask')
        hi = max(v for v,u in moves.values())
        f.close(hi,float(row['value']),2.e-5)
        req(moves[l,r][1] >= max(u for v,u in moves.values())-1.e-5,'wrong mask')
    return result


def used(folder):
    t, = f.rows(folder/'edits25.csv')
    base = int(t['seed_base'])
    seeds = set(q.starters(folder)[base:base+int(t['seed_extra'])])
    offered = {q.pair(r) for r in f.rows(folder/'offered25.csv')}
    owner = {}
    for z in f.rows(folder/'actions27.csv'):
        owner.setdefault(q.pair(z),z)
    return seeds,offered,owner


def replay(home,plan,verify):
    req({'manual','zero','edit','R','A'}<=plan['arms'].keys(),'missing trace control')
    original = q.replay
    FunctionType(original.__code__,dict(original.__globals__,check=check))(home,plan,verify)
    rows = []
    for key in plan['states']:
        def directory(arm):
            p = home/'witness'/key/arm
            return p/f.read(p/'receipt.json')['folder']
        base = directory('manual')
        zero = directory('zero')
        for file in ('actions27.csv','variants25.csv','initial25.txt','offered25.csv'):
            a,b = base/file,zero/file
            req(a.exists()==b.exists() and (not a.exists() or f.sha(a)==f.sha(b)),'zero ablation '+file)
        if not f.rows(base/'actions27.csv'):
            continue
        hs,hp,ha = used(base)
        for m in ('manual','edit'):
            ss,sp,actions = used(directory(m))
            both = ss|sp
            changed = both-(hs|hp)
            co = {q.cover(z) for z in hs|hp}
            def width(z):
                return int(actions[z]['right'])-int(actions[z]['left'])+1 if int(actions[z]['op'])>=2 else 0
            rows.append(dict(key=key,arm=m,init=len(ss),negative=len(sp),
                cut=sum(width(z)>0 for z in both),multi=sum(width(z)>=2 for z in both),
                multi_seed=sum(width(z)>=2 for z in ss),cut_seed=sum(width(z)>0 for z in ss),
                changed_seed=len(ss-hs),changed_later=len(sp-hp),changed_union=len(changed),
                changed_cut=sum(width(z)>0 for z in changed),
                new_coverage=len({q.cover(z)for z in changed}-co)))
    f.publish(home/'difference.csv',f.table(rows),verify)
    for m in ('manual','edit'):
        print(m,{k:sum(t[k]for t in rows if t['arm']==m)
                 for k in rows[0] if k not in ('key','arm')})
