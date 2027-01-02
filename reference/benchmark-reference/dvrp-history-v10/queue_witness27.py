"""Independent ordered-command, endpoint and materialization checks."""
from common27 import *
import export27,policy27,contracts27
import test25,run25,witness27
from witness27 import pair,starters,cover
from exchange26 import checker
from collections import defaultdict
from math import inf
import numpy as np


def check(key,m,folder,env,t,ref,path):
    plan,x,starts,cust,depot=test25.projected(path)
    cost=checker(starts,cust,depot)
    records,z=export27.view(folder/'orders27.txt',folder/'inputs27.bin')
    actions=f.rows(folder/'actions27.csv')
    bank=f.rows(folder/'variants25.csv')
    mode=env['HP_ACTION27']
    if not records:
        req(not actions and not bank and not int(t['net']) and not int(t['calls']),'cold policy')
        return None
    parents,_=test25.parents(path)
    neural=mode!='rule'
    change={};queue=[];offset=0;delta=0.
    if neural:
        net=policy27.params(Path(env['HP_MODEL27']).read_bytes())
        y=np.fromfile(folder/'out27.bin',dtype='<f4').reshape(-1,D)
        independent=policy27.predict(net,records,z)
        delta=float(np.abs(y-independent).max())
        req(np.isfinite(y).all()and np.allclose(y,independent,rtol=2.e-4,atol=2.e-4),'forward mismatch')
    for p,(_,j,origin,q) in enumerate(records):
        req(j not in change and 0<=j<len(parents)
            and q==tuple(dict.fromkeys(i for i in parents[j] if i in cust and i!=x)),'source order')
        change[j]=(p,q)
        n=len(q)
        if neural:
            z=y[offset:offset+n];offset+=n
            priority=np.zeros(4,np.float32)
            for row in z:priority+=row[:4]/np.float32(n)
            for op in range(2 if mode=='whole'else 4):
                if n+op%2<2+int(op>=2):continue
                l=r=-1
                if op>=2:
                    u=4+2*(op%2)
                    ans=contracts27.slow(z[:,u],z[:,u+1],op%2)
                    req(ans is not None,'empty span')
                    l,r=-ans[1],-ans[2]
                queue.append((-float(priority[op]),p,op,l,r))
    queue.sort()
    cap=min(160,2*len(cust)+4)*4
    commands=defaultdict(list)
    for a in actions:commands[int(a['attempt'])].append(a)
    seen={};ids=defaultdict(set)
    for idx,rows in commands.items():
        req(len(seen)<cap and 1<=len(rows)<=2 and len({r['start']for r in rows})==len(rows)
            and len({(r['mother'],r['op'],r['left'],r['right'])for r in rows})==1,'multiple commands or overrun')
        for row in rows:
            j,op,l,r=(int(row[k])for k in ('mother','op','left','right'))
            p,q=change[j]
            if neural:
                req(1<=idx<=len(queue),'instruction rank')
                value,source,code,lo,hi=queue[idx-1]
                f.close(-value,float(row['value']),2.e-5)
                req((p,op)==(source,code) and (mode=='fixed'or (l,r)==(lo,hi)),'unmatched predicted edit')
            ids[j].add(op)
            rem,take=contracts27.script(q,x,op,l,r)
            k,seq=route=pair(row)
            gap=int(row['gap'])
            if take:
                req(0<=gap<=len(rem)and rem[:gap]+(x,)+rem[gap:]==seq and
                    cost(*route)==min(cost(k,rem[:i]+(x,)+rem[i:])for i in range(len(rem)+1)),
                    'nonminimal conditional insertion')
            else:req(seq==rem and gap==-1,'different edited order')
            req(cost(*route)<inf,'resource violation')
            if route not in seen:seen[route]=row
    req(len(seen)<=cap+1 and seen.keys()=={pair(z)for z in bank},'command union')
    for row in bank:
        item=seen[pair(row)]
        req(row['mother']==item['mother'],'duplicate replaced by worse proposal')
        f.close(row['value'],item['value'],2.e-5)
    if neural and mode!='fixed':
        # Every script skipped while the queue was still open must be infeasible.
        for idx,(_,p,op,l,r) in enumerate(queue,1):
            if idx in commands:continue
            if len(seen)>=cap and idx>max(commands):break
            q=records[p][-1]
            rem,take=contracts27.script(q,x,op,l,r)
            req(not any(cost(k,(rem[:h]+(x,)+rem[h:])if take else rem)<inf
                        for h in range(len(rem)+1 if take else 1)for k in starts),'skipped feasible action')
    price=defaultdict(lambda:inf)
    for route in [*starters(ref),*(pair(r)for r in f.rows(ref/'variants25.csv'))]:
        price[cover(route)]=min(price[cover(route)],cost(*route))
    k=int(t['seed_base'])
    start=set(starters(folder)[k:k+int(t['seed_extra'])])
    later={pair(row)for row in f.rows(folder/'offered25.csv')}
    req(not start&later and start|later<=seen.keys(),'unobserved returned edit')
    accepted=start|later
    novel={cover(r) for r in accepted if cost(*r)<price[cover(r)]-1.e-6}
    used=defaultdict(set)
    for r in accepted:used[seen[r]['mother']].add(seen[r]['op'])
    return dict(key=key,arm=m,commands=len(commands),parents_multiple=sum(len(v)>1 for v in ids.values()),
        used_multiple=sum(len(v)>1 for v in used.values()),init=len(start),later=len(later),
        seed_cut=sum(int(seen[r]['op'])>=2 for r in start),
        used_cut=sum(int(seen[r]['op'])>=2 for r in accepted),
        used_x=sum(x in r[1]for r in accepted),novel=len(novel),maxdiff=delta)


def replay(home,plan,verify):
    req({'R','edit'}<=plan['arms'].keys()and plan['passes']==1,'trace comparison')
    contracts27.check()
    sig=f.sha(home/'plan.json')
    summary=[]
    for i,(p,keys,methods)in enumerate(plan['schedule']):
        key,=keys
        path,state=pr.snapshot(key,plan['states'][key])
        refs={};folders={};metadata={}
        for m in methods:
            env=plan['arms'][m]
            if not verify:pr.available()
            parent=home/'witness'/key/m
            d,rows,receipt=pr.trial(parent,[key,m],sig,path,env,'replay',verify)
            t,=run25.method_check(d,env,rows)
            z,=rows
            f.inspect(z,state,env['HP_METHOD'],refs)
            req(z['status']=='Optimal','unproven trace')
            if t:test25.audit(path,d,t)
            folders[m]=d;metadata[m]=t
        for m in methods:
            env=plan['arms'][m]
            if 'HP_QUEUE27'in env:
                row=check(key,m,folders[m],env,metadata[m],folders['R'],path)
                if row:summary.append(row)
        if not i:
            m='edit';env=plan['arms'][m]
            for fault in ('pool','duals'):
                sub=home/'fallback'/fault
                f.publish(sub/'input.dat',witness27.remove(path,fault),verify)
                if not verify:pr.available()
                d,rows,r=pr.trial(sub/'trial',[key,m,fault],sig,sub/'input.dat',env,'replay',verify)
                t,=run25.method_check(d,env,rows)
                z,=rows
                f.inspect(z,state,env['HP_METHOD'],refs)
                req(z['status']=='Optimal'and not any(int(t[k])for k in ('net','calls','seed_base','offered'))
                    and not f.rows(d/'actions27.csv')and not f.rows(d/'variants25.csv')
                    and not (d/'initial25.txt').exists(),'fallback')
        print('checked',key,flush=True)
    f.publish(home/'witness.csv',f.table(summary),verify)
    for m in sorted({r['arm']for r in summary}):
        print(m,{k:sum(z[k]for z in summary if z['arm']==m)
             for k in summary[0]if k not in ('key','arm','maxdiff')})
    print('Maximum difference',max(z['maxdiff']for z in summary))
