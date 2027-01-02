"""Offline first-owner diagnostics for two blocked1 development states.

Run python collision28.py [bc16|bo15] [--all] in this directory. This rebuilds
both ordered candidate banks without a solver. Ranks are one-based BEFORE
current-price filtering. A quote hash cannot identify the first displaced route.
"""
import argparse
from functools import lru_cache
import math
import os
import sys

sys.dont_write_bytecode = True
os.environ['NUMBA_DISABLE_JIT'] = '1'
from common28 import OUT, f, req
import event_witness28 as w
import numpy as np


CASES = {'bc16':'r109_r16_76', 'bo15':'rc107_r15_84'}


def projection_stats(path, customers):
    """Aggregate before trimming, as in Engine::project. Plan follows pool."""
    lines = path.read_text('ascii').splitlines()
    n, m, used, count = map(int, lines[0].split()[6:10])
    at = n+m+2+used
    raw, size = w.test25.parents(path)
    req(size == count and len(raw) == count+used, 'pool dimensions')
    orders, stats = {}, {}
    for i, route in enumerate(raw):
        q = tuple(dict.fromkeys(v for v in route if v in customers))
        if not q:
            continue
        orders[i] = q
        rc, wt = map(float, lines[at+i].split()[:2]) if i<count else (0., 1.)
        low, high, freq = stats.get(q, (1.e12, 0., 0))
        stats[q] = min(low,rc), max(high,wt), freq+1
    return {i:stats[q] for i,q in orders.items()}


def reconstruct(path, model, rows):
    _, x, starts, cust, depot = w.test25.projected(path)
    cost = w.checker(starts,cust,depot)
    stats = projection_stats(path,cust)

    @lru_cache(maxsize=40000)
    def cars(q, preferred):
        valid = (k for k in starts if math.isfinite(cost(k,q)))
        return sorted(valid,key=lambda k:(k!=preferred,cost(k,q),k))[:2]

    def gaps(q):
        for j in range(len(q)+1):
            yield q[:j]+(x,)+q[j:]

    parents = w.project(path,cust,x,cars)
    active = [j for j,(_,_,q,pref) in enumerate(parents)
              if len(q)>=2 and not any(cars(route,pref) for route in gaps(q))]
    tag = w.tag((i,k,q) for i,k,q,_ in parents)
    req(active and all(int(t['input28'])==tag and int(t['nsource28'])==len(active)
                       for t in rows.values()), 'different input or blocked parents')
    graph = [(parents[j][1],parents[j][2]) for j in active]
    (seq,off,orig,loc,d,leg,prev),ids,src = w.describe(path,graph)
    draft,shift = w.place(seq,off,orig,loc,d,leg)
    y = np.r_[prev,np.zeros(len(src))]
    y[loc] = d[0,loc]+d[loc,0]
    v = np.array([(*depot[:2],0.,0.,depot[2],0.),*(cust[i] for i in ids[1:])])
    z = w.observe(draft,shift,orig,loc,d,leg,prev,y,v,np.array([starts[k] for k in src]))
    groups = [(0,j,s,draft[shift[j]:shift[j+1]]) for j,(s,q) in enumerate(graph)]
    out = w.policy27.predict(w.policy27.params(model.read_bytes()),groups,z)
    flags = iter(out[draft!=loc,0]>=0.)
    retained = {j:tuple(c for c in parents[j][2] if next(flags)) for j in active}
    req(next(flags,None) is None and sum(u!=parents[j][2] for j,u in retained.items())
        ==int(rows['edit']['ncut28']), 'different deletion mask count')

    idx = {c:i for i,c in enumerate(ids)}
    start = {k:i for i,k in enumerate(src)}

    def distance(k,q):
        # Probe accumulates backwards. This order can matter at insertion ties.
        total = 0.
        r = 0
        for c in reversed(q):
            total += d[idx[c],r]
            r = idx[c]
        return float(total+leg[start[k],r])

    def bank(arm):
        emitted = {}
        for j,(i,k,q,pref) in enumerate(parents):
            rc, wt, freq = stats[i]
            base = distance(k,q)

            def emit(s,route,delta,edited):
                value = np.float32(-rc-delta-2*(s!=pref)+.01*math.log1p(freq)+20*wt)
                emitted.setdefault((s,route),(i,float(value),edited))

            if len(q)>=2:
                for s in cars(q,pref):
                    emit(s,q,distance(s,q)-base,False)
            keep = retained.get(j,q) if arm=='edit' else q
            if not keep:
                continue
            valid = (route for route in gaps(keep) if cars(route,pref))
            route = min(valid,key=lambda r:distance(cars(r,pref)[0],r),default=None)
            if route:
                lost = sum(prev[idx[c]] for c in q if c not in keep)
                for s in cars(route,pref):
                    emit(s,route,distance(s,route)-base+lost,q!=keep)
        order = sorted(emitted,key=lambda r:(-emitted[r][1],r))
        digest = w.tag((emitted[r][0],*r) for r in order)
        t = rows[arm]
        req(digest==int(t['bank28']) and len(order)==int(t['kept'])==int(t['variants']),
            'unmatched bank '+arm)
        return {r:(rank,*emitted[r]) for rank,r in enumerate(order,1)}

    return bank('insert'), bank('edit'), {i:q for i,k,q,pref in parents}


def check(name, verbose=False):
    key = CASES[name]
    home = OUT/'runs'/name
    spec = f.read(home/'plan.json')
    desc = spec['states'][key]
    path = OUT/'inputs'/(key+'.dat')
    model = OUT/'mask/blocked1/policy.txt'
    req(spec['kernel']=='blocked' and spec['development_only'] and spec['kind']=='fixed'
        and spec['passes']==2 and desc['split']=='val' and f.sha(path)==desc['sha']
        and spec['hashes'][spec['arms']['edit']['HP_LMODEL28']]==f.sha(model),
        'changed model, state or protocol')
    records = [r for r in f.rows(home/'trials.csv') if r['block']==key and r['arm'] in ('insert','edit')]
    rows = {r['arm']:r for r in records if r['pass_id']=='1'}
    req(len(records)==4 and {(r['arm'],r['pass_id']) for r in records}
        =={(m,p) for m in ('insert','edit') for p in ('1','2')}, 'missing passes')
    fields = 'bank28 input28 nsource28 ncut28 changed28 kept variants quote_tag event28 addH'.split()
    for r in records:
        req(r['status']=='Optimal' and abs(float(r['ub'])-float(rows['insert']['ub']))<1.e-4
            and r['input_sha']==desc['sha'] and all(r[k]==rows[r['arm']][k] for k in fields),
            'different input, proof or second pass')
    req(int(rows['edit']['changed28'])==0 and rows['edit']['quote_tag']!=rows['insert']['quote_tag'],
        'not a zero-submission collision case')
    old,new,orders = reconstruct(path,model,rows)
    req(old.keys()<=new.keys() and all(new[r][3] or
        (r in old and new[r][1:]==old[r][1:]) for r in new), 'unexpected change to direct routes')
    same = [r for r in old if new[r][3]]
    common = [r for r in new if r in old]
    first = next((i for i,(a,b) in enumerate(zip(old,common),1) if a!=b),None)
    req(same and first, 'no reordering among shared keys')
    print(key,'banks verified',len(old),len(new),'new',len(new)-len(old),
          'reassigned',len(same),'scores changed',sum(old[r][2]!=new[r][2] for r in same),
          'first changed common rank',first)
    for arm,r in rows.items():
        seconds = sum(float(t['score']) for t in records if t['arm']==arm)/2
        print(arm,'mean seconds',round(seconds,6),'submitted',r['addH'],'with x',r['event28'],
              'edited owner',r['changed28'],'quote',r['quote_tag'])
    for r in same if verbose else same[:1]:
        print('start',r[0],'route',w.text(r[1]))
        for arm,bank in (('insert',old),('edit',new)):
            rank,i,value,_ = bank[r]
            print(' ',arm,'mother',i,w.text(orders[i]),'value',round(value,5),'rank',rank)


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('run',nargs='?',choices=CASES)
    cli.add_argument('--all',action='store_true',help='show every reassigned route')
    args = cli.parse_args()
    for name in ([args.run] if args.run else CASES):
        check(name,args.all)
