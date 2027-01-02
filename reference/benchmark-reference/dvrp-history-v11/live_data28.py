"""Old-sequence graph, training-only labels, and independent signed replay."""
from common28 import *
from live_build28 import guard, PROGRAM
import counter27, export27, test25, policy27, witness27
import argparse
import numpy as np
from numba import njit
from collections import defaultdict
from credit26 import training,prior


def prior_price(path,cust):
    lines = path.read_text('ascii').splitlines()
    n,m,a,b,r = map(int,lines[0].split()[6:11])
    i = n+m+2+a+b
    y = {int(t):float(v)for t,v in (s.split() for s in lines[i:i+r])}
    return np.array([0.]+[y.get(c,0.) for c in sorted(cust)])


def describe(path,rows):
    plan,x,starts,cust,depot = test25.projected(path)
    ids,src = [0,*sorted(cust)],sorted(starts)
    loc,car = [{v:i for i,v in enumerate(r)}for r in (ids,src)]
    seq = np.array([loc[u]for k,q in rows for u in q],np.int64)
    off = np.cumsum([0]+[len(s)for k,s in rows],dtype=np.int64)
    orig = np.array([car[k]for k,q in rows],np.int64)
    v = [depot]+[cust[t]for t in ids[1:]]
    d = np.array([[f.distance(a,b)for b in v]for a in v],np.float64)
    leg = np.array([[f.distance(starts[k],a)for a in v]for k in src],np.float64)
    return (seq,off,orig,loc[x],d,leg,prior_price(path,cust)),ids,src


@njit
def observe(seq,off,orig,x,d,leg,prev,y):
    z = np.zeros((len(seq),36),np.float32)
    r = max(1.,np.max(d[:,0]))
    for p in range(len(orig)):
        s,t = off[p:p+2]
        k = orig[p]
        vehicle = y[len(d)+k]
        margin = vehicle-d[seq[t-1],0]
        for j in range(s,t):
            margin += y[seq[j]]-(d[seq[j-1],seq[j]] if j>s else leg[k,seq[j]])
        for j in range(s,t):
            u = seq[j]
            l = seq[j-1] if j>s else 0
            h = seq[j+1] if j+1<t else 0
            a,b = d[l,u] if l else leg[k,u], d[u,h]
            saving = a+b-(d[l,h] if l else leg[k,h])
            feat = (y[u],prev[u],y[u]-prev[u],saving,y[u]-saving,a,b,
                    r if u==x else 0.,y[x],vehicle,margin,d[u,x])
            for i in range(12):
                z[j,12+i] = max(-5.,min(5.,feat[i]/r))
                if j>s:z[j-1,24+i] = z[j,12+i]
                if j+1<t:z[j+1,i] = z[j,12+i]
    return z


@njit
def shortest(seq,off,orig,x,d,leg,prev,y):
    # An unconstrained order-preserving teacher. No reachability claims.
    keep = np.zeros(len(seq),np.uint8)
    cost = np.zeros(len(seq))
    arc = np.full(len(seq),-1,np.int64)
    for p,k in enumerate(orig):
        s,t = off[p:p+2]
        best = 1.e100
        end = -1
        for j in range(s,t):
            u = seq[j]
            cost[j] = leg[k,u]-y[u]
            for i in range(s,j):
                alt = cost[i]+d[seq[i],u]-y[u]
                if alt<cost[j]-1.e-8:
                    cost[j] = alt
                    arc[j] = i
            if cost[j]+d[u,0]<best-1.e-8:
                best = cost[j]+d[u,0]
                end = j
        while end>=0:
            keep[end] = 1
            end = arc[end]
    return keep


def dump(root):
    cases = training()
    req(len(cases)==502 and all(pr.SPLIT[c[0]]=='train'for c in cases),'fit parents only')
    pack = []
    for _,k,sig,_,_ in cases:
        path = prior.LAB/'inputs'/(pr.checked(k)+'.dat')
        raw = path.read_bytes()
        req(f.digest(raw)==sig and path.resolve()==path,'training state integrity')
        pack.append(raw.rstrip()+b'\n')
    f.publish(root/'input.dat',b''.join(pack))
    f.publish(root/'cases.json',f.encoded(cases))
    pr.available()
    pr.child(PROGRAM,root/'input.dat',dict(HP_ARM10='A',HP_METHOD='record',
             HP_EDIT25='export',HP_DUMP28='1'),root/'bank')
    banks = defaultdict(list)
    for s in (root/'bank/edits.txt').read_text('ascii').splitlines():
        i,parent,k,body = s.split()
        banks[int(i)].append((int(parent),int(k),tuple(map(int,body.split('.')))))
    req(set(banks)<=set(range(len(cases))),'extra training graphs')
    return cases,banks


def source_data():
    return dict(scripts=source(['live_data28.py','live_build28.py','live28.inc',
                '../dvrp-history-v10/counter27.py','../dvrp-history-v10/export27.py']),
                program=f.sha(PROGRAM),native=f.sha(legacy.OUT/'native/done.json'),
                manifest=prior.PIN)


def build(name):
    guard()
    root = storage('graphs',name)
    root.mkdir(parents=True,exist_ok=False)
    src = source_data()
    cases,banks = dump(root)
    closure = f.read(legacy.OUT/'native/done.json')['support_end']
    proof = {}
    size = graphs = 0
    for i,(case,items,z)in enumerate(export27.load('visits1')):
        family,key,sig,x = case[:4]
        req(tuple(cases[i][:4])==tuple(case[:4]),'observation mismatch')
        if not banks[i]:
            continue
        params,tags,path = counter27.frame(case,items,closure[key])
        prices,pairs = params[-2:]
        rows = [(k,q)for _,k,q in banks[i]]
        old,_ = test25.parents(path)
        _,fresh,starts,cust,depot = test25.projected(path)
        req(fresh==x and len(rows)==len(set(rows))<=min(160,2*len(cust)+4),'source budget')
        for parent,k,q in banks[i]:
            other = iter(dict.fromkeys(c for c in old[parent] if c in cust and c!=x))
            req(len(q)==len(set(q))>=2 and all(c in other for c in q if c!=x),'wrong parent')
            f.visit(starts[k],q,cust,depot)
        state,ids,srcs = describe(path,rows)
        seq,off,orig,loc,d,leg,prev = state
        req(loc==params[3] and np.array_equal(d,params[6]) and np.array_equal(leg,params[7])
            and prev[loc]==0.,'input numbering')
        # Real transitions only. No duplicates from the closure records.
        use = [(a,b)for a,b in pairs if a!=b]
        if not use:continue
        take = np.linspace(0,len(use)-1,min(4,len(use)),dtype=int)
        fields = [[],[],[]]
        for idx in take:
            a,b = use[idx]
            fields[0].append(observe(*state,prices[a]))
            fields[1].append(shortest(*state,prices[a]))
            fields[2].append(shortest(*state,(prices[a]+prices[b])*.5))
        file = root/(pr.checked(key)+'.npz')
        np.savez(file,z=np.asarray(fields[0]),pure=np.asarray(fields[1]),
                 smooth=np.asarray(fields[2]),seq=seq,off=off)
        proof[key] = f.sha(file)
        graphs += len(take)
        size += len(seq)*len(take)
        if i%100==0:print('Training',i,key,graphs,size,flush=True)
    req(src==source_data() and len(proof)>450,'incomplete outcome')
    f.publish(root/'done.json',f.encoded(dict(source=src,graphs=graphs,visits=size,files=proof,
         cases=f.sha(root/'cases.json'),bank=f.sha(root/'bank/edits.txt'),input=f.sha(root/'input.dat'))))
    print('States, price graphs, visits',len(proof),graphs,size)


def validate_moves(path,folder,env):
    """Reconstruct the mask, including candidates rejected before submission."""
    import io
    mode = env['HP_LIVE28']
    bank = [witness27.pair(r) for r in f.rows(folder/'variants25.csv')]
    _,x,starts,cust,depot = test25.projected(path)
    cost = counter27.checker(starts,cust,depot)
    k = min(160,2*len(cust)+4)
    parents = bank[:k]
    if not parents:
        req(not f.rows(folder/'skipped25.csv'),'missing origin')
        return 0.
    state,ids,src = describe(path,parents)
    seq,off,orig,loc,*_ = state
    seen = set(bank)|set(witness27.starters(folder))
    skipped = defaultdict(list)
    prices = defaultdict(dict)
    for r in f.rows(folder/'skipped25.csv'):
        skipped[int(r['round'])].append((int(r['rank']),witness27.pair(r)))
    for r in f.rows(folder/'loopprices25.csv'):
        prices[int(r['round'])][int(r['row'])] = float(r['dual'])
    if mode=='mask':
        net = policy27.params(Path(env['HP_LMODEL28']).read_bytes())
    maskfile = folder/'mask28.bin'
    stream = io.BytesIO(maskfile.read_bytes() if maskfile.exists() else b'')
    diff = 0.
    calls = 0
    for record in f.rows(folder/'inloop25.csv'):
        turn = int(record['round'])
        room = k-int(record['sent'])+len(skipped[turn])
        if not room:
            continue
        y = prices[turn]
        price = np.array([0.]+[y[i]for i in ids[1:]]+[y.get(-i,0.)for i in src])
        if mode=='mask':
            calls += 1
            t,m = np.frombuffer(stream.read(8),dtype='<i4')
            req(t==turn and m==len(seq),'graph number')
            z = np.frombuffer(stream.read(4*m*F),dtype='<f4').reshape(m,F)
            h = np.frombuffer(stream.read(4*m*D),dtype='<f4').reshape(m,D)
            ref = observe(*state,price)
            req(np.allclose(z,ref,atol=1.e-5,rtol=1.e-5),'forward input')
            predicted = policy27.predict(net,[(0,j,s,q) for j,(s,q) in enumerate(parents)],ref)
            diff = max(diff,float(np.max(np.abs(h-predicted))))
            req(np.allclose(h,predicted,atol=2.e-4,rtol=2.e-4),'forward logits')
            keep = h[:,0]>=0.
        elif mode=='dp':
            keep = shortest(*state,price)
        else:
            req(mode=='undo','method')
            keep = seq!=loc
        expected = []
        for p,(s,q) in enumerate(parents):
            new = tuple(c for c,bit in zip(q,keep[off[p]:off[p+1]],strict=True) if bit)
            if len(new)<2 or (s,new) in seen:continue
            if cost(s,new)-sum(y[i]for i in new)-y.get(-s,0.)>=-1.e-5:continue
            seen.add((s,new))
            expected.append((p,(s,new)))
            if len(expected)==room:break
        req(expected==skipped[turn],'wrong mask or negative column at '+str(turn))
    req(not stream.read() and int(f.rows(folder/'edits25.csv')[0]['net'])==calls,'unaccounted pricing mask')
    return diff


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        build(args.name)
