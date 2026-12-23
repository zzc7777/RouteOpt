"""Exact checks for mixed full-memory R1C extension. Does not modify or call the production solver.
Run from this folder with: python -B compare.py PATH_TO_ROUTEOPT
To recompute using archived LP supports only: python -B compare.py --replay
"""
import os, sys, json, csv, hashlib, warnings, time, random
from pathlib import Path
from functools import lru_cache
from itertools import combinations, permutations
from collections import defaultdict, Counter
for name in ('OMP_NUM_THREADS','OPENBLAS_NUM_THREADS','MKL_NUM_THREADS'):
    os.environ[name]='1'
import numpy as np
import scipy
from scipy.optimize import linprog
from scipy.sparse import csr_matrix
HERE=Path(__file__).resolve().parent
EPS=1e-7
Q3=[('111',2)]
Q4=[('2111',3)]
Q5=[('11111',2),('11111',3),('22211',3),('33221',4),('22111',4),('31111',4),('32211',5)]
BUDGETS=(4,8,16)
H=3
def save(path,x):
    Path(path).write_text(json.dumps(x,ensure_ascii=False,indent=1,allow_nan=False),encoding='utf8')
@lru_cache(None)
def sets(n,c):
    return list(combinations(range(n),c))
@lru_cache(None)
def weights(q):
    return np.array(sorted(set(permutations(map(int,q)))),dtype=np.int16)
@lru_cache(None)
def allrows(n,k,c,d):
    return np.array([a+tuple(n+i for i in b) for a in sets(n,c) for b in sets(k,d)],dtype=np.int16)
def coeffs(A,I,q,Q):
    # group by customer set, vehicle subset, permutation; full visit counts
    return (weights(q)@A[I])//Q
def rhs(q,Q):
    return sum(map(int,q))//Q
def val(A,x,I,q,Q):
    return coeffs(A,I,q,Q)@x-rhs(q,Q)
def load_stages(root):
    from run_large import controlled_stage
    trace=root/'build/lm-fixed-1217/stage.txt'
    if trace.is_file():
        assert hashlib.sha256(trace.read_bytes()).hexdigest()=='076d25257a0f674ca1923e480ce4cb8d400252e4e27fe100100c9b0acede3945'
        rows=iter(trace.read_text().splitlines())
        for line in rows:
            if not line.strip():continue
            t,n,k,tau,f,*depot=map(float,line.split())
            starts=[list(map(float,next(rows).split())) for _ in range(1+int(k))]
            cs=[list(map(float,next(rows).split())) for _ in range(int(n))]
            if n<=9 and k>0:
                yield 'trace','rc103-'+str(int(t)),dict(customers=[[int(v[0]),*v[1:]] for v in cs],starts=[[int(v[0]),*v[2:]] for v in starts],depot=depot,tau=tau,fixed=f)
    else:
        # The original trace lives in an ignored build directory.
        for row in json.loads((HERE/'trace.json').read_text(encoding='utf8')):
            yield 'trace',row['id'],row['stage']
    files=sorted((root/'packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1').glob('*_r01.txt'))
    assert len(files)==56
    for source in files:
        yield 'controlled',source.stem,controlled_stage(source,9,3)
    for seed in range(120):
        r=random.Random(240001+seed)
        def pt():return [r.randint(10,90),r.randint(10,90)]
        depot=[50,50,280];starts=[[0,50,50,1,9]]
        for k in range(3):
            x,y=pt()
            if (x,y)==(50,50):x=52
            starts.append([1001+k,x,y,distance10(depot,[x,y])/10+5,9-r.randint(2,4)])
        cs=[]
        for i in range(9):
            x,y=pt();a=r.randint(0,95)
            cs.append([i+1,x,y,r.randint(2,4),a,a+r.randint(70,135),5])
        yield 'synthetic',str(240001+seed),dict(depot=depot,starts=starts,customers=cs,tau=1,fixed=0)
def customer_violations(A,x,n,k):
    # Exhaustive over default customer templates; omit singletons only on elementary columns.
    assert A.max()<=1
    nz=x>0
    for q,Q in Q3+Q4+Q5:
        I=allrows(n,k,len(q),0)
        V=val(A[:,nz],x[nz],I,q,Q)
        for j,p in zip(*np.where(V>EPS)):
            yield float(V[j,p]),tuple(I[j]),tuple(weights(q)[p]),Q
def solve(stage):
    from run_strength import enumerate_routes
    from run_large import pool_matrix
    n=len(stage['customers']);k=len(stage['starts'])-1
    R=enumerate_routes(stage)[0]
    assert R
    for r in R:r['cost']=r['cost10']/10
    a,b,_=pool_matrix(stage,R)
    A=np.vstack([a,b]).astype(np.int16)
    assert np.max(A)==1
    cost=np.array([r['cost10'] for r in R])
    cuts=[];ub=[];seen=set()
    for it in range(64):
        opt=linprog(cost,A_eq=A,b_eq=np.ones(n+k),A_ub=csr_matrix(cuts) if cuts else None,b_ub=ub or None,method='highs-ds')
        assert opt.success,opt.message
        x=opt.x
        assert x.min()>-1e-9
        x[x<1e-10]=0
        assert np.max(np.abs(A@x-1))<1e-8
        nz=np.flatnonzero(x>0)
        support=[[R[j]['start'],R[j]['seq'],float(x[j])] for j in nz]
        if it==0:
            yield ('raw',len(R),float(opt.fun)/10,0,support)
        if max(np.minimum(x,1-x))<1e-9:
            violations=[]
        else:violations=sorted(customer_violations(A,x,n,k),reverse=True)
        if not violations:
            yield ('weighted',len(R),float(opt.fun)/10,len(cuts),support)
            return
        added=0
        for v,I,p,Q in violations:
            row=(np.array(p,dtype=np.int16)@A[list(I)])//Q
            key=(row.tobytes(),sum(p)//Q)
            if key in seen:continue
            seen.add(key);cuts.append(row);ub.append(key[1]);added+=1
            if added==16:break
        assert added>0
    raise RuntimeError('customer closure did not finish')
def generate(root):
    sys.path.insert(0,str(root/'packages_dvrp/application/dvrp/test/cuts/mixed_src'))
    global distance10
    from run_strength import distance10
    result=[]; trace=[];start=time.perf_counter()
    for panel,name,stage in load_stages(root):
        if panel=='trace':trace.append(dict(id=name,stage=stage))
        for phase,size,obj,cuts,support in solve(stage):
            result.append(dict(panel=panel,id=name,phase=phase,n=len(stage['customers']),k=len(stage['starts'])-1,
              size=size,obj=obj,added=cuts,ids=[v[0] for v in stage['customers']],keys=[v[0] for v in stage['starts'][1:]],
              support=support,fractional=any(a[2]<1-EPS for a in support)))
        if len(result)%40==0:print(panel,name,len(result),round(time.perf_counter()-start,2),flush=True)
    save('supports.json',result);save('trace.json',trace)
    print('LP solutions, fractional',Counter((r['panel'],r['phase'],r['fractional']) for r in result),flush=True)
    return result


def historical(root):
    base=root/'build/lm-ca-beast-20261217-000754'
    points=[]
    for number,sha in [(8,'1E539223B78BED035A6EE9E9A0CFE2AB3D88D6BD7B39292CE96AB3C6264D7B01'),(9,'43BDB0E3D3D7F7317C2983F3E4F23EB9140417C1A9BD1D9F999DA134CBC7EF78')]:
        source=base/('C%dall.trace'%number)
        if not source.exists():return json.loads((HERE/'history.json').read_text(encoding='utf8'))
        assert hashlib.sha256(source.read_bytes()).hexdigest().upper()==sha
        for line in source.read_text(encoding='utf8').splitlines():
            s=line.split()
            if s and s[0]=='PASS':
                support=[]
                n=39+number
                points.append(dict(panel='rc103',id='%d-%02d'%(number,int(s[1])),phase='replay',n=n,k=9,ids=list(range(1,n+1)),keys=list(range(1,10)),support=support,fractional=True))
            if s and s[0]=='COL' and float(s[2])>0:
                seq=[int(a) for a in s[3].split(',') if a] if len(s)>3 else []
                support.append([int(s[1]),seq,float(s[2])])
    assert len(points)==44
    save('history.json',points)
    return points
def matrix(r):
    n,k=r['n'],r['k']
    A=np.zeros((n+k,len(r['support'])),dtype=np.int16)
    x=[]
    for j,(key,seq,val) in enumerate(r['support']):
        for i in seq:A[r['ids'].index(i),j]+=1
        if key:A[n+r['keys'].index(key),j]=1
        x.append(val)
    x=np.array(x)
    assert np.max(abs(A@x-1))<1e-8 and x.min()>0
    return A,x


import subprocess, tempfile
from itertools import combinations_with_replacement
def plans(c):return (Q4+Q5) if c==3 else Q5
def compressed(A,n,c):
    # Map the set of customer rows to their distinct positive-column count vectors.
    u,ids,freq=np.unique(A[:n],axis=0,return_inverse=True,return_counts=True)
    ids=ids.ravel()
    keys=np.array(list(combinations_with_replacement(range(len(u)),c)),dtype=np.int16)
    ok=np.ones(len(keys),dtype=bool)
    for width in range(2,c+1):
        eq=keys[:,:1-width]==keys[:,width-1:]
        ok&=~np.any(eq & (freq[keys[:,:1-width]]<width),axis=1)
    return u,ids,keys[ok]
def output_oracle_input(points,path):
    with open(path,'w',encoding='ascii') as out:
        print(len(points),file=out)
        for r in points:
            A,x=matrix(r);n,k=r['n'],r['k']
            assert k>=2
            for c in (3,4):
                U,ids,keys=compressed(A,n,c)
                if c==3:
                    print(len(U),len(x),k,file=out)
                    print(*x,file=out)
                    print(*(np.arange(1,k+1)@A[n:]),file=out)
                    np.savetxt(out,U,fmt='%d')
                print(len(keys),len(plans(c)),file=out)
                for q,Q in plans(c):
                    P=weights(q)
                    if len(q)==4:P=np.column_stack([P,np.zeros(len(P),dtype=np.int16)])
                    elif c==3:P=P[P[:,3]>=P[:,4]]
                    print(Q,rhs(q,Q),len(P),file=out)
                    np.savetxt(out,P,fmt='%d')
                np.savetxt(out,keys,fmt='%d')
def oracle(points,output):
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/'input.txt'
        output_oracle_input(points,path)
        exe=HERE/('oracle.exe' if os.name=='nt' else 'oracle')
        subprocess.run([str(exe),str(path),str(output)],check=True)
def inputs():
    history=json.loads(Path('history.json').read_text(encoding='utf8'))
    points=json.loads(Path('supports.json').read_text(encoding='utf8'))
    return history+[r for r in points if r['fractional']]


@lru_cache(None)
def combos(n,c):return np.array(sets(n,c),dtype=np.int16)
def encode(T,n):
    return T.astype('int64')@(n**np.arange(T.shape[1]-1,-1,-1))
def verify_oracle(A,x,n,k,c,oracle_values,full):
    # Recheck by literal enumeration of vehicle subsets and ALL multiplier permutations.
    picks=np.arange(len(sets(n,c))) if full else np.unique(np.r_[np.argmax(oracle_values,axis=0),np.linspace(0,len(sets(n,c))-1,8,dtype=int)])
    for z,(q,Q) in enumerate(plans(c)):
        d=len(q)-c
        J=np.array([list(sets(n,c)[i])+[n+l for l in dset] for i in picks for dset in sets(k,d)],dtype=np.int16)
        direct=val(A,x,J,q,Q).reshape(len(picks),-1).max(axis=1)
        assert np.max(abs(direct-oracle_values[picks,z]))<1e-9
    return len(picks)*len(plans(c))
def features(A,x,n,k):
    a=(A[:n]>0).astype(float)
    together=(a*x)@a.T
    touch=(a@A[n:].T)>0
    vm=touch.astype('int64')@(1<<np.arange(k))
    scores=[];chosen=set()
    pairs=combos(n,2)
    for z in A[n:]:
        joint=(a*(x*z))@a.T
        single=joint.diagonal()
        s=np.round(np.minimum.outer(single,single)-joint,11)
        scores.append(s)
        v=s[tuple(pairs.T)]
        chosen.update(i for i in np.argsort(-v,kind='stable')[:H] if v[i]>0)
    S=np.max(scores,axis=0)
    co=np.round(together[tuple(pairs.T)],11)
    # Same optional repeat support for every search.
    for i in np.flatnonzero((A[:n]>1).any(axis=1)):
        candidates=np.flatnonzero((pairs==i).any(axis=1))
        chosen.add(candidates[np.argmax(co[candidates])])
    order=sorted(chosen,key=lambda i:(-S[tuple(pairs[i])],i))
    for i in np.argsort(-co,kind='stable'):
        if len(order)>=H:break
        if i not in chosen:order.append(i)
    return S,together>0,vm,pairs[order]
def priority(T,G,vm,d):
    # Exact connected-component test by all nontrivial bipartitions for d=1.
    c=T.shape[1]
    i,j,h=T.T[:3]
    a,b,z=G[i,j],G[i,h],G[j,h]
    if c==4:
        l=T.T[3]
        e,f,g=G[i,l],G[j,l],G[h,l]
        return ((a|b|e)&(a|z|f)&(b|z|g)&(e|f|g)&(b|e|z|f)&(a|e|z|g)&(a|b|f|g))
    connected=(a&b)|(a&z)|(b&z)
    if d==1:return connected
    # A prospective vehicle has to touch every component. At least two distinct
    # possibilities must exist. Only changes ranking, never restricts matching.
    X,Y,Z=vm[i],vm[j],vm[h]
    mask=np.select([connected,a,b,z],[X|Y|Z,(X|Y)&Z,(X|Z)&Y,(Y|Z)&X],default=X&Y&Z)
    return (mask&(mask-1))!=0
def index_maps(n,c):
    # Codes are unique on sorted sets of the same size.
    T=combos(n,c)
    return encode(T,n)
index_maps=lru_cache(None)(index_maps)
def extend(n,S,U):
    c=U.shape[1]+1
    children=np.empty((len(U),n,c),dtype=np.int16)
    children[:,:,:-1]=U[:,None,:]
    children[:,:,-1]=np.arange(n)
    valid=(children[:,:,:-1]!=children[:,:,[-1]]).all(axis=-1)
    idx=encode(np.sort(children[valid],axis=1),n)
    proposals=np.searchsorted(index_maps(n,c),np.unique(idx))
    T=combos(n,c)[proposals]
    score=sum(S[T[:,i],T[:,j]] for i,j in combinations(range(c),2))
    return proposals[np.argsort(-np.round(score,10),kind='stable')]
def rr(lists,cap):
    found=set();answer=[]
    rows=[iter(x) for x in lists]
    while rows and len(answer)<cap:
        nxt=[]
        for row in rows:
            for x in row:
                if x not in found:
                    found.add(x);answer.append(x);nxt.append(row)
                    break
            if len(answer)==cap:break
        rows=nxt
    return answer
def paths(n,c,seeds,S):
    all_seeds=[];generated=[]
    ext=combos(n,c-2)
    for seed in seeds:
        X=ext[((ext!=seed[0])&(ext!=seed[1])).all(axis=1)]
        Y=np.sort(np.column_stack([X,np.tile(seed,(len(X),1))]),axis=1)
        idx=np.searchsorted(index_maps(n,c),encode(Y,n))
        all_seeds.append(idx);generated.extend(idx)
    U=np.unique(generated)
    T=combos(n,c)[U]
    score=sum(S[T[:,i],T[:,j]] for i,j in combinations(range(c),2))
    order=np.argsort(-np.round(score,10),kind='stable')
    R=np.empty(len(U),dtype=int);R[order]=np.arange(len(U))
    lists=[np.sort(R[np.searchsorted(U,y)]) for y in all_seeds]
    return U[order],lists
def algorithms(n,c,d,B,feat,tree):
    S,G,vm,seeds=feat;seeds=seeds[:B]
    end=extend(n,S,seeds)
    if c==4:end=extend(n,S,combos(n,3)[end[:B]])
    base=end[:B]
    pr=priority(combos(n,c)[end],G,vm,d)
    last=np.r_[end[pr],end[~pr]][:B]
    pool,lists=tree
    ok=priority(combos(n,c)[pool],G,vm,d)
    good=pool[ok];bad=pool[~ok]
    plain_round=pool[rr(lists,B)]
    graph_round=rr([l[ok[l]] for l in lists],B)
    if len(graph_round)<B:graph_round+=rr([l[~ok[l]] for l in lists],B-len(graph_round))
    seqs={'beam':base,'last':last,'flat':pool[:B],'graph':np.r_[good,bad][:B],'round':plain_round,'combined':pool[graph_round]}
    for a in seqs.values():assert len(a)==len(set(a))==B
    return seqs
def swap(n,c,seq,V):
    # Same evaluation budget. First half for initial candidates, remainder
    # for first-improvement single replacements. Never use unqueried values.
    B=len(seq);xs=list(seq[:B//2]);seen=set(xs)
    first=sorted(xs,key=lambda i:(-round(float(V[i]),10),i))
    for current in first:
        while len(xs)<B:
            old=sets(n,c)[current];adj=[]
            for i in old:
                for j in range(n):
                    if j not in old:adj.append(tuple(sorted((set(old)-{i})|{j})))
            near=np.searchsorted(index_maps(n,c),encode(np.array(sorted(adj)),n))
            improved=False
            for j in near:
                if j not in seen:
                    xs.append(j);seen.add(j)
                if len(xs)==B:return xs
                if V[j]>V[current]+EPS:
                    current=j;improved=True;break
            if not improved:break
    xs.extend(i for i in seq if i not in seen)
    return xs[:B]


def summary():
    with open('detail.csv',newline='',encoding='utf8') as f:
        rows=list(csv.DictReader(f))
    groups=defaultdict(list)
    for r in rows:
        p=r['panel'];g=r['phase'];c=r['c']+'+'+r['d'];b=int(r['B']);s=int(r['swap']);m=r['rule']
        for lvl in ['all',c,c+'/'+r['template']]:
            groups[p,g,lvl,b,s,m].append(r)
    fields='panel phase composition budget swap method positive_tasks found best loss positive_sets hits recall'.split()
    with open('summary.csv','w',newline='',encoding='utf8') as f:
        wr=csv.writer(f);wr.writerow(fields)
        for keys,rows1 in sorted(groups.items()):
            positive=[r for r in rows1 if float(r['oracle'])>EPS]
            def add(name):return sum(int(r[name]) for r in positive)
            n=len(positive)
            line=[*keys,n,add('hit'),add('best'),round(sum(float(r['regret']) for r in positive)/max(1,n),6),add('positive_sets'),add('hit_sets'),round(add('hit_sets')/max(1,add('positive_sets')),6)]
            wr.writerow(line)
            if keys[2]=='all' and n:print(*line)
def paired(panel='rc103',phase='replay',budget=64,swap=0):
    groups=defaultdict(dict)
    with open('detail.csv',newline='',encoding='utf8') as f:
        for r in csv.DictReader(f):
            if r['panel']==panel and r['phase']==phase and int(r['B'])==budget and int(r['swap'])==swap and float(r['oracle'])>EPS:
                groups[r['id'],r['c'],r['d'],r['template']][r['rule']]=r
    for which in ['31','32','41','all','repeat','binary','8','9']:
        G=[g for k,g in groups.items() if which=='all' or k[1]+k[2]==which or k[0][0]==which or (which=='repeat' and g['beam']['repeat']=='1') or (which=='binary' and g['beam']['repeat']=='0')]
        if not G:continue
        print(panel,phase,budget,swap,which,len(G))
        for m in G[0]:
            def v(g,key):return max(0,float(g[key]['selected']))
            delta=[v(g,m)-v(g,'beam') for g in G]
            print(m,*(sum(int(g[m][t]) for g in G) for t in ['hit','best']),sum(y>EPS for y in delta),sum(y<-EPS for y in delta),round(np.mean([v(g,m) for g in G]),6),round(np.mean([float(g[m]['oracle']) for g in G]),6))


def tables(points,fp):
    checked=0;total=0
    with open(fp,'rb') as f,open('detail.csv','w',newline='',encoding='utf8') as out:
        wr=csv.writer(out)
        wr.writerow('panel id phase c d template B swap rule oracle selected positive_sets hit_sets hit best regret repeat seeds'.split())
        for h,r in enumerate(points):
            n,k=r['n'],r['k']
            A,x=matrix(r)
            feat=features(A,x,n,k)
            historical=r['panel']=='rc103'
            budgets=(16,64,128) if historical else BUDGETS
            for c in (3,4):
                U,ids,keys=compressed(A,n,c)
                K=encode(keys,n)
                codes=encode(np.sort(ids[combos(n,c)],axis=1),n)
                ix=np.searchsorted(K,codes)
                assert np.all(K[ix]==codes)
                raw=np.fromfile(f,dtype=np.float64,count=len(keys)*len(plans(c))).reshape(len(keys),-1)
                Vs=raw[ix]
                checked+=verify_oracle(A,x,n,k,c,Vs,not historical)
                total+=Vs.size
                targets=Vs.max(axis=0)
                npos=(Vs>EPS).sum(axis=0)
                for B in budgets:
                    tree=paths(n,c,feat[-1][:B],feat[0])
                    schemes={d:algorithms(n,c,d,B,feat,tree) for d in ([1,2] if c==3 else [1])}
                    for z,(q,Q) in enumerate(plans(c)):
                        d=len(q)-c
                        V=Vs[:,z]
                        opt=targets[z]
                        for rule,seq in schemes[d].items():
                            for local in (0,1):
                                if local and rule not in ['beam','last','graph','combined']:continue
                                ids2=swap(n,c,seq,V) if local else seq
                                assert len(set(ids2))==B
                                found=V[ids2]
                                top=found.max()
                                assert top<=opt+EPS
                                gap=max(0.,opt)-max(0.,top)
                                wr.writerow([r['panel'],r['id'],r['phase'],c,d,q+'/'+str(Q),B,local,rule,round(opt,10),round(top,10),
                                           npos[z],int((found>EPS).sum()),int(top>EPS),int(opt>EPS and top>=opt-EPS),
                                           round(gap,10),int(A.max()>1),min(B,len(feat[-1]))])
            if h%12==0: print('checked',h+1,r['id'],flush=True)
        assert f.read(1)==b''
    print('Total C-template evaluations, literal rechecks:',total,checked,flush=True)
def main():
    if sys.argv[1]=='--replay':points=inputs()
    else:
        root=Path(sys.argv[1]).resolve()
        historical(root)
        generate(root)
        points=inputs()
    with tempfile.TemporaryDirectory() as td:
        dst=Path(td)/'oracle.bin'
        oracle(points,dst)
        tables(points,dst)
    summary()
if __name__=='__main__':
    main()
