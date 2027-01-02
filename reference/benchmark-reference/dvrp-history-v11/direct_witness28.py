"""First-pricing actions and reference checks for the no-seed design."""
from common28 import *
from collections import defaultdict
from live_data28 import describe,observe,shortest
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
    state = vars(test25).copy()
    exec(compile(src.replace(token,'1'+token[1:]),'<initial live pricing audit>','exec'),state)
    return state['audit']


def audit(path,folder,env,t):
    old = [pair(r)for r in f.rows(folder/'variants25.csv')]
    prices = defaultdict(dict)
    submitted = defaultdict(list)
    appended = defaultdict(list)
    for r in f.rows(folder/'directprices28.csv'):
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
    req(set(prices)==set(range(1,calls+1)) and not int(t['seed_base']),'lost price')
    if not old:
        req(not submitted and not int(t['net']),'wrong cold case')
        return 0.,0,0
    state,ids,src = describe(path,parents)
    seq,off,orig,loc,*_ = state
    if mode=='mask':
        model = policy27.params(Path(env['HP_LMODEL28']).read_bytes())
    have = set()
    all_origins = set(old)
    diff = 0.
    undo = separated = 0
    for rd,pi in prices.items():
        req(set(pi)==set(cust)|{-s for s in starts if s},'wrong master rows')
        y = np.array([0.]+[pi[c]for c in ids[1:]]+[pi.get(-s,0.)for s in src])
        if mode=='mask':
            order,m = np.frombuffer(stream.read(8),dtype='<i4')
            req(order==rd and len(seq)==m,'graph layout')
            z = np.frombuffer(stream.read(4*m*F),dtype='<f4').reshape(m,F)
            out = np.frombuffer(stream.read(4*m*D),dtype='<f4').reshape(m,D)
            expected = observe(*state,y)
            req(np.allclose(z,expected,rtol=1.e-5,atol=1.e-5),'mask features')
            ref = policy27.predict(model,[(0,i,s,q)for i,(s,q)in enumerate(parents)],expected)
            diff = max(diff,float(np.max(np.abs(ref-out))))
            req(np.allclose(out,ref,rtol=.0002,atol=.0002),'neural output')
            bits = out[:,0]>=0.
        elif mode=='dp':
            bits = shortest(*state,y)
        else:
            req(mode=='undo','unknown control')
            bits = seq!=loc
        def negative(s,q):
            return cost(s,q)-sum(pi[i]for i in q)-pi.get(-s,0.)<-1.e-5
        changed = []
        for p,(s,q) in enumerate(parents):
            mask = bits[off[p]:off[p+1]]
            child = tuple(i for i,use in zip(q,mask,strict=True) if use)
            key = (s,child)
            if len(child)<2 or key in have or key in all_origins or not negative(*key):
                continue
            req(set(child)-{x} and len(child)<len(q),'must retain an earlier visit')
            changed.append((p,key))
            have.add(key)
            undo += int(x in q and x not in child)
            removed = np.where(mask==0)[0]
            separated += int(removed[-1]-removed[0]+1!=len(removed))
        req(changed==appended[rd],'different derived routes at '+str(rd))
        offered = [r for p,r in changed]
        for r in old:
            if len(offered)>=k:break
            if r not in have and negative(*r):
                have.add(r)
                offered.append(r)
        req(offered==submitted[rd],'wrong negative order or count')
    req(not stream.read() and int(t['net'])==(calls if mode=='mask' else 0),'unaccounted edits')
    return diff,undo,separated


def replay(home,plan,verify):
    req({'A','history','edit'}<=plan['arms'].keys() and plan['passes']==1,'missing controls')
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
            if m!='oldrank':
                seen.add(f.sha(folder/'variants25.csv'))
            diff,undo,sep = audit(path,folder,env,t) if 'HP_LIVE28' in env else (0.,0,0)
            rows.append(dict(key=key,arm=m,bank=t['kept'],submitted=t['offered'],
                             derived=t['derived'],withdrawn=undo,separated=sep,err=diff))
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
    f.publish(home/'direct.csv',f.table(rows),verify)
    for arm in sorted({r['arm'] for r in rows}):
        print(arm,{k:sum(int(r[k]) for r in rows if r['arm']==arm)
                   for k in ('submitted','derived','withdrawn','separated')})
    print('max error',max(r['err']for r in rows))
