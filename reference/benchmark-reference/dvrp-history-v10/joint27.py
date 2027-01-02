"""Teach OLD-order edits by reoptimizing a small equality LP offline.

Start with elementary service and empty returns. If necessary the common
repaired plan provides feasibility. In each round add the most violated
repair containing each customer/vehicle row. Supervise only actions that
get positive mass after reoptimization, pooled over successive solutions.
All menu rows are feasible ordered actions with a known physical start.
No test event, timed solve or enhanced bound is used as supervision.
"""
from common27 import *
from collections import Counter
import argparse
from numba import njit
from scipy.optimize import linprog
import time
import numpy as np
import counter27,export27,label27,together27


@njit
def nominate(indptr,indices,spec,c,y):
    best=np.full(len(y),-1,np.int64)
    minrc=np.full(len(y),-1.e-5)
    for j in range(len(spec)):
        price=c[j]
        for t in range(indptr[j],indptr[j+1]):price-=y[indices[t]]
        if price>=-1.e-5:continue
        for t in range(indptr[j],indptr[j+1]):
            k=indices[t]
            h=best[k]
            use=price<minrc[k]-1.e-7 or h<0
            if not use and abs(price-minrc[k])<=1.e-7:
                a=(spec[j,2]>=0)*(spec[j,3]-spec[j,2]+1)
                b=(spec[h,2]>=0)*(spec[h,3]-spec[h,2]+1)
                use=a<b
            if use:minrc[k]=price;best[k]=j
    return best


def portfolio(problem,nc):
    spec,c,A=problem
    m,d=len(spec),A.shape[1]
    candidate=np.zeros(len(c),bool)
    candidate[m:]=True
    cnt=Counter(states=1)
    # At the end of A are ordinary routes, empty returns, and the plan.
    # Elementary rows with external vehicles have at most one customer.
    candidate[m:]=np.asarray(A[m:,:nc].sum(1)).ravel()<=1
    votes=Counter()
    for it in range(250):
        idx=np.where(candidate)[0]
        r=linprog(c[idx],A_eq=A[idx].T,b_eq=np.ones(d),method='highs-ds')
        if it==0 and r.status==2:
            candidate[m:]=True
            cnt['start_fallback']+=1
            continue
        req(r.success and np.max(np.abs(r.eqlin.residual))<1.e-5,'failed master')
        dy=r.eqlin.marginals
        selected=idx[(r.x>1.e-7)&(idx<m)]
        x=r.x[(r.x>1.e-7)&(idx<m)]
        if len(selected):
            mass=x.sum()
            actors=set()
            for s,w in zip(spec[selected],x):
                p,op,i,j=map(int,s[:4])
                votes[p,op,i,j]+=float(w/mass)
                actors.add((p,op,i,j))
            cnt['active_rounds']+=1
            cnt['active_edits']+=len(actors)
            cnt['same_parent']+=len(actors)-len({j[0] for j in actors})
        moves=nominate(A.indptr,A.indices,spec,c,dy)
        add=np.unique(moves[moves>=0])
        if not len(add):
            req(np.min(c-A@dy)>=-1.1e-5 and abs(r.fun-dy.sum())<1.e-5,'menu LP gap')
            cnt['final_value']+=float(r.fun)
            break
        req(not candidate[add].any(),'already active')
        candidate[add]=True
        cnt['rounds']+=1;cnt['nominated']+=len(add)
    else:raise RuntimeError('training LP did not close')
    total=sum(votes.values())
    rows=[]
    for (p,op,i,j),w in sorted(votes.items()):
        rows.append([p,op,i,j,w/total])
        cnt['op'+str(op)]+=w/total
        cnt['multi']+=w/total*int(i>=0 and j>i)
    cnt['labels']=len(rows)
    cnt['nonempty']=int(bool(rows))
    cnt['more_than_one']=len(rows)-len({r[0]for r in rows})
    return np.array(rows,dtype='<f8').reshape(-1,5),cnt


def source():
    return hashes(['joint27.py','menu27.py','together27.py','counter27.py','label27.py','export27.py'])


def build(name,graph,verify=False):
    setup()
    pilot=name=='audit'
    code=source();src=label27.source(graph)
    cut=f.read(OUT/'native'/'done.json')['support_end']
    times=time.perf_counter()
    counts={'fit':Counter(),'inner':Counter()}
    content=bytearray();sizes=[];parents=Counter()
    for case,items,_ in export27.load(graph):
        parent,key=case[:2]
        if pilot and (parent not in INNER or parents[parent]>=4):continue
        parents[parent]+=1
        frame,tags,path=counter27.frame(case,items,cut[key])
        problem=together27.master(frame,path)
        result,votes=portfolio(problem,len(frame[4])-1)
        if pilot:
            alt=together27.minimum(problem,np.ones(len(problem[0]),bool))[0]
            votes['check_with_plan']+=int(abs(votes['final_value']-alt)>1.e-4)
        counts['inner' if parent in INNER else 'fit'].update(votes)
        content.extend(result.tobytes())
        sizes.append([key,len(items),len(result)])
        if len(sizes)%50==0:print(len(sizes),'events',round(time.perf_counter()-times,2),'s',flush=True)
        del problem
    req(code==source() and src==label27.source(graph),'teacher changed')
    for k,c in counts.items():print(k,dict(c))
    print('elapsed',time.perf_counter()-times,flush=True)
    if pilot:
        req(len(sizes)==24,'different inner diagnostic')
        return
    req(len(sizes)==502 and len(parents)==23,'different training list')
    p=storage('imitation',name)
    p.mkdir(parents=True,exist_ok=True)
    meta=dict(name=name,kind='joint',graph=graph,source=src,teacher_code=code,sha=f.digest(content),
              sizes=sizes,stats=counts)
    f.publish(p/'target.bin',bytes(content),verify)
    f.publish(p/'done.json',f.encoded(meta),verify)
    label27.read(name)
    print('digest',meta['sha'])


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--graph',default='visits1')
    cli.add_argument('--verify',action='store_true')
    args=cli.parse_args()
    setup()
    with f.exclusive(OUT):build(args.name,args.graph,args.verify)
