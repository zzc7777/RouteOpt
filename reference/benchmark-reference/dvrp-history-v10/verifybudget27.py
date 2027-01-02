"""Audit shortlist reconstruction and test one distilled student, offline only."""
import argparse
from budget27 import *
import marginal27 as t
import teach27


def smoke():
    setup()
    counts=Counter()
    h=storage('runs','crossed')
    m=f.read(h/'plan.json')
    for k,meta in m['states'].items():
        path,_=pr.snapshot(k,meta)
        plan,x,starts,cust,depot=projected(path)
        folder=t.load(h,k,'manual')
        if not plan:continue
        items,z=export27.view(folder/'orders27.txt',folder/'inputs27.bin')
        ids=[0,*sorted(cust)]
        index={c:i for i,c in enumerate(ids)}
        cars=sorted(starts)
        origin={c:i for i,c in enumerate(cars)}
        v=np.array([(*depot[:2],0.,0.,depot[2],0.),*(cust[i]for i in ids[1:])],np.float64)
        o=np.array([starts[k]for k in cars],np.float64)
        d=np.array([[f.distance(r,s) for s in v]for r in v],np.float64)
        a=np.array([[f.distance(r,s) for s in v]for r in o],np.float64)
        offsets=np.cumsum([0,*[len(r[-1]) for r in items]],dtype=np.int64)
        body=np.array([index[c] for r in items for c in r[-1]],dtype=np.int64)
        preferred=np.array([origin.get(r[2],-1)for r in items],dtype=np.int64)
        params=(body,offsets,preferred,index[x],v,o,d,a,None,None)
        scores=hand(path,items,cust,params)
        pos={identity:j for j,(_,identity,s,q)in enumerate(items)}
        good=total=0
        for u in f.rows(folder/'actions27.csv'):
            key=pos[int(u['mother'])],int(u['op']),int(u['left']),int(u['right'])
            total+=1
            if key in scores and abs(scores[key]-float(u['value']))<1.e-5:good+=1
        master,keys,geom=problem(params,path)
        print(k,'valid scores',good,total)
        req(good==total,'manual policy mismatch')
        for method,network in [('manual',None),('edit','margin1'),('joint','team1')]:
            if network: scores=neural(policy27.params(policy27.check(network).read_bytes()),items,z)
            sel=select(master,geom,items,scores,min(160,2*len(cust)+4))
            S,cs,B=master
            pool=Counter((tuple(sorted(keys[i]for i in B.indices[B.indptr[j]:B.indptr[j+1]])),round(cs[j],1))for j in np.flatnonzero(sel))
            src=t.load(h,k,method)
            r,=f.rows(src/'edits25.csv')
            wanted=Counter((tuple(sorted(list(route)+([-a] if a else []))),round(geom[-1](a,route),1))for a,route in t.starters(src)[int(r['seed_base']):])
            req(pool==wanted,'different selected columns')
            counts[method]+=sum(wanted.values())
    req(counts==Counter(manual=264,edit=264,joint=264),'incomplete fixture')
    print('Matched C++ extra starter costs and coefficients',dict(counts))


def student(model):
    setup()
    info=f.read(storage('models',model)/'fit.json')
    teach27.check(info['labels'])
    net=policy27.params(policy27.check(model).read_bytes())
    freq=Counter()
    total=Counter()
    support_only=Counter()
    part=defaultdict(Counter)
    hand_cases=Counter()
    meta=f.read(OUT/'native/done.json')
    for (case,items,z),record in zip(export27.load('visits1'),native27.load(),strict=True):
        parent,key=case[:2]
        req(record['parent']==parent and record['key']==key,'mismatch')
        if parent not in INNER or freq[parent]>=4:continue
        req(parent not in info['fit'],'used to fit weights')
        freq[parent]+=1
        stop=meta['support_end'][key]
        params,_,path=counter27.frame(case,items,stop)
        probs,keys,geom=problem(params,path)
        sizes=min(160,2*len(geom[2])+4)
        probes=list(directions(record,meta['price_scope'][key],stop,keys))
        value,script,closed=reference(probs,probes)
        # Match the same oracle LP support but do not supply directions as labels.
        v,base,_=reference(probs,[])
        req(abs(v-value)<1.e-5,'different LP values')
        opt=select(probs,geom,items,base,sizes)
        support_only.update(check_shortlist(probs,opt,value,closed))
        sel=select(probs,geom,items,neural(net,items,z),sizes)
        s=check_shortlist(probs,sel,value,closed)
        ctrl=select(probs,geom,items,hand(path,items,geom[2],params),sizes)
        hand_cases[parent]+=check_shortlist(probs,ctrl,value,closed)['at_full_value']
        s.update(probes=len(probes),full_closed=len(closed))
        part[parent].update(s)
        total.update(s)
        print(key,s['at_full_value'],len(closed),round(s['value_err'],4),flush=True)
        del probs
    req(len(freq)==6 and total['stages']==24 and total['probes']==121 and
        total['full_closed']==99,'different reference cases')
    req(sum(hand_cases.values())==5,'manual baseline changed')
    for k,w in sorted(part.items()):
        print(k,'at full value',w['at_full_value'],'of',w['full_closed'],'manual',hand_cases[k])
    print('post-hoc LP support only',{k:round(float(v),5)for k,v in support_only.items()})
    print(model,{k:round(float(v),5)for k,v in total.items()})
    wins=sum(w['at_full_value']>hand_cases[k]for k,w in part.items())
    # Predefined filter relative to the previous best direct student (10),
    # and at least half the six mothers vs same-budget nonlearned edits.
    print('Mothers above rule',wins,'screen',total['at_full_value']>=15 and wins>=3)



def fidelity(model):
    """Teacher imitation before the resource check. No LP or stage solves."""
    setup()
    info=f.read(storage('models',model)/'fit.json')
    teach27.check(info['labels'])
    net=policy27.params(policy27.check(model).read_bytes())
    import label27
    report=defaultdict(Counter)
    for parent,key,x,items,z,y in label27.cases(info['labels']):
        group='inner' if parent in INNER else 'fit'
        req((parent in info['fit'])==(group=='fit'),'wrong partition')
        scores=neural(net,items,z)
        order=sorted(scores,key=lambda a:(-scores[a],a))
        ranks={a[:2]:(i,a)for i,a in enumerate(order)}
        k=min(160,2*round(float(z[0,16])*60)+4)
        c=report[group]
        c['states']+=1
        for row in y:
            ref=tuple(map(int,row[:4]))
            rank,out=ranks[ref[:2]]
            c['instructions']+=1
            c['in_K']+=int(rank<k)
            c['in_4K']+=int(rank<4*k)
            c['exact_K']+=int(rank<k and out==ref)
            c['exact_4K']+=int(rank<4*k and out==ref)
            if ref[1]>=2:
                c['cuts']+=1
                c['pointer']+=int(out==ref)
                c['cut_K']+=int(rank<k)
                c['cut_exact_K']+=int(rank<k and out==ref)
                c['cut_multi']+=int(ref[3]>ref[2])
                c['multi_exact']+=int(ref[3]>ref[2] and out==ref)
    for name,c in report.items():print('Instruction agreement',name,dict(c))


def equivalent(model):
    """How much does comparing exact edit labels undercount physical substitutes?

    Same K raw instructions as fidelity, before online backfill. Reconstruct
    all feasible selected starts for a teacher instruction. A substitute can
    come from any old order but must keep the same start and coverage at
    equal or lower cost. This is an optimistic representation check only.
    """
    setup()
    import label27
    from functools import lru_cache
    info=f.read(storage('models',model)/'fit.json')
    teach27.check(info['labels'])
    net=policy27.params(policy27.check(model).read_bytes())
    cuts=f.read(OUT/'native/done.json')['support_end']
    cases={case[1]:case for case,_,_ in export27.load('visits1')if case[0]in INNER}
    counts=Counter()
    for parent,key,x,items,z,y in label27.cases(info['labels']):
        if parent not in INNER:continue
        req(parent not in info['fit'],'training data as internal check')
        params,_,_=counter27.frame(cases[key],items,cuts[key])
        body,ends,pref,fresh,v,o,d,a,_,_=params
        k=min(160,2*(len(v)-1)+4)
        scores=neural(net,items,z)
        marked=set(sorted(scores,key=lambda s:(-scores[s],s))[:k])
        @lru_cache(maxsize=None)
        def offers(p,op,i,j):
            q=body[ends[p]:ends[p+1]]
            r=q if op<2 else np.r_[q[:i],q[j+1:]]
            cover=tuple(sorted(r))
            first,second,c=counter27.realize(r,fresh if op%2 else -1,pref[p],v,o,d,a)
            return [( (t,cover,op%2),c[t])for t in (first,second)if t>=0]
        made={}
        for act in marked:
            for sign,val in offers(*act):made[sign]=min(val,made.get(sign,np.inf))
        for row in y:
            act=tuple(map(int,row[:4]))
            target=offers(*act)
            req(target,'infeasible reference')
            hits=sum(made.get(sign,np.inf)<=val+1.e-6 for sign,val in target)
            exact=act in marked
            req(not exact or hits==len(target),'missing direct match')
            tags=['all']
            if act[1]>=2:tags.append('cut')
            if act[1]>=2 and act[3]>act[2]:tags.append('multiple')
            for group in tags:
                counts[group]+=1
                counts[group+'_exact']+=int(exact)
                counts[group+'_any']+=int(hits>0)
                counts[group+'_both']+=int(hits==len(target))
        counts['states']+=1
    print('Internal eligible teacher actions at K instruction slots',dict(counts))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    g=p.add_mutually_exclusive_group()
    g.add_argument('--model')
    g.add_argument('--fidelity')
    g.add_argument('--equivalent')
    a=p.parse_args()
    if a.model:student(a.model)
    elif a.fidelity:fidelity(a.fidelity)
    elif a.equivalent:equivalent(a.equivalent)
    else:smoke()
