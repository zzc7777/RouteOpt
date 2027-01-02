"""How much can estimates of repair values change the initial columns?

Training parents only. Signed prices in this script are construction scores.
The diagnostic LP is a restricted LP over elementary, physically verified
columns with unit customer and current external vehicle equalities. It is
never used as a certificate. Its wall time is not solver time.
"""
from credit26 import (load,basis,locate,baseline,old_duals,ordinary,as_prices,row,
                      rowids,TP,checked_witness,decode,REPEAT,checker,current,
                      np,f,pr,prior,req,rankcheck25,INNER,EPS,os,OUT)
from exchange26 import signature,old
from collections import Counter,defaultdict
import argparse
import warnings


def candidates(parts,cost,keys,values):
    fresh=parts[1];options=parts[-1];m=len(parts[-2])
    prices=[as_prices(keys,v) for v in values]
    table=decode(parts,prices,1)
    out=[]
    for i,p in enumerate(prices):
        seen={}
        for j,rec in enumerate(table[i,:m]):
            if not np.isfinite(rec['rc']):continue
            witness=checked_witness(rec,options[j],fresh,p,1,cost)
            seen[witness]=float(rec['rc'])
        # Round scores only for reproducible tie handling in this screen.
        out.append(sorted(seen,key=lambda r:(round(seen[r],7),r)))
    return out


def select(routes,initial,cost,budget):
    selected=[]
    seen=dict((signature(r),v)for r,v in initial)
    for r in routes:
        cover=signature(r)
        if seen.get(cover,np.inf)<=cost(*r)+1.e-7:continue
        selected.append(r);seen[cover]=cost(*r)
        if len(selected)>=budget:break
    return selected


def optimum(A,c):
    from scipy.optimize import linprog,OptimizeWarning
    req(len(A)==len(c) and np.isfinite(c).all(),'invalid bank columns')
    with warnings.catch_warnings():
        warnings.filterwarnings('ignore',message='Unrecognized options detected.*threads.*',category=OptimizeWarning)
        z=linprog(c,A_eq=A.T,b_eq=np.ones(A.shape[1]),bounds=(0.,None),
                  method='highs-ds',options={'threads':1})
    req(z.success,'restricted diagnostic failed: '+z.message)
    y=z.eqlin.marginals
    req(abs(y.sum()-z.fun)<1.e-5 and np.max(A@y-c)<1.e-5 and
        np.max(abs(z.x@A-1.))<1.e-5,'infeasible diagnostic')
    return z.fun


def data(name):
    raw,values=load(name)
    by_key={b['key']:(r,b)for r,b in zip(raw,values,strict=True)}
    fit,predict=rankcheck25.load('repeatp')
    req(fit['model']==REPEAT,'wrong reference ranking')
    for key,sig,x,hashes,edits,z in rankcheck25.states(fit):
        spec,labels=by_key[key]
        req(labels['inner'] and labels['sig']==sig and x==labels['x'] and spec[4]==hashes,
            'training key mismatch')
        yield spec,labels,edits,z,predict


def study(case,more=None):
    spec,b,edits,z,predict=case
    path,folder=locate(spec)
    parts=current(path)
    plan,x,starts,cust,depot=parts[:5]
    keys=rowids(starts,cust)
    index={k:j for j,k in enumerate(keys)}
    cost=checker(starts,cust,depot)
    reference,dispatch=baseline(parts,cost,old_duals(path))
    v=np.array([reference[i]for i in keys])
    req(keys==b['keys'] and np.max(abs(v-np.array(b['reference'])))<1.e-6,'changed construction')
    E,c,terminal,target,support,w=basis(folder,starts,cust,depot,keys)
    req(abs(b['target']-target)<1.e-5 and max(abs(terminal-b['closed']))<1.e-6,'different teacher')
    # Include dispatch and actual singleton/empty columns as in the starter.
    # Also retain the affected old route without x for the ablation below.
    initial=ordinary(starts,cust,cost,plan+dispatch)
    budget=min(160,2*len(cust)+4)
    guide=np.array(b['projected'])
    if more is None:
        prices=dict(ref=v,projected=guide,guide=0.9*guide+0.1*v,
                    terminal=terminal,terminalGuide=0.9*terminal+0.1*v)
    else:
        prices={'ref':v,**more(b,v)}
    groups=candidates(parts,cost,keys,list(prices.values()))
    proposals=dict(zip(prices,groups,strict=True))
    def old_policy(vals):
        return [edits[i] for i in sorted(range(len(edits)),key=lambda j:(-vals[j],edits[j]))]
    proposals['rule25']=old_policy(rankcheck25.rule(z))
    proposals['net25']=old_policy(predict(z,edits))
    stage,=f.rows(folder/'stages.csv')
    eligible=old.prices(folder/'prices.csv')
    y=np.array([[a.get(i,u.get(-i,0.))for i in keys]for _,a,u in eligible])
    H=np.stack([row(*r,index)for r,d in initial]);g=np.array([d for r,d in initial])
    mx=optimum(H,g)
    req(mx>=target-.0002,'initial gap inconsistent')
    active={signature(r) for r in support if len(set(r[1]))==len(r[1]) and len(r[1])>=2}
    missing=active-set(signature(r)for r,d in initial)
    totals=Counter(states=1,initial_gap=mx-target,reference_gap=v.sum()-target,
                   repair_exact=int(mx-target<1.e-4),reference_optimal=int(v.sum()-target<1.e-4),
                   price_changed=int(np.linalg.norm(guide-v)>1.e-4),
                   active_missing=len(missing),orders=len(parts[-2]),
                   cold_s=float(stage['seconds']))
    use={}
    for name,pool in proposals.items():
        selected=select(pool,initial,cost,budget)
        use[name]=set(selected)
        n=len(selected);lb=mx;zd=Counter()
        if n:
            cols=np.stack([row(*r,index)for r in selected])
            values=np.array([cost(*r)for r in selected])
            rc=values-cols@terminal
            req(rc.min()>=-2.e-4,'negative at teacher closure')
            lb=optimum(np.concatenate((H,cols)),np.concatenate((g,values)))
            req(target-.0002<=lb<=mx+.0002,'LP range')
            cover={signature(r)for r,v in zip(selected,rc)if v<.0002}
            zd.update(active_hit=len(cover&missing),tight=len(cover),
                      hits=int(((cols@y.T-values[:,None]).max(0)>EPS).sum()),
                      departures=sum(x in r[1] for r in selected))
        zd.update(pool=len(pool),selected=n,gap=lb-target,exact=int(lb-target<1.e-4),
                  gain=mx-lb,changed=int(use[name]!=use['ref']),
                  added=len(use[name]-use['ref']))
        totals.update({name+'_'+k:v for k,v in zd.items()})
    return totals,list(proposals)


def run(name,more=None,limit=0):
    agg=defaultdict(Counter);labels=None
    for j,item in enumerate(data(name)):
        if limit and j>=limit:break
        try:z,names=study(item,more)
        except Exception:
            print('state',item[0][1],flush=True)
            raise
        if labels is None:labels=names
        req(names==labels,'different policies')
        for k in ('all',item[0][0],'more' if z['reference_optimal']==0 else 'already',
                  'large' if item[1]['n']>=30 else 'small'):
            agg[k].update(z)
    if not limit:req(agg['all']['states']==183,'sample changed')
    for k in ('all','already','more','large','small',*sorted(INNER)):
        a=agg[k]
        if not a['states']:continue
        print(k,*[v+'='+format(a[v],'.6g')for v in ('states','cold_s','orders','reference_gap',
              'initial_gap','reference_optimal','repair_exact','price_changed','active_missing')])
        print('pool selected abs_gap recoveredLP active_hit tight_hits price_hits changed_from_ref added_vs_ref')
        for m in labels:
            print(m,*[format(a[m+'_'+v],'.7g')for v in ('pool','selected','gap','exact',
                  'active_hit','tight','hits','changed','added')])
    return agg

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name',nargs='?',default='start')
    p.add_argument('--limit',type=int,default=0)
    a=p.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    run(a.name,limit=a.limit)
