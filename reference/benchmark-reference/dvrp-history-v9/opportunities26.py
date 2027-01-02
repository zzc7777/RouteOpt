"""Separate new customer insertion, reassignment and old-order truncation.

Training-only opportunity screen. All archived price vectors and positive
columns are retrospective. No test log and no branch-and-price solve.
"""
from exchange26 import (req,INNER,old,checker,f,np,pr,signature,os,EPS)
from credit26 import current,locate,ordinary,rowids,row,baseline,old_duals,basis
from bank26 import optimum,data
from collections import Counter,defaultdict
import argparse
from math import inf,isfinite


def fragments(orders):
    full=set(orders)
    parts={q[:i]for q in full for i in range(1,len(q))}
    parts.update(q[i:]for q in full for i in range(1,len(q)))
    return sorted(parts-full)


def expand(orders,x,starts,cust,depot):
    # Each fixed order has one load and one latest feasible start.
    # All passing physical vehicles use that same internal path.
    D={i:{j:f.distance(a,b)for j,b in cust.items()}for i,a in cust.items()}
    for i in D:D[i][0]=f.distance(cust[i],depot)
    legs={i:[(k,s[2],s[3],f.distance(s,cust[i]))for k,s in starts.items()]for i in cust}
    def insert(q):
        j=0;latest=depot[2];length=load=0.
        for i in reversed(q):
            v=cust[i]
            load+=v[2];d=D[i][j];length+=d
            latest=min(v[4],latest-v[5]-d)
            if latest<v[3]-1.e-8:return
            j=i
        sig=tuple(sorted(q))
        for k,t,cap,leg in legs[j]:
            if cap+1.e-8>=load and t+leg<=latest+1.e-8:
                cost=round(leg+length,1)
                key=k,sig
                cur=table.get(key)
                if cur is None or (cost,q)<cur:table[key]=cost,q
    table={}
    for q in orders:
        if len(q)>1:insert(q)
    yield table
    for seqs in (orders,fragments(orders)):
        table={}
        for q in seqs:
            for gap in range(len(q)+1):
                insert(q[:gap]+(x,)+q[gap:])
        yield table


def merge(master,extra):
    for key,w in extra.items():
        if key not in master or w<master[key]:master[key]=w


def small(rows,cost):
    table={}
    for k,q in rows:
        v=cost(k,q)
        req(isfinite(v),'infeasible direct edit')
        merge(table,{signature((k,q)):(v,q)})
    return table


def validate():
    c={1:(2.,2.,2.,5.,13.,1.),3:(4.,0.,1.,0.,10.,0.),8:(7.,0.,1.,10.,22.,0.),
       2:(3.,6.,2.,1.,19.,1.)}
    s={0:(0.,0.,0.,9.),2:(6.,0.,2.,3.),4:(2.,0.,5.,5.)}
    d=(0.,0.,30.)
    x=2
    orders=[(1,3,8),(8,1),(1,)]
    cost=checker(s,c,d)
    pools=list(expand(orders,x,s,c,d))
    for j,pool in enumerate(pools):
        match={}
        domain=orders if j<2 else fragments(orders)
        for q in domain:
            for k in s:
                for g in range(len(q)+1)if j else (0,):
                    seq=q[:g]+(x,)+q[g:] if j else q
                    if len(seq)>1 and isfinite(cost(k,seq)):
                        merge(match,{signature((k,seq)):(cost(k,seq),seq)})
        req(match==pool,'agreement with forward feasibility')
    req(set(fragments(orders))=={(3,8),(1,3),(8,)},'duplicate full templates')
    print('Forward check and fragment domain passed.')


def evaluate(info):
    spec,b,edits,z,predict=info
    path,folder=locate(spec)
    parts=current(path)
    plan,x,starts,cust,depot,orders=parts[:6]
    keys=rowids(starts,cust)
    ids={v:i for i,v in enumerate(keys)}
    cost=checker(starts,cust,depot)
    ref,dispatch=baseline(parts,cost,old_duals(path))
    E,c,term,target,support,w=basis(folder,starts,cust,depot,keys)
    initial=ordinary(starts,cust,cost,plan+dispatch)
    routes=small([r for r,v in initial],cost)
    missing={signature(r)for r in support if len(r[1])>=2 and len(set(r[1]))==len(r[1])}-routes.keys()
    orig=np.asarray([ref[i]for i in keys])
    offers=old.prices(folder/'prices.csv')
    prices=np.asarray([[y[i] if i>0 else u[-i] for i in keys]for _,y,u in offers])
    status=f.rows(folder/'passes.csv')
    active=np.asarray([int(status[j-1]['add'])>0 for j,_,_ in offers])
    times=np.asarray([float(status[j-1]['pricing']) for j,_,_ in offers])
    H=np.stack([row(k,q,ids)for k,q in routes])
    values=np.array([r for r,q in routes.values()])
    limit=min(160,len(cust)*2+4)
    stage,=f.rows(folder/'stages.csv')
    total=Counter(n=1,base_gap=optimum(H,values)-target,missing=len(missing),
                  productive=int(active.sum()),cold=float(stage['seconds']))
    def assess(pool):
        cols=[(key,w)for key,w in pool.items()if w[0]+1.e-7<routes.get(key,(inf,()))[0]]
        if not cols:return Counter(gap=total['base_gap'],top_gap=total['base_gap'],closed=int(total['base_gap']<1.e-4))
        # Preexisting equal or cheaper columns with identical incidence
        # cannot tighten this uncut, unbranched restricted root.
        A=np.stack([row(k,q,ids)for (k,q),w in cols])
        v=np.asarray([w[0]for key,w in cols])
        rc=v-A@term
        req(rc.min()>-.0002,'negative on closed root')
        neg=v[:,None]-A@prices.T<-EPS
        ok=neg.any(0)
        req(not ok[~active].any(),'negative after a closed check')
        hits=[j for j,q in enumerate(cols) if rc[j]<2.e-4 and q[0]in missing]
        order=np.argsort(np.round(v-A@orig,7),kind='stable')[:limit]
        top=set(map(int,order))
        for j in top|set(hits):
            (k,sig),(cost_j,q)=cols[j]
            req(abs(cost(k,q)-cost_j)<EPS and tuple(sorted(q))==sig,'bad physical repair')
        def solve(G,g):
            return optimum(np.concatenate([H,G]),np.concatenate([values,g]))-target
        gap=solve(A,v)
        top_gap=solve(A[order],v[order])
        req(-.0002<=gap<=top_gap+.0002 and top_gap<=total['base_gap']+.0002,'LP monotonicity')
        return Counter(pool=len(v),hits=len(hits),quotes=int(ok.sum()),hit_s=times[ok].sum(),gap=gap,
                       closed=int(gap<1.e-4),top_gap=top_gap,top_hits=len(top.intersection(hits)),
                       top_quotes=int(neg[order].any(0).sum()))
    old_all=assess(small(edits,cost))
    out={'v8':old_all}
    h={}
    for tag,pool in zip(('old','full','part'),expand(orders,x,starts,cust,depot),strict=True):
        merge(h,pool)
        out[tag]=assess(h)
    for tag,v in out.items():
        total.update({tag+'_'+k:w for k,w in v.items()})
    for name,i,j in [('insert','old','full'),('fragment','full','part')]:
        a=out[i];d=out[j]
        req(d['gap']<=a['gap']+.0002 and d['quotes']>=a['quotes'],'nested support')
        if a['gap']>d['gap']+.0002:
            total[name+'_n']+=1
            total[name+'_cold']+=float(stage['seconds'])
    return total

def audit(name,limit):
    a=defaultdict(Counter)
    for i,item in enumerate(data(name)):
        if limit and i>=limit:break
        try:r=evaluate(item)
        except Exception:
            print('failure',item[0][1],flush=True)
            raise
        for k in ('all',item[0][0],'large'if item[1]['n']>=30 else 'small'):a[k].update(r)
        if (i+1)%30==0:print(i+1,flush=True)
    if not limit:
        req(a['all']['n']==183 and a['all']['productive']==907,'training cohort')
        req(abs(a['all']['old_gap']-1151.23)<.01,'different old-only comparison')
    for s in ('all','large','small',*sorted(INNER)):
        r=a[s]
        if not r:continue
        print(s,*[j+'='+format(r[j],'.7g') for j in
            ('n','base_gap','missing','productive','insert_n','insert_cold','fragment_n','fragment_cold')])
        for mode in ('v8','old','full','part'):
            print(s,mode,*[k+'='+format(r[mode+'_'+k],'.7g') for k in
                ('pool','hits','quotes','hit_s','gap','closed','top_gap','top_hits','top_quotes')])


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('action',choices=('test','audit'))
    p.add_argument('--dataset',default='balance1')
    p.add_argument('--limit',type=int,default=0)
    a=p.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    validate()
    if a.action=='audit':audit(a.dataset,a.limit)
