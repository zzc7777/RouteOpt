"""Falsification checks on the six internal training families only.

Examine fractional splits and a zero-weight basis exchange. Both checks
are retrospective, and neither surrogate is an online speed estimate.
"""
from exchange26 import np,pr,req,checker,f,signature,insert,pattern,os,INNER
from bank26 import data,candidates,select,optimum
from credit26 import current,locate,ordinary,row,rowids,EPS
from collections import Counter,defaultdict
from math import isfinite
import argparse


def splits(r,x,cost):
    """Two inserted contiguous parts cover r once and the new row twice."""
    k,q=r
    for j in range(1,len(q)):
        for a,b in ([(k,0),(0,k)]if k else [(0,0)]):
            ca,p=insert(cost,a,q[:j],(x,))
            if not isfinite(ca):continue
            cb,s=insert(cost,b,q[j:],(x,))
            if not isfinite(cb):continue
            req(pattern([p,s])==pattern([r])+Counter({x:2}),'invalid split identity')
            yield p,s,.5*(ca+cb-cost(k,q))


def geometry(rows,cost,ids):
    return np.stack([row(*r,ids)for r in rows]),np.asarray([cost(*r)for r in rows])


def fractional(plan,x,cost,starts,orders,ids,initial,base,target):
    def solve(routes):
        return optimum(*geometry(routes,cost,ids))
    old=sum(cost(*r)for r in plan)
    direct=base-old
    pair=direct
    for r in plan:
        for a,b,d in splits(r,x,cost):
            pair=min(pair,d)
    req(old+pair>=target-.0002,'inconsistent fractional cover')
    stored={};left={};right={}
    def offer(bank,r):
        key=signature(r)
        if key not in bank or cost(*r)<cost(*bank[key]):bank[key]=r
    count=0
    for q in orders:
        if len(q)<2:continue
        for k in starts:
            r=(k,q)
            if not isfinite(cost(*r)):continue
            offer(stored,r)
            for a,b,d in splits(r,x,cost):
                count+=1
                offer(left,a);offer(right,b)
    z0=solve(initial)
    before=set(initial)|set(stored.values())
    full=before|set(left.values())|set(right.values())
    z1=solve(sorted(before));z2=solve(sorted(full))
    req(z0<=base+.0002 and z1<=z0+.0002 and z2<=z1+.0002 and target<=z2+.0002 and
        z2<=old+pair+.0002,'bad restricted bounds')
    joint=0.
    if z2<z1-1.e-4:
        a=solve(sorted(before|set(left.values())));b=solve(sorted(before|set(right.values())))
        joint=min(a,b)-z2
        req(-.0002<=joint<=z1-z2+.0002,'subset of splits')
    return dict(pairs=count,existing=len(before),extra=len(full)-len(before),cut_best=direct-pair,
                initial_gap=z0-target,old_gap=z1-target,split_gap=z2-target,
                whole=z1-z2,each_side_missing=joint)


def native(plan,ordinary,ids):
    # Real v8 order. The plan is accepted first, external direct returns
    # next, then each customer on the depot and on each external vehicle.
    basis={}
    accepted=[]
    for k,q in plan+ordinary:
        bits=sum(1<<ids[i]for i in q)+(1<<ids[-k]if k else 0)
        while bits:
            j=bits.bit_length()-1
            if j not in basis:
                basis[j]=bits;accepted.append((k,q));break
            bits^=basis[j]
        if len(accepted)==len(ids):break
    req(accepted[:len(plan)]==plan,'lost plan')
    return accepted


def exchanges(active,columns,unit,chosen,ids,cost,value,base,lb):
    out=Counter(base_opt=int(base-lb<1.e-4))
    keep=native(active,unit,ids)
    if len(keep)!=len(ids):return out
    out['full_rank']=1
    H,c=geometry(columns,cost,ids)
    B,b=geometry(keep,cost,ids)
    inverse=np.linalg.inv(B)
    y=inverse@b
    req(abs(y.sum()-base)<1.e-5 and np.max(abs(B@y-b))<EPS,'basis solve')
    d=H@inverse
    slack=c-H@y
    r=y-value
    previous=float(np.linalg.norm(r))
    best=previous
    if slack.min()>=-EPS:out['native_feasible']=1
    if not out['base_opt']or not chosen or len(active)==len(ids):return out
    out['eligible']=1
    # For a fixed leaving row the admissible displacements form an interval.
    # Test all entering repairs on that line without enumerating all triples.
    loc={q:j for j,q in enumerate(columns)}
    can=np.array([loc[r] for r in chosen])
    for i in range(len(active),len(ids)):
        u=d[:,i]
        pos=u>1.e-9;neg=u<-1.e-9
        if (slack[~(pos|neg)]<-EPS).any():continue
        lo=np.max((slack[neg]+EPS)/u[neg],initial=-np.inf)
        hi=np.min((slack[pos]+EPS)/u[pos],initial=np.inf)
        if lo>hi:continue
        ok=can[np.abs(u[can])>1.e-6]
        step=slack[ok]/u[ok]
        feasible=step[(step>=lo-1.e-9)&(step<=hi+1.e-9)]
        if not len(feasible):continue
        out['exists']=1
        out['moves']+=len(feasible)
        for v in feasible:
            proposal=y+inverse[:,i]*v
            req(np.max(H@proposal-c)<2*EPS and abs(proposal.sum()-base)<EPS,'bad exchange')
            best=min(best,float(np.linalg.norm(proposal-value)))
    out['closer']=int(best<previous-1.e-5)
    return out

def study(item):
    info,b=item[:2]
    path,folder=locate(info)
    parts=current(path)
    plan,x,starts,cust,depot,orders=parts[:6]
    keys=rowids(starts,cust)
    ids={v:j for j,v in enumerate(keys)}
    cost=checker(starts,cust,depot)
    ref=np.asarray(b['reference'])
    base=ref.sum()
    target=b['target']
    from exchange26 import repaired
    dispatch=repaired(cost,plan,x,starts,cust)
    initial=ordinary(starts,cust,cost,plan+dispatch)
    a=fractional(plan,x,cost,starts,orders,ids,[r for r,d in initial],base,target)
    stage,=f.rows(folder/'stages.csv')
    t=float(stage['seconds'])
    out=Counter(n=1,cold=t)
    for k,v in a.items():
        out[k]+=v
        if k in ('cut_best','whole','each_side_missing','initial_gap','split_gap')and v>1.e-4:
            out[k+'_count']+=1
            out[k+'_time']+=t
    prices=[ref,np.asarray(b['projected'])]
    native_unit=[(k,()) for k in starts if k]+[(k,(i,))for i in cust for k in starts]
    units=[r for r in native_unit if isfinite(cost(*r))]
    req(list(starts)[0]==0,'depot ordering')
    for name,pool in zip(('ref','oracle'),candidates(parts,cost,keys,prices),strict=True):
        chosen=select(pool,initial,cost,min(160,2*len(cust)+4))
        cols=[r for r,c in initial]+chosen
        z=optimum(*geometry(cols,cost,ids))
        req(target-.0002<=z<=base+.0002,'basis LP')
        v=exchanges(dispatch,cols,units,chosen,ids,cost,prices[1],base,z)
        for k,y in v.items():
            out[name+'_'+k]+=y
            if k!='moves'and y:out[name+'_'+k+'_time']+=t
    return out


def tests():
    from exchange26 import repaired
    # All deliveries cost two if not empty, capacity two. An integer
    # optimum costs four, yet a fractional optimum costs three.
    starts={0:(0.,0.,0.,2.)}
    cust={j:(1.,0.,1.,0.,9.,0.) for j in (1,2,3)}
    cost=checker(starts,cust,(0.,0.,10.))
    plan=[(0,(1,2))];x=3
    dispatch=repaired(cost,plan,x,starts,cust)
    ids={1:0,2:1,3:2}
    initial=[r for r,c in ordinary(starts,cust,cost,plan+dispatch)]
    ans=fractional(plan,x,cost,starts,[(1,2)],ids,initial,4.,3.)
    req(ans['whole']==ans['cut_best']==ans['each_side_missing']==1.,'triangle counterexample')
    a,b=(0,(1,3)),(0,(2,3))
    common=[(0,(j,))for j in cust]
    # With one edit only, a zero-weight pivot changes the price of the
    # pair while retaining the current plan and closing those columns.
    no=exchanges(dispatch,initial+[a,b],common,[a,b],ids,cost,np.asarray([1.,1.,1.]),4.,3.)
    req(not no['exists'],'dual feasibility without an optimum')
    yes=exchanges(dispatch,initial+[a],common,[a],ids,cost,np.asarray([0.,2.,2.]),4.,4.)
    req(yes['exists']and yes['closer'],'missing valid exchange')
    print('Fractional triangle, nonoptimal and feasible zero pivot examples passed.')


def run(name,limit):
    stats=defaultdict(Counter)
    for i,item in enumerate(data(name)):
        if limit and i>=limit:break
        try:s=study(item)
        except Exception:
            print('failure',item[0][1],flush=True)
            raise
        for k in ('all',item[0][0],'large' if item[1]['n']>=30 else 'small'):
            stats[k].update(s)
        if (i+1)%40==0:print(i+1,flush=True)
    if not limit:req(stats['all']['n']==183,'not the audit cohort')
    for k in ('all','large','small',*sorted(INNER)):
        s=stats[k]
        if not s:continue
        print(k,' '.join(j+'='+format(v,'.6g') for j,v in sorted(s.items())if not j.startswith(('ref_','oracle_'))))
        for m in ('ref','oracle'):
            print(k,m,*[j+'='+format(s[m+'_'+j],'.6g')for j in ('full_rank','base_opt','base_opt_time',
              'native_feasible','eligible','exists','exists_time','closer','closer_time','moves')])


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('test','audit'))
    cli.add_argument('--dataset',default='start')
    cli.add_argument('--limit',type=int,default=0)
    a=cli.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    tests()
    if a.action=='audit':run(a.dataset,a.limit)
