"""Can a small set of realizable old-route edits constrain cold prices?

Training collection only. The ex-post reference knows the LP support and
the directions at later hard prices. This is never passed to the solver.
Compare every shortlist on its own LP, preserving all ordinary initial
columns and the feasible insertion plan. Count at most one deletion per
(parent, admission bit) and K distinct nonbase routes at the first call.
"""
from common27 import *
from collections import Counter,defaultdict
from scipy.sparse import vstack,csr_matrix
import numpy as np
import face27,menu27,counter27,together27,export27,native27
import policy27,response27
from exchange26 import checker,projected,repaired
from credit26 import rowids,ordinary
TOL=2.e-6


def problem(params,path):
    plan,x,starts,cust,depot=projected(path)
    cost=checker(starts,cust,depot)
    initial=repaired(cost,plan,x,starts,cust)
    basic=ordinary(starts,cust,cost,initial)
    keys=rowids(starts,cust)
    mat=np.array([[float(i in r or (k and i==-k))for i in keys]for (k,r),_ in basic])
    spec,c,A=menu27.enumerate_edits(params)
    master=spec,np.r_[c,np.array([v for r,v in basic])],vstack([A,csr_matrix(mat)],format='csr')
    return master,keys,(x,starts,cust,initial,cost)


def hand(path,items,cust,params):
    """Offline implementation of the direct27 order. Actual prices only from old stage."""
    lns=path.read_text('ascii').splitlines()
    n,m,used,total,dual=map(int,lns[0].split()[6:11])
    pos=n+m+2
    pooled=defaultdict(list)
    for line in lns[pos:pos+used]:
        q=tuple(dict.fromkeys(i for i in map(int,line.split()[2:])if i in cust))
        if q:pooled[q].append((0.,1.))
    pos+=used
    for line in lns[pos:pos+total]:
        s=line.split()
        q=tuple(dict.fromkeys(i for i in map(int,s[4:])if i in cust))
        if q:pooled[q].append((float(s[0]),float(s[1])))
    pos+=total
    pi={int(k):float(v)for k,v in (w.split()for w in lns[pos:pos+dual])}
    body,offsets,pref,x,v,o,d,a,_,_=params
    req(n==len(cust) and len(pooled)==len(items),'source data')
    solo=a[0,x]+d[x,0]
    scores={}
    for p,(_,identity,src,ids)in enumerate(items):
        q=body[offsets[p]:offsets[p+1]]
        m=len(q)
        legs=a[max(0,pref[p])]
        values=pooled[ids]
        base=-min(r for r,w in values)+20.*max(w for r,w in values)+.01*np.log1p(len(values))
        def at(i,j):
            return d[i,j] if i else legs[j]
        def visit(i):
            return q[i]if 0<=i<m else 0
        if m>=2:scores[(p,0,-1,-1)]=float(np.float32(base))
        extra=min(at(visit(i-1),x)+d[x,visit(i)]-at(visit(i-1),visit(i))for i in range(m+1))
        scores[(p,1,-1,-1)]=float(np.float32(base+solo-extra))
        spans={}
        for i in range(m):
            left=visit(i-1)
            paid=cost=0.
            for j in range(i,m):
                if j-i+1>=m:break
                paid+=pi[ids[j]]
                cost+=at(visit(j-1),visit(j))
                end=visit(j+1)
                for b in (0,1):
                    if m-j+i-1+b<2:continue
                    cross=at(left,x)+d[x,end]-solo if b else at(left,end)
                    val=float(np.float32(base+cost+d[q[j],end]-cross-paid))
                    if b not in spans or val>spans[b][0]:spans[b]=(val,i,j)
        for b,(value,i,j)in spans.items():scores[(p,2+b,i,j)]=value
    return scores


def neural(net,items,z):
    v=policy27.predict(net,items,z)
    moves=response27.moves(v,items)
    scores={}
    offset=0
    for p,(_,identity,src,ids)in enumerate(items):
        m=len(ids)
        raw=v[offset:offset+m,:4]
        offset+=m
        rank=(raw/np.float32(m)).sum(axis=0)
        for op,i,j in moves[p]:
            if op>=0:scores[(p,int(op),int(i),int(j))]=float(rank[op])
    return scores


def select(problem,geometry,items,priority,limit):
    # First choose the single highest-priority span per mother and operation.
    # Realize its feasible vehicle choices (at most two). Use the best gap.
    spec,c,A=problem
    x,starts,cust,initial,cost=geometry
    cars=sorted(starts)
    locked=set()
    pick=np.full((4*len(items),2),-2,int)
    for key in sorted(priority,key=lambda u:(-priority[u],u)):
        p,op,i,j=key
        if (p,op)in locked:continue
        locked.add((p,op))
        pick[p*4+op]=(i,j)
    ptr=pick[4*spec[:,0]+spec[:,1]]
    eligible=np.flatnonzero((spec[:,2:4]==ptr).all(axis=1))
    chosen=np.zeros(len(spec),bool)
    if not len(eligible):return chosen
    score=np.array([priority[tuple(spec[r,:4])]for r in eligible])
    ordered=eligible[np.argsort(-score,kind='stable')]
    seen=set(initial)
    count=0
    begin=0
    while begin<len(ordered) and count<limit:
        end=begin+1
        first=ordered[begin]
        while end<len(ordered)and priority[tuple(spec[ordered[end],:4])]==priority[tuple(spec[first,:4])]:
            end+=1
        pool=[]
        for r in ordered[begin:end]:
            p,op,i,j,source=spec[r]
            start=cars[source]
            old=items[p][-1]
            if op>=2:old=old[:i]+old[j+1:]
            if op%2:
                gaps=[old[:h]+(x,)+old[h:]for h in range(len(old)+1)]
                q=min(gaps,key=lambda q:cost(start,q))
            else:q=old
            req(abs(cost(start,q)-c[r])<1.e-5,'invalid shortlist materialization')
            pool.append((start,q,r))
        for k,q,r in sorted(pool):
            if (k,q)in seen:continue
            seen.add((k,q))
            chosen[r]=True
            count+=1
            if count==limit:break
        begin=end
    return chosen

def directions(record,scope,stop,keys):
    for kind,(level,routes)in zip(scope[:stop],record['calls'][:stop],strict=True):
        if level!=2 or kind!='H'or not routes:continue
        k,r,cost,rc=min(routes,key=lambda a:(a[3],a[0],a[1]))
        vec=np.array([float(i in r or (k and i==-k))for i in keys])
        req(rc<0 and vec.sum()==len(r)+int(k!=0),'direction mapping')
        yield vec,cost


def reference(master,probes):
    """Keep an optimal primal support, then add actions in directional witnesses.

    This priority is a constructive offline example, not the optimum at K.
    Projecting it to one span per operation can lose a certificate.
    """
    spec,c,A=master
    value,ix,x,_=together27.minimum(master,np.ones(len(spec),bool))
    face=face27.Face(master,np.ones(len(spec),bool),value,ix)
    votes=Counter()
    for j in ix:votes[tuple(spec[j,:4])]+=1
    closed=[]
    for q,cost in probes:
        a,_=face.high(q)
        if a<=cost+TOL:
            closed.append((q,cost))
            rows,weights,beta=face.proof
            req(np.max(np.abs(A[rows].T@weights+beta-q))<1.e-5 and
                c[rows]@weights+beta*value<=cost+1.e-5,'invalid positive support')
            for j in rows[rows<len(spec)]:votes[tuple(spec[j,:4])]+=1
    return value,votes,closed


def check_shortlist(master,chosen,value,closed):
    subset=np.flatnonzero(chosen)
    spec,c,A=master
    idx=np.r_[subset,np.arange(len(spec),len(c))]
    reduced=(spec[subset],c[idx],A[idx])
    allow=np.ones(len(subset),bool)
    v,ix,_,_=together27.minimum(reduced,allow)
    req(v>=value-1.e-5,'better than full')
    face=face27.Face(reduced,allow,v,ix)
    cert=[i for i,(q,cost)in enumerate(closed)if face.high(q)[0]<=cost+TOL]
    is_exact=abs(value-v)<1.e-5
    return Counter(stages=1,slots=int(chosen.sum()),cut=int((spec[subset,1]>=2).sum()),
                   value_err=v-value,values_equal=int(is_exact),
                   removed=len(cert),at_full_value=len(cert)if is_exact else 0)


def run():
    setup()
    models={k:policy27.params(policy27.check(k).read_bytes())for k in ('conv1','margin1','team1')}
    names=['manual',*models,'reference']
    outcomes=defaultdict(Counter)
    per=defaultdict(Counter)
    totals=Counter()
    meta=f.read(OUT/'native/done.json')
    for (case,items,z),record in zip(export27.load('visits1'),native27.load(),strict=True):
        parent,key=case[:2]
        req(record['parent']==parent and record['key']==key,'pair')
        if parent not in INNER or per[parent]['states']>=4:continue
        per[parent]['states']+=1
        stop=meta['support_end'][key]
        params,_,path=counter27.frame(case,items,stop)
        master,keys,geom=problem(params,path)
        sizes=min(160,2*len(geom[2])+4)
        probes=list(directions(record,meta['price_scope'][key],stop,keys))
        value,script,closed=reference(master,probes)
        totals.update(stages=1,budget=sizes,probes=len(probes),full_closed=len(closed))
        scripts={'manual':hand(path,items,geom[2],params),'reference':script}
        scripts.update({n:neural(net,items,z)for n,net in models.items()})
        summary=[]
        for name in names:
            sel=select(master,geom,items,scripts[name],sizes)
            row=check_shortlist(master,sel,value,closed)
            outcomes[name].update(row)
            per[parent][name]+=row['at_full_value']
            summary.append((row['at_full_value'],round(row['value_err'],2)))
        print(key,len(closed),'of',len(probes),*summary,flush=True)
        del master
    req(len(per)==6 and totals['stages']==24,'sample changed')
    print('24 archived training-validation states.',dict(totals))
    for parent,d in sorted(per.items()):print(parent,*(d[m]for m in names))
    for name in names:print(name,{k:round(float(v),5)for k,v in outcomes[name].items()})


if __name__=='__main__':run()
