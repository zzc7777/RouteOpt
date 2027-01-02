"""Changes induced by a single event, for optimal INTEGER plans.

Offline diagnosis on archived training states. No plan constructed here is
ever applied to a live trajectory. The old and new supports are compared
on uncommitted customers and on logical external vehicle keys. Depot routes
have no vehicle row. A zero-customer external return still covers a row.
"""
from collections import Counter,defaultdict
import argparse
from exchange26 import (EPS,checker,repaired,pattern,signature,train_points,req,insert,
                        prior,projected,pr,np,os,f,isfinite)
from order26 import templates,InOrder


def rows(route):
    k,q=route
    req(k>=0 and (k or q) and all(i>0 for i in q),'invalid row key')
    return (*q,-k) if k else q


def components(plan,opt,x):
    """Return two sets of column indices per component. Event first."""
    a=pattern(plan)
    req(x>0 and not a[x] and all(n==1 for n in a.values()) and
        pattern(opt)==a+Counter({x:1}),'not a single-disclosure partition')
    left={v:i for i,r in enumerate(plan) for v in rows(r)}
    right={v:j for j,r in enumerate(opt) for v in rows(r)}
    unseen=set(range(len(opt)))
    out=[]
    while unseen:
        todo=[right[x] if not out else min(unseen)]
        p=set();q=set()
        while todo:
            j=todo.pop()
            if j in q:continue
            unseen.remove(j);q.add(j)
            for v in rows(opt[j]):
                if v==x or left[v] in p:continue
                i=left[v];p.add(i)
                todo.extend(right[u]for u in rows(plan[i]))
        src=pattern(plan[i]for i in p);dst=pattern(opt[j]for j in q)
        req(dst==(src if out else src+Counter({x:1})),'component balance')
        out.append((tuple(sorted(p)),tuple(sorted(q))))
    req(sorted(i for p,q in out for i in p)==list(range(len(plan))),'lost old block')
    return out


def integer_solution(item):
    parent,key,x,path,hashes,edits,z=item
    plan,x0,starts,cust,depot=projected(path)
    root=prior.LAB/'teach'/key
    receipt=f.read(root/'record.json')
    stage=root/receipt['folder']/'stages.csv'
    req(x==x0 and receipt['block']==key and receipt['split']=='train' and
        receipt['parent']==parent and f.sha(stage)==hashes['stages.csv'],'label origin')
    a,=f.rows(stage)
    req(len(cust)==int(a['n']) and a['status']=='Optimal' and
        abs(float(a['ub'])-float(a['lb']))<1.e-4,'need current proven integer optimum')
    opt=[]
    for word in a['signature'].split('|'):
        if word:
            k,q=word.split(':')
            opt.append((int(k),tuple(map(int,q.split('.'))) if q else ()))
    cost=checker(starts,cust,depot)
    req(all(isfinite(cost(*r)) for r in [*plan,*opt]),'resource-infeasible assignment')
    req(pattern(opt)==Counter([*cust,*(-k for k in starts if k)]) and
        abs(sum(cost(*r)for r in opt)-float(a['ub']))<1.e-5,'wrong current actual plan')
    groups=components(plan,opt,x)
    return plan,opt,groups,a,cost,starts,cust


def retained(plan,x,cost,cust,starts,active):
    # Preset half of the actual remaining routes, rounding up. Include
    # empty external returns. These are only diagnostics of candidate reach.
    cap=(len(plan)+1)//2
    def gap(i):
        k,q=plan[i]
        val=insert(cost,k,q,(x,))[0]
        return val-cost(k,q)
    def nearest(i):
        k,q=plan[i]
        return min(f.distance(cust[x],v)for v in [starts[k],*[cust[c]for c in q]])
    rows=range(len(plan))
    near=sorted(rows,key=lambda i:(nearest(i),gap(i),i))
    cheap=sorted(rows,key=lambda i:(gap(i),nearest(i),i))
    def hits(order):
        return int(set(active).issubset(order[:cap]))
    return {'oracle':int(len(active)<=cap),'cheap':hits(cheap),'near':hits(near)}


def assess(item):
    parent,key,x,path,hashes,edits,z=item
    plan,opt,groups,a,cost,starts,cust=integer_solution(item)
    base=repaired(cost,plan,x,starts,cust)
    def value(R):return sum(cost(*r)for r in R)
    gap=round(value(base)-value(opt),1)
    req(gap>=0,'repair cheaper than certified solution')
    p,q=groups[0]
    old=[plan[i]for i in p];new=[opt[j]for j in q]
    remote=neutral=lower=upper=0
    for sp,sq in groups[1:]:
        before=[plan[i] for i in sp];after=[opt[j]for j in sq]
        if set(before)==set(after):continue
        remote+=1
        drift=round(value(after)-value(before),1)
        lower+=drift<-EPS;upper+=drift>EPS;neutral+=abs(drift)<EPS
    restored=[r for i,r in enumerate(plan)if i not in p]+new
    req(pattern(opt)==pattern(restored),'changed a row at restoration')
    if not lower and not upper:
        req(abs(value(restored)-value(opt))<EPS,'equivalent restoration lost')
    # A projection need not be proven optimal from this record alone.
    # Make every nonzero out-of-component difference visible.
    if lower or upper:print('outside gap',key,lower,upper,round(value(restored)-value(opt),4))
    library=InOrder(templates(path,cust,x))
    original={}
    for r,v in zip(edits,np.round(z[:,10].astype(float)*200.,1),strict=True):
        k=signature(r)
        original[k]=min(v,original.get(k,float('inf')))
    for r in base:
        k=signature(r)
        original[k]=min(cost(*r),original.get(k,float('inf')))
    use=[r for r in new if len(r[1])>=2]
    miss=[r for r in use if original.get(signature(r),float('inf'))>cost(*r)+EPS]
    cores=[tuple(v for v in r[1] if v!=x)for r in miss]
    missing=[c for c in cores if not library.parents(c)]
    unresolved=[c for c in missing if not library.insert_one(c)]
    cols=len([r for r in new if x not in r[1] and len(r[1])>=2])
    n=int(a['n'])
    size=sum(len(r[1]) for r in old)
    d=Counter(states=1,n=n,old_blocks=len(plan),active=len(p),active_cust=size,
              old_visits=n-1,remote=remote,equivalent=neutral,better=lower,worse=upper,
              changed_remote=int(remote>0),one=int(len(p)==1),multi=int(len(p)>1),
              depot=int(not p),no_gain=int(gap==0.),gap=gap,stage_s=float(a['seconds']),
              root_s=float(a['root']),lp_s=float(a['lp']),exact_s=float(a['exact_s']),
              targets=len(use),side=cols,side_states=int(cols>0),
              not_direct=len(miss),not_ordered=len(missing),not_plus=len(unresolved),
              direct_complete=int(not miss),ordered_complete=int(not missing),
              plus_complete=int(not unresolved))
    if gap>EPS:
        for label,hit in retained(plan,x,cost,cust,starts,p).items():
            d[label]=hit;d[label+'_s']=hit*d['stage_s']
    return n,len(p),gap,d


def selfcheck():
    # A vehicle key links routes even if none of the customers still match.
    before=[(8,(1,2)),(0,(3,)),(0,(4,5)),(4,())]
    after=[(8,(1,9)),(0,(2,3)),(0,(5,4)),(4,())]
    req(components(before,after,9)==[((0,1),(0,1)),((2,),(2,)),((3,),(3,))],'wrong component')
    req(components(before,[*before,(0,(9,))],9)[0]==((),(4,)),'new depot vehicle')
    req(components([(8,()),(0,(1,))],[(0,(1,)),(8,(9,))],9)[0]==((0,),(1,)),'empty start')
    for bad in [[(8,(9,1))],[(8,(9,1)),(0,(2,3,4,5,1)),(4,())]]:
        try:components(before,bad,9)
        except (ValueError,RuntimeError,AssertionError):continue
        raise AssertionError('accepted partial or repeated visits')
    print('External keys, empty vehicle, disconnected ties, replacement chain and coverage checks passed.')


def run(limit=0):
    stats=defaultdict(Counter)
    for i,item in enumerate(train_points()):
        if limit and limit<=i:break
        n,k,gap,d=assess(item)
        loc='large' if n>=30 else 'small'
        kind='exactInsert' if gap==0 else 'needsMore'
        for name in ('all',loc,kind,loc+'_'+kind,'reach_'+str(min(4,k)),item[0]):
            stats[name].update(d)
    if not limit:req(stats['all']['states']==183,'wrong sample size')
    for name,v in stats.items():
        fields=('states','stage_s','root_s','exact_s','no_gain','gap','depot','one','multi',
                'active','old_blocks','active_cust','old_visits','changed_remote',
                'remote','equivalent','better','worse','targets','side','side_states',
                'not_direct','not_ordered','not_plus','direct_complete','ordered_complete','plus_complete')
        print(name,*[k+'='+format(v[k],'.6g')for k in fields])
        if v['gap']>EPS:
            print('half-budget',name,'positive gap only',v['states']-v['no_gain'],
                  *[k+'='+format(v[k],'.6g') for k in
                  ('oracle','cheap','near','oracle_s','cheap_s','near_s')])
    return stats

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('selfcheck','audit'))
    cli.add_argument('--limit',type=int,default=0)
    args=cli.parse_args()
    selfcheck()
    if args.action=='audit':
        if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
        run(args.limit)
