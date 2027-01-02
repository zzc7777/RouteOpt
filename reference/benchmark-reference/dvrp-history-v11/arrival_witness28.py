"""First-pricing actions and reference checks for the no-seed design."""
from common28 import *
from collections import defaultdict
from live_data28 import describe
from arrival_data28 import observe,place
from exchange26 import checker
import test25,run25,policy27,witness27
from witness27 import pair
import inspect
import numpy as np
import io


def audit_v8():
    # v8's skip operator used call 1 for initialization. Here there is
    # no initialization. It must accept a child at the first live price.
    src = inspect.getsource(test25.audit)
    token = '2<=rd<=int(expected[\'calls\'])'
    req(src.count(token)==1,'unknown v8 trace contract')
    token2='keep and all(j in old_order for j in keep)'
    req(src.count(token2)==1,'wrong order check')
    src=src.replace(token2,"len(set(keep))==len(keep)>=2 and set(keep)-{x} and all(j in old_order for j in keep if j!=x)")
    state = vars(test25).copy()
    exec(compile(src.replace(token,'1'+token[1:]),'<initial live pricing audit>','exec'),state)
    return state['audit']


def audit(path,folder,env,t):
    old = [pair(r)for r in f.rows(folder/'variants25.csv')]
    prices = defaultdict(dict)
    submitted = defaultdict(list)
    appended = defaultdict(list)
    for r in f.rows(folder/'directprices28.csv'):
        req(r["stage"]==t["stage"] and np.isfinite(float(r["dual"])),"invalid price")
        rd,c = int(r['round']),int(r['row'])
        req(c not in prices[rd],'duplicate price')
        prices[rd][c] = float(r['dual'])
    for r in f.rows(folder/'skipped25.csv'):
        appended[int(r['round'])].append((int(r['rank']),pair(r)))
    for r in f.rows(folder/'offered25.csv'):
        rd = int(r['round'])
        k,q = pair(r)
        f.close(prices[rd].get(-k,0.),r['vehicle'])
        for i,v in zip(q,r['prices'].split('|'),strict=True):
            f.close(prices[rd][i],v)
        submitted[rd].append((k,q))
    _,x,starts,cust,depot = test25.projected(path)
    cost = checker(starts,cust,depot)
    k = min(160,4*len(cust)+4)
    parents = old[:k]
    mode = env['HP_LIVE28']
    doc = folder/'mask28.bin'
    req(bool(doc.exists())==(int(t['net'])>0),'neural log')
    stream = io.BytesIO(doc.read_bytes() if doc.exists() else b'')
    calls = int(t['calls'])
    req(not int(t['seed_base']) and not int(t['seed_extra']),'unexpected initial edits')
    if not old:
        req(not submitted and not int(t['net']),'wrong cold case')
        return [0.]*5
    req(set(prices)==set(range(1,calls+1)) and all(x not in q for s,q in old),'source pool')
    state,ids,src = describe(path,parents)
    seq,off,orig,loc,*_ = state
    if mode=='mask':
        model = policy27.params(Path(env['HP_LMODEL28']).read_bytes())
    have=set()
    known=set(old)
    diff=0.
    admit=drop=both=separated=0
    seq,off,orig,loc,d,leg,prev=state
    draft,shifted=place(seq,off,orig,loc,d,leg)
    v=np.array([(*depot[:2],0.,0.,depot[2],0.),*(cust[i] for i in ids[1:])],np.float64)
    o=np.array([starts[s]for s in src],np.float64)
    augmented=[(0,j,s,tuple(draft[shifted[j]:shifted[j+1]]))for j,(s,q)in enumerate(parents)]
    for rd,pi in prices.items():
        req(set(pi)==set(cust)|{-s for s in starts if s},'price row identity')
        if mode=='mask':
            y=np.array([0.]+[pi[c]for c in ids[1:]]+[pi.get(-s,0.)for s in src])
            turn,m=np.frombuffer(stream.read(8),dtype='<i4')
            req(turn==rd and len(draft)==m,'mask layout')
            z=np.frombuffer(stream.read(4*m*F),dtype='<f4').reshape(m,F)
            out=np.frombuffer(stream.read(4*m*D),dtype='<f4').reshape(m,D)
            ref=observe(draft,shifted,orig,loc,d,leg,prev,y,v,o)
            req(np.allclose(z,ref,rtol=1.e-5,atol=1.e-5),'observation error')
            h=policy27.predict(model,augmented,ref)
            req(np.allclose(h,out,rtol=.0002,atol=.0002),'mask scores')
            diff=max(diff,float(np.max(np.abs(h-out))))
            retained=out[:,0]>=0.
        else:
            req(mode=='insert','wrong method')
            retained=np.ones(len(draft),bool)

        def accept(s,q):
            return (s,q)not in have and cost(s,q)-sum(pi[c]for c in q)-pi.get(-s,0.)<-1.e-5

        derived=[]
        submitted_now=[]
        for p,(s,q) in enumerate(old):
            if len(submitted_now)>=k:break
            if p<len(parents):
                mark=retained[shifted[p]:shifted[p+1]]
                nodes=draft[shifted[p]:shifted[p+1]]
                inc=bool(mark[nodes==loc][0])
                old_bits=mark[nodes!=loc]
                survivor=tuple(c for c,b in zip(q,old_bits,strict=True)if b)
                child=survivor
                if inc and child:
                    # Independently inspect every gap, including infeasible ones.
                    options=[child[:j]+(x,)+child[j:]for j in range(len(child)+1)]
                    child=min(options,key=lambda t:round(cost(s,t),6))
                if survivor and len(child)>=2 and (s,child)not in known and accept(s,child):
                    derived.append((p,(s,child)))
                    submitted_now.append((s,child))
                    have.add((s,child))
                    known.add((s,child))
                    gone=np.flatnonzero(~old_bits)
                    admit+=int(inc)
                    drop+=int(len(gone)>0)
                    both+=int(inc and len(gone)>0)
                    separated+=int(len(gone)>0 and gone[-1]-gone[0]+1!=len(gone))
            if len(submitted_now)<k and accept(s,q):
                submitted_now.append((s,q))
                have.add((s,q))
        req(derived==appended[rd],'bad admission or edit at round '+str(rd))
        req(submitted_now==submitted[rd],'unexpected submission order or count')
    req(not stream.read() and int(t['net'])==(calls if mode=='mask' else 0),'unknown neural call')
    return diff,admit,drop,both,separated


def replay(home,plan,verify):
    req({'A','insert','edit'}<=plan['arms'].keys() and plan['passes']==1,'missing controls')
    audit_original = audit_v8()
    sig = f.sha(home/'plan.json')
    rows = []
    for i,(p,keys,order) in enumerate(plan['schedule']):
        key, = keys
        path,state = pr.snapshot(key,plan['states'][key])
        refs = {}
        seen = set()
        for m in order:
            if not verify:pr.available()
            env = plan['arms'][m]
            folder,zs,_ = pr.trial(home/'witness'/key/m,[key,m],sig,path,env,'replay',verify)
            z, = zs
            t, = run25.method_check(folder,env,zs)
            f.inspect(z,state,env['HP_METHOD'],refs)
            req(z['status']=='Optimal','unexpected failure')
            if not t:continue
            audit_original(path,folder,t)
            if 'HP_LIVE28' in env:
                seen.add(f.sha(folder/'variants25.csv'))
            diff,admit,drop,both,sep = audit(path,folder,env,t) if 'HP_LIVE28'in env else (0.,0,0,0,0)
            rows.append(dict(key=key,arm=m,bank=t['kept'],submitted=t['offered'],
                             derived=t['derived'],admitted=admit,trimmed=drop,both=both,separated=sep,err=diff))
        req(len(seen)==1,'sources changed between methods')
        if i==0:
            for defect in ('pool','duals'):
                directory = home/'fallback'/defect
                f.publish(directory/'input.dat',witness27.remove(path,defect),verify)
                env = plan['arms']['edit']
                if not verify:pr.available()
                d,zs,_ = pr.trial(directory/'trial',[key,'edit',defect],sig,directory/'input.dat',
                                  env,'replay',verify)
                t, = run25.method_check(d,env,zs)
                f.inspect(zs[0],state,env['HP_METHOD'],refs)
                req(zs[0]['status']=='Optimal' and not any(int(t[v])for v in
                    ('calls','kept','net','derived','offered')) and not (d/'mask28.bin').exists(),
                    'no fallback without history')
        print('checked',key,flush=True)
    f.publish(home/'arrival.csv',f.table(rows),verify)
    for arm in sorted({r['arm'] for r in rows}):
        print(arm,{k:sum(int(r[k]) for r in rows if r['arm']==arm)
                   for k in ('submitted','derived','admitted','trimmed','both','separated')})
    print('max error',max(r['err']for r in rows))
