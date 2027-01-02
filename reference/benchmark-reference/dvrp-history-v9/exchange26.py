"""Can moving or exchanging old customers supply missing, useful columns?

Only archived uncut training root prices are read. No solver is run.
Here "novel" means absent at equal or lower cost with the same customer
incidence and vehicle coefficient in the complete direct v8 edit library,
the repaired dispatch and ordinary initial columns. The dominance test
applies only to this unbranched, uncut root. Timings belong to a fixed
cold trajectory and are never presented as a predicted speed-up.
"""
import os
import sys
from pathlib import Path
from collections import Counter,defaultdict
from itertools import combinations
from functools import lru_cache
from math import isfinite,inf
import argparse
import json

for var in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS'):
    os.environ[var]='1'
sys.dont_write_bytecode=True
HERE=Path(__file__).resolve().parent
V8=HERE.parent/'dvrp-history-v8'
sys.path.insert(0,str(V8))
import opportunity25 as old
from rankcheck25 import f,req,np,INNER,prior,pr
import rankcheck25
from test25 import projected

OUT=pr.ROOT/'build/hp26'
REPEAT='56e2185457288a2490e9a7567ac69e2698b80fe6c22e4781e115767eb93a853f'
EPS=1.e-5

def signature(r):
    return (r[0],tuple(sorted(r[1])))


def pattern(routes):
    return Counter(v for k,q in routes for v in ((*q,-k) if k else q))


def checker(starts,cust,depot):
    @lru_cache(maxsize=65000)
    def cost(k,q):
        if not k and not q:return 0.
        if k not in starts or len(set(q))!=len(q) or any(i not in cust for i in q):
            raise ValueError('bad route identity')
        try:return round(f.visit(starts[k],q,cust,depot)[0],1)
        except ValueError as error:
            if 'Route infeasible' not in str(error):raise
            return inf
    return cost


def insert(cost,k,q,block):
    best=inf;route=None
    for j in range((len(q)+1) if block else 1):
        p=q[:j]+block+q[j:]
        v=cost(k,p)
        if v<best:best=v;route=(k,p)
    return best,route


def repaired(cost,plan,x,starts,cust):
    # Same order, preferred ties and possible extra depot vehicle as v8.
    req(pattern(plan)==Counter([*(v for v in cust if v!=x),*(-k for k in starts if k)]),
        'unbalanced projection')
    best=inf;ix=-1;route=None
    base=[r for r in plan]
    for j,(k,q) in enumerate([*plan,(0,())]):
        w=cost(k,q)
        req(isfinite(w),'infeasible old plan')
        v,r=insert(cost,k,q,(x,))
        if v-w<best-1.e-8:best=v-w;ix=j;route=r
    req(ix>=0,'cannot serve revealed customer')
    if ix==len(plan):base.append(route)
    else:base[ix]=route
    req(pattern(base)==Counter([*cust,*(-k for k in starts if k)]),'unbalanced starter')
    return base


def gaps(seq,b):
    yield (),seq
    for i in range(len(seq)):
        for size in range(1,min(b,len(seq)-i)+1):
            yield seq[i:i+size],seq[:i]+seq[i+size:]


def actions(base,cost,b=1):
    """Balanced, ordered two-route edits. At least one real customer moves.

    Include an optional unused depot vehicle for split moves. Two fragments
    from the same parent are never exchanged. Do not drop an external return.
    """
    legs=[*base,(0,())]
    seen=set()
    for i,j in combinations(range(len(legs)),2):
        k,a=legs[i];h,d=legs[j]
        total=cost(k,a)+cost(h,d)
        for u,p in gaps(a,b):
            if not u and not d:continue
            for v,q in gaps(d,b):
                if not (u or v):continue
                if not p and not q and k==h:continue
                # When both endpoints simply swap at the same depot there
                # is no new route. All other changes are rechecked.
                c,r=insert(cost,k,p,v)
                if r is None:continue
                w,s=insert(cost,h,q,u)
                if s is None:continue
                out=tuple(sorted(g for g in (r,s) if g!=(0,())))
                if out in seen:continue
                req(pattern(out)==pattern([legs[i],legs[j]]),'pair cover mismatch')
                seen.add(out)
                mode='swap' if u and v else 'move'
                if max(len(u),len(v))>=2:mode='block'
                yield mode,i,j,u,v,out,round(c+w-total,1)


def incidence(routes,d,trace):
    if not routes:return np.empty((0,len(trace)))
    keys=[*d[0],*(-i for i in d[1] if i)]
    pos={a:j for j,a in enumerate(keys)}
    mat=np.zeros((len(routes),len(keys)))
    c=np.empty(len(routes))
    for i,((k,q),val)in enumerate(routes.items()):
        if k:mat[i,pos[-k]]=1
        for j in q:mat[i,pos[j]]=1
        c[i]=val
    prices=np.array([[a[t] if t>0 else b[-t] for t in keys]for _,a,b in trace])
    price=c[:,None]-mat@prices.T
    req(np.isfinite(price).all() and price[:,-1].min()>=-2.e-4,'terminal price violated')
    return price


def train_points():
    # Fitting parents or held-out test cases must not be silently substituted.
    fit=f.read(V8/'models/repeatp/fit.json')
    req(fit['teacher_index']==prior.PIN and fit['model']==REPEAT and
        set(fit['inner'])==INNER and fit['valid_n']==183 and
        f.sha(prior.LAB/'active/manifest.json')==prior.PIN,'unknown teacher or split')
    for key,sig,x,hashes,edits,z in rankcheck25.states(fit):
        parent=key.split('_')[0]
        req(parent in INNER and pr.SPLIT[parent]=='train','not inner training')
        path=prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        req(f.sha(path)==sig,'state input')
        yield parent,key,x,path,hashes,edits,z


def diagnose(item,b):
    parent,key,x,path,hashes,edits,z=item
    a,t,active,hits=old.opportunities(key,hashes,edits,z)
    record=prior.LAB/'teach'/key
    folder=record/f.read(record/'record.json')['folder']
    trace=old.prices(folder/'prices.csv')
    plan,x0,starts,cust,depot=projected(path)
    req(x0==x and len(cust)==int(a['n']) and len(trace)==len(t),'state identity')
    cost=checker(starts,cust,depot)
    base=repaired(cost,plan,x,starts,cust)
    # Keep original feasible multi-stop edits and all ordinary singleton
    # and return columns implicit. The latter are already in the cold RMP.
    direct={}
    for r,v in zip(edits,np.round(z[:,10].astype(float)*200.,1),strict=True):
        k=signature(r)
        direct[k]=min(v,direct.get(k,inf))
    originals=dict((r,cost(*r))for r in base)
    for r,v in originals.items():
        k=signature(r)
        direct[k]=min(v,direct.get(k,inf))
    mask=hits.any(axis=0) | (incidence(originals,(cust,starts),trace)<-EPS).any(axis=0)
    req(not np.any(mask[~active]),'direct solution at proof')
    targets={}
    for line in (folder/'target17.txt').read_text('ascii').splitlines()[1:]:
        w,k,*q=line.split()
        if float(w)>1.e-6 and len(q)>=2 and len(set(q))==len(q):
            r=(int(k),tuple(map(int,q)))
            targets[signature(r)]=cost(*r)
    need={k:v for k,v in targets.items() if v<direct.get(k,inf)-EPS}
    terms=Counter(states=1,stage_s=float(a['seconds']),exact_s=float(a['exact_s']),
                  times=int(active.sum()),positive_s=float(t[active].sum()),
                  direct_hit=int(mask.sum()),missing=int((active&~mask).sum()),
                  missing_s=float(t[active&~mask].sum()),target=len(targets),need=len(need))
    alt=defaultdict(dict);all_routes={}
    for mode,i,j,u,v,out,delta in actions(base,cost,b):
        terms['pairs_'+mode]+=1
        terms['cheaper']+=delta < -EPS
        terms['costneutral']+=abs(delta)<EPS
        for r in out:
            if len(r[1])<2:continue
            sig=signature(r)
            ct=cost(*r)
            if ct>=direct.get(sig,inf)-EPS:continue
            alt[mode][r]=ct
            all_routes[r]=ct
    alt['union']=all_routes
    for name,group in alt.items():
        rr=incidence(group,(cust,starts),trace)
        negative=(rr<-EPS).any(axis=0)
        req(not np.any(negative[~active]),'incorrect negative at proof')
        extra=negative&~mask
        useful={signature(r)for r,v in group.items() if v<=need.get(signature(r),-inf)+EPS}
        prefix=name+'_'
        for k,v in dict(count=len(group),supports=len(useful),tight=int((abs(rr[:,-1])<2.e-4).sum()),
                        hits=int(negative.sum()),call_s=float(t[negative].sum()),
                        exclusive=int(extra.sum()),exclusive_s=float(t[extra].sum()),
                        contributed=int(extra.any())).items():terms[prefix+k]=v
    return terms

def selfcheck():
    starts={0:(0.,0.,0.,6.), 7:(1.,0.,0.,4.)}
    cust={i:(float(i),0.,1.,0.,40.,1.)for i in range(1,6)}
    depot=(0.,0.,50.)
    cost=checker(starts,cust,depot)
    projected_plan=[(7,(1,2)),(0,(4,3))]
    base=repaired(cost,projected_plan,5,starts,cust)
    req(base==[(7,(1,2)),(0,(5,4,3))],'anchor tie policy')
    pairs=list(actions(base,cost,2))
    req({m for m,*z in pairs}=={'move','swap','block'},'missing move class')
    req(any((7,()) in edits for *_,edits,c in pairs),'empty return lost')
    req(any(j==len(base) and len(edits)==2 for _,i,j,u,v,edits,c in pairs),'missing depot split')
    for mode,i,j,u,v,edits,delta in pairs:
        axes=[*base,(0,())]
        req(pattern(edits)==pattern([axes[i],axes[j]]),'unbalanced customers')
        req(all(isfinite(cost(*r))for r in edits),'infeasible')
        req(abs(delta+cost(*axes[i])+cost(*axes[j])-sum(cost(*r)for r in edits))<EPS,'wrong cost')
        for k,q in edits:
            req(not (k==7 and len(q)>4),'capacity')
    req(not isfinite(cost(7,(1,2,3,4,5))),'overload accepted')
    req(signature((1,(2,3)))==signature((1,(3,2)))!=signature((0,(3,2))),'wrong vehicle')
    # Check signed row prices; a zero final vector is dual feasible.
    ys=[(0,{i:3. for i in cust},{7:2.}),(1,{i:0. for i in cust},{7:0.})]
    a=incidence({(7,(1,2)):3.},(cust,starts),ys)
    req(a.tolist()==[[-5.,3.]],'wrong vehicle dual')
    print('Paired moves, no duplication, true cost, capacity, vehicle row and split checks passed.')


def run(b):
    out=defaultdict(Counter)
    for item in train_points():
        n=round(60*float(item[-1][0,34]))
        t=diagnose(item,b)
        for group in ['all','large' if n>=30 else 'short',item[0]]:
            out[group].update(t)
    req(out['all']['states']==183 and out['all']['times']==907,'different teacher sample')
    print('Internal training validation only. No online times. Maximum block length',b)
    for name in ('all','large','short'):
        d=out[name]
        print(name,*[k+'='+format(d[k],'.6g')for k in
            ('states','stage_s','exact_s','times','positive_s','direct_hit','missing','missing_s','target','need')])
        for kind in (['move','swap']+(['block'] if b>=2 else [])+['union']):
            print(kind,d['pairs_'+kind],*[k+'='+format(d[kind+'_'+k],'.6g') for k in
                    ('count','supports','tight','hits','call_s','exclusive','exclusive_s','contributed')])
    for name in sorted(INNER):
        d=out[name];print(name, d['states'], d['union_exclusive'],round(d['union_exclusive_s'],6),d['union_supports'])
    return out


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('selfcheck','audit'))
    parser.add_argument('--block',type=int,choices=(1,2,3),default=1)
    args=parser.parse_args()
    selfcheck()
    if args.action=='audit':
        if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
        run(args.block)
