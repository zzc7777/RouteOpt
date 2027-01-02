"""Post-hoc edit provenance, independent inference and coverage checks.

Compare against the entire old rule library plus its dispatch, never a
truncated top k. 'New' uses one coverage/vehicle regardless of tied gaps.
No witness is consumed by a timed arm.
"""
from common27 import *
import export27,policy27,contracts27
from exchange26 import checker
from witness26 import remove
import numpy as np
import test25,run25
from math import inf
from collections import defaultdict,Counter


def pair(row):
    return int(row['start']),tuple(map(int,row['seq'].split('.')))


def cover(route):
    return route[0],tuple(sorted(route[1]))


def starters(folder):
    path=folder/'initial25.txt'
    if not path.exists():return []
    result=[]
    for row in path.read_text('ascii').splitlines():
        k,*q=map(int,row.split())
        result.append((k,tuple(q)))
    return result


def inspect_one(path,folder,t,env,old,key):
    plan,x,starts,cust,depot=test25.projected(path)
    cost=checker(starts,cust,depot)
    old_routes,n=test25.parents(path)
    items,z=export27.view(folder/'orders27.txt',folder/'inputs27.bin')
    mode=env['HP_ACTION27']
    if not items:
        req(not n and not any(int(t[j]) for j in ('net','calls','parents','seed_base','variants'))
            and not f.rows(folder/'actions27.csv') and not (folder/'out27.bin').exists(),
            'cold state must not run the policy')
        return dict(key=key,arm=mode,n=len(cust),orders=0,active=0,max_error=0.,
                    op0=0,op1=0,op2=0,op3=0,multi=0,retried=0,
                    **{a+b:0 for a in ('bank','seed','offered')
                       for b in ('','_edit','_x','_new')}),[]
    req(items and n>0 and len(items)==int(t['parents']),'history not available')
    # The reference includes feasible old orders even if they never see a
    # negative price. Also exclude coverage already available by projection.
    known=defaultdict(lambda:inf)
    def record(r):
        known[cover(r)]=min(known[cover(r)],cost(*r))
    for r in plan:record((r[0],tuple(r[1])))
    for r in starters(old):record(r)
    for r in f.rows(old/'variants25.csv'):record(pair(r))
    maximum=0.
    if mode!='rule':
        y=np.fromfile(folder/'out27.bin',dtype='<f4').reshape(-1,D)
        model=policy27.params(Path(env['HP_MODEL27']).read_bytes())
        ref=policy27.predict(model,items,z)
        maximum=float(np.max(np.abs(y-ref)))
        req(np.isfinite(y).all() and np.allclose(y,ref,atol=2e-4,rtol=2e-4),'nonmatching neural inference')
    actions=defaultdict(list)
    for row in f.rows(folder/'actions27.csv'):
        actions[int(row['mother'])].append(row)
    offsets=0
    seen={}
    counter=Counter()
    byorder={}
    for s,a,k,q in items:
        req(a<len(old_routes)and q==tuple(dict.fromkeys(u for u in old_routes[a]if u in cust))
            and a not in byorder and x not in q,'incorrect historical subsequence')
        byorder[a]=q
        m=len(q)
        if mode!='rule':
            v=y[offsets:offsets+m]
            rank=np.zeros(4,np.float32)
            for row in v:rank+=row[:4]/np.float32(m)
            order=sorted(range(2 if mode=='whole' else 4),key=lambda j:(-rank[j],j))
        offsets+=m
        variants=actions.get(a,[])
        if not variants:continue
        scripts={tuple(int(row[j])for j in ('op','left','right','attempt'))for row in variants}
        req(len(scripts)==1 and len(variants)<=2 and len({r['start']for r in variants})==len(variants),
            'two repairs of a single parent')
        (op,i,j,attempt),=scripts
        rem,take=contracts27.script(q,x,op,i,j)
        counter['op'+str(op)]+=1
        counter['multi']+=int(i>=0 and j>i)
        counter['retried']+=int(attempt>1)
        if mode!='rule':
            req(1<=attempt<=len(order) and order[attempt-1]==op,'different action from logits')
            if mode!='fixed' and op>=2:
                ans=contracts27.slow(v[:,4+2*take],v[:,5+2*take],take)
                req(ans and (i,j)==(-ans[1],-ans[2]),'different deletion from pointed span')
            for row in variants:f.close(float(rank[op]),float(row['value']),2.e-5)
        for row in variants:
            source,seq=r=pair(row)
            gap=int(row['gap'])
            if take:
                req(0<=gap<=len(rem) and rem[:gap]+(x,)+rem[gap:]==seq,'inserted at wrong gap')
                best=min(cost(source,rem[:g]+(x,)+rem[g:])for g in range(len(rem)+1))
            else:
                req(gap==-1 and seq==rem,'unplanned admission')
                best=cost(source,rem)
            req(best<inf and best==cost(*r),'illegal or dominated gap')
            if r not in seen or float(row['value'])>float(seen[r]['value']):seen[r]=row
    req(actions.keys()<=byorder.keys(),'fabricated mother')
    logs=f.rows(folder/'variants25.csv')
    req(set(seen)=={pair(t)for t in logs},'edited library mismatch')
    for row in logs:
        src=seen[pair(row)]
        req(row['mother']==src['mother'],'different owner')
        f.close(row['value'],src['value'],2.e-5)
    k=int(t['seed_base'])
    init=set(starters(folder)[k:k+int(t['seed_extra'])])
    offers={pair(row)for row in f.rows(folder/'offered25.csv')}
    req(init|offers<=seen.keys()and not init&offers,'missing child')
    totals=dict(key=key,arm=mode,n=len(cust),orders=len(items),active=len(actions),
                max_error=maximum,**{j:counter[j]for j in ('op0','op1','op2','op3','multi','retried')})
    examples=[]
    for label,rows in [('bank',set(seen)),('seed',init),('offered',offers)]:
        new=set()
        for r in sorted(rows):
            if cost(*r)>=known[cover(r)]-1.e-6:continue
            src=seen[r]
            if label!='bank':
                examples.append(dict(key=key,arm=mode,when=label,x=x,
                     parent='.'.join(map(str,byorder[int(src['mother'])])),
                     cost=cost(*r),old=known[cover(r)] if known[cover(r)]<inf else '',**src))
            new.add(cover(r))
        totals.update({label:len(rows),label+'_edit':sum(int(seen[r]['op'])>=2 for r in rows),
                       label+'_x':sum(x in r[1] for r in rows),label+'_new':len(new)})
    return totals,examples


def replay(home,plan,verify):
    contracts27.check()
    req(plan['passes']==1 and 'R'in plan['arms'] and 'direct'in plan['arms'],'need R + direct trace')
    summary=[];examples=[];sig=f.sha(home/'plan.json')
    for i,(p,keys,methods)in enumerate(plan['schedule']):
        key,=keys
        path,state=pr.snapshot(key,plan['states'][key])
        refs={};folders={};metrics={}
        for m in methods:
            env=plan['arms'][m]
            if not verify:pr.available()
            parent=home/'witness'/key/m
            d,rows,receipt=pr.trial(parent,[key,m],sig,path,env,'replay',verify)
            t,=run25.method_check(d,env,rows)
            z,=rows
            f.inspect(z,state,env['HP_METHOD'],refs)
            req(z['status']=='Optimal','unproven witness')
            if t:test25.audit(path,d,t)
            folders[m]=d;metrics[m]=t
        for m in methods:
            env=plan['arms'][m]
            if 'HP_ACTION27'in env:
                result,samples=inspect_one(path,folders[m],metrics[m],env,folders['R'],key)
                summary.append(result)
                examples+=samples
        if not i:
            m='direct';env=plan['arms'][m]
            for fault in ('pool','duals'):
                sub=home/'fallback'/fault
                f.publish(sub/'input.dat',remove(path,fault),verify)
                if not verify:pr.available()
                d,rows,r=pr.trial(sub/'trial',[key,m,fault],sig,sub/'input.dat',env,'replay',verify)
                t,=run25.method_check(d,env,rows)
                z,=rows
                f.inspect(z,state,env['HP_METHOD'],refs)
                req(z['status']=='Optimal' and not any(int(t[k])for k in ('net','calls','seed_base','offered'))
                    and not f.rows(d/'actions27.csv')and not f.rows(d/'variants25.csv')
                    and not (d/'initial25.txt').exists(),'missing-history fallback')
        print('checked',key,flush=True)
    f.publish(home/'witness.csv',f.table(summary),verify)
    f.publish(home/'extra.csv',f.table(examples)if examples else b'',verify)
    for arm in sorted(set(z['arm']for z in summary)):
        data=[t for t in summary if t['arm']==arm]
        print(arm,{k:sum(z[k]for z in data)for k in summary[0]if k not in ('key','arm','max_error')})
    print('Maximum absolute model error',max(t['max_error']for t in summary),'fallback pool/duals OK')
