"""Reconstruct each current-price action from the actual visited ordered routes."""
from common27 import *
import policy27,export27,contracts27
import live_policy27 as lp
import test25,run25,live_audit27,witness27
from witness27 import pair,starters,cover
from exchange26 import checker
from collections import Counter,defaultdict
import numpy as np
from math import inf


def collect(folder,name):
    rounds=defaultdict(list)
    for row in f.rows(folder/name):rounds[int(row['round'])].append(row)
    return rounds


def rank(outputs,lens):
    result=np.empty((len(lens),4),np.float32)
    pos=0
    for j,m in enumerate(lens):
        r=np.zeros(4,np.float32)
        for a in outputs[pos:pos+m]:r+=a[:4]/np.float32(m)
        result[j]=r
        pos+=m
    return result


def check_span(row,q,x,tensor,logits,mode):
    op,i,j,t=(int(row[v])for v in ('op','left','right','attempt'))
    rem,take=contracts27.script(q,x,op,i,j)
    if mode!='manual':
        order=sorted(range(4),key=lambda h:(-logits[h],h))
        req(1<=t<=4 and order[t-1]==op,'bad priority script')
        f.close(float(logits[op]),float(row['value']),2.e-5)
        if op>=2:
            a=4+2*take
            z=contracts27.slow(tensor[:,a],tensor[:,a+1],take)
            req(z and (i,j)==(-z[1],-z[2]),'bad priced endpoints')
    return rem,take


def verify_rounds(key,path,d,env,initial,ref):
    mode=env['HP_RESPOND27']
    base_actions=f.rows(d/'actions27.csv')
    initial_routes={pair(row)for row in base_actions}
    if not base_actions:
        req(not f.rows(d/'live_actions27.csv')and not f.rows(d/'inloop25.csv'),'cold quote')
        return [],[]
    plan,x,starts,cust,depot=test25.projected(path)
    cost=checker(starts,cust,depot)
    seen=defaultdict(lambda:inf)
    for r in initial_routes|set(starters(d)):
        seen[cover(r)]=min(seen[cover(r)],cost(*r))
    prior={(int(row['mother']),pair(row)):(row['op'],row['left'],row['right']) for row in base_actions}
    initial_ops={i:op for (i,r),op in prior.items()}
    old=defaultdict(lambda:inf)
    for row in f.rows(ref/'variants25.csv'):
        r=pair(row)
        old[cover(r)]=min(old[cover(r)],cost(*r))
    items,z=export27.view(d/'orders27.txt',d/'inputs27.bin')
    owners={r[1]:p for p,r in enumerate(items)}
    lens,order,_=policy27.groups(items)
    offsets=lens.cumsum()-lens
    volume=lp.volume(path)
    top=min(160,2*len(cust)+4,len(items))
    log=collect(d,'live_actions27.csv')
    library=f.rows(d/'variants25.csv')
    idx={pair(r):j for j,r in enumerate(library)}
    history=collect(d,'loopprices25.csv')
    offered=collect(d,'offered25.csv')
    submitted=collect(d,'live_order27.csv')
    maximum=0.
    if mode!='manual':
        for filename in ('actions27.csv','orders27.txt','inputs27.bin','out27.bin','initial25.txt'):
            req(f.sha(d/filename)==f.sha(initial/filename),'initial action changed '+filename)
        req(library[:len(initial_routes)]==f.rows(initial/'variants25.csv'),'unpriced bank mismatch')
        spec=policy27.params(Path(env['HP_MODEL27']).read_bytes())
        feedback=lp.read_matrix(Path(env['HP_PRESSURE27']).read_bytes())
        memory=lp.cached(spec,items,z)
        prior_out=np.fromfile(d/'out27.bin',dtype='<f4').reshape(-1,D)
        data=np.fromfile(d/'live_y27.bin',dtype='<f4').reshape(len(history),len(z),D)
    else:req((d/'live_y27.bin').stat().st_size==0,'manual policy used a network')
    records=[];samples=[]
    for h,(rd,price)in enumerate(sorted(history.items())):
        y={int(r['row']):float(r['dual'])for r in price}
        if mode!='manual':
            extras=lp.context(items,z,x,y,lens,order,volume)
            forecast=lp.outputs(spec,feedback,memory,extras)
            actual=data[h]
            maximum=max(maximum,float(np.abs(actual-forecast).max()))
            req(np.isfinite(actual).all()and np.allclose(actual,forecast,atol=2.e-4,rtol=2.e-4),
                'conditional readout difference '+str(maximum))
            scored=rank(actual,lens)
            scored[lens[:,None]<np.array([2,1,3,2])]=-1.e30
            choose=np.argsort(-scored.max(1),kind='stable')[:top]
            output=prior_out if mode=='lock'else actual
            logits=rank(output,lens)
            lookup={items[i][1]:j for j,i in enumerate(choose)}
            observed=[lookup[int(row['mother'])]for row in log[rd]]
            req(observed==sorted(observed),'parent queue disagreement')
        else:output=logits=None
        changed=set();arrivals=[];made=set();observed={}
        for row in log[rd]:
            a=int(row['mother'])
            p=owners[a];q=items[p][3];op=tuple(row[k]for k in ('op','left','right'))
            req(observed.setdefault(a,op)==op,'multiple scripts for one parent')
            rem,xbit=check_span(row,q,x,None if output is None else output[offsets[p]:offsets[p]+lens[p]],
                              None if logits is None else logits[p],mode)
            if initial_ops.get(a)!=op:changed.add(a)
            start,seq=r=pair(row)
            gap=int(row['gap'])
            if xbit:
                req(0<=gap<=len(rem)and seq==rem[:gap]+(x,)+rem[gap:] and cost(*r)==
                    min(cost(start,rem[:j]+(x,)+rem[j:])for j in range(len(rem)+1)),'wrong quoted insertion')
            else:req(gap==-1 and seq==rem,'fabricated visit')
            req(cost(*r)<inf,'infeasible edit')
            if mode=='lock':req((a,r)in prior and not changed,'changed locked script')
            if r not in made:arrivals.append(idx[r]);made.add(r)
        req(len(observed)<=top,'excess parents')
        full=arrivals+[j for j in range(len(initial_routes)) if j not in set(arrivals)]
        req(full==[int(t['idx'])for t in submitted[rd]],'wrong search order')
        sent={pair(r)for r in offered[rd]}
        new={r for r in sent if r not in initial_routes}
        extra={cover(r) for r in new if cost(*r)+1.e-6<seen[cover(r)]}
        joint={cover(r)for r in new if cost(*r)+1.e-6<min(seen[cover(r)],old[cover(r)])}
        if mode=='lock':req(not new,'unseen edit in locked bank')
        records.append(dict(key=key,arm=mode,round=rd,changed=len(changed),parents=len(observed),
                        offered=len(sent),outside=len(new),novel=len(extra),joint=len(joint),
                        with_x=sum(x in r[1]for r in new),max_error=maximum))
        for row in log[rd]:
            if pair(row)not in new:continue
            owner=int(row['mother'])
            samples.append(dict(key=key,arm=mode,x=x,parent='.'.join(map(str,items[owners[owner]][-1])),
                         prior='.'.join(initial_ops.get(owner,())),**row))
    return records,samples


def replay(home,plan,verify):
    req(plan['passes']==1 and {'A','R','static','lock','react'}<=plan['arms'].keys(),'trace controls')
    summary=[];examples=[];sig=f.sha(home/'plan.json')
    for i,(p,keys,methods)in enumerate(plan['schedule']):
        key,=keys
        path,state=pr.snapshot(key,plan['states'][key])
        refs={};folders={};metrics={}
        for m in methods:
            env=plan['arms'][m]
            if not verify:pr.available()
            parent=home/'witness'/key/m
            d,rows,r=pr.trial(parent,[key,m],sig,path,env,'replay',verify)
            t,=run25.method_check(d,env,rows)
            z,=rows
            f.inspect(z,state,env['HP_METHOD'],refs)
            req(z['status']=='Optimal','unproved witness')
            if 'HP_RESPOND27'in env:live_audit27.audit(path,d,t)
            elif t:test25.audit(path,d,t)
            folders[m]=d;metrics[m]=t
        witness27.inspect_one(path,folders['static'],metrics['static'],plan['arms']['static'],folders['R'],key)
        for m in methods:
            env=plan['arms'][m]
            if 'HP_RESPOND27' in env:
                records,samples=verify_rounds(key,path,folders[m],env,folders['static'],folders['R'])
                summary+=records;examples+=samples
        if not i:
            m='react';env=plan['arms'][m]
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
                    and not f.rows(d/'live_actions27.csv')and not (d/'initial25.txt').exists(),
                    'current-price fallback')
        print('checked',key,flush=True)
    f.publish(home/'witness.csv',f.table(summary),verify)
    f.publish(home/'extra.csv',f.table(examples) if examples else b'',verify)
    for name in sorted(set(v['arm']for v in summary)):
        print(name,{k:sum(z[k]for z in summary if z['arm']==name)for k in
             ('changed','parents','offered','outside','novel','joint','with_x')})
    print('Max error',max(v['max_error']for v in summary),'fallback OK')
