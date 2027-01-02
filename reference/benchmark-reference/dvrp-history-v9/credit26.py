"""Training labels for a change in the value of serving a customer.

Use only the registered training parents. Previous plans, previous customer
prices and the current disclosure define the reference. The *offline* target
is the closest vector tight on the current root LP support and feasible for
all order repairs; only this restricted face is used. A root LP row need not
have a unique dual price. Neither the target nor any cost bound is deployed.
"""
from exchange26 import (HERE,OUT,V8,REPEAT,EPS,INNER,f,pr,prior,os,np,req,
                        rankcheck25,checker,repaired,isfinite)
from family26 import current,decode,validate,checked_witness,EXE
from collections import Counter
import argparse
import itertools
import time

MANIFEST='506a4c4181eecc761cd69337ff3a1b2b2f9b3ffc28fca87dc707cd368faf3a33'
SET='fdba3449908e7e421d67a6f4480663b587edd37e6bc4333887850bc27b443afb'
TP=2.e-6

def training():
    fit=f.read(V8/'models/repeatp/fit.json')
    m=fit['manifest']
    req(fit['teacher_index']==prior.PIN and fit['model']==REPEAT and
        m['inputs']==MANIFEST and m['edits']==SET and set(fit['inner'])==INNER and
        f.sha(prior.LAB/'active/manifest.json')==prior.PIN,'unexpected original training sample')
    homes=[p.parent for p in (rankcheck25.OUT/'actions').glob('*/dump.json') if f.read(p)==m]
    req(len(homes)==1,'lost training export')
    src=homes[0]/'examples.json'
    edits=homes[0]/m['where']/'edits.txt'
    req(f.sha(src)==MANIFEST and f.sha(edits)==SET,'training inputs changed')
    counts=Counter()
    with edits.open('rb') as stream:
        for i,v in itertools.groupby(stream,key=lambda s:int(s.split(b' ',1)[0])):
            counts[i]+=sum(1 for _ in v)
    # Same eligibility as the frozen prior comparison. No timing filter.
    raw=f.read(src)
    data=[r for i,r in enumerate(raw)if counts[i]>=2]
    req(len(raw)==505 and len(data)==502 and len(set(r[0]for r in data))==23 and
        len(set(r[1]for r in data))==502 and sum(r[0]in INNER for r in data)==183 and
        all(r[0]==r[1].split('_')[0] and pr.SPLIT[r[0]]=='train'for r in data),'group split')
    return data

def locate(info):
    parent,key,digest,x,hashes=info
    req(parent==key.split('_')[0] and pr.SPLIT[parent]=='train','not a training mother')
    path=prior.LAB/'inputs'/(pr.checked(key)+'.dat')
    req(f.sha(path)==digest,'training state mismatch')
    root=prior.LAB/'teach'/key
    rec=f.read(root/'record.json')
    req(rec['parent']==parent and rec['split']=='train' and rec['block']==key and
        rec['sha']==digest and rec['files']==hashes,'training receipt mismatch')
    w=root/rec['folder']
    req(w.resolve()==w and w.parent==root and
        all(f.sha(w/name)==hashes[name]for name in ('prices.csv','stages.csv','target17.txt')),
        'training LP record mismatch')
    return path,w

def old_duals(path):
    raw=path.read_text('ascii').splitlines()
    n,m,p,k,h=map(int,raw[0].split()[6:11])
    start=n+m+p+k+2
    v={int(i):float(y) for i,y in (t.split()for t in raw[start:start+h])}
    req(len(v)==h and all(isfinite(y)for y in v.values()),'old dual identity')
    return v

def rowids(starts,cust):
    return [*sorted(cust),*[-k for k in sorted(starts) if k]]

def baseline(parts,cost,last):
    """Exact balance on every old route AND the cheapest feasible insertion.

    These are reference values used for ranking, not an LP certificate.
    """
    plan,x,starts,cust=parts[:4]
    req(set(cust)-set(last)=={x},'unrecognized prior coverage')
    b={i:last[i] for i in cust if i!=x}
    dispatch=repaired(cost,plan,x,starts,cust)
    for k,q in plan:
        gap=cost(k,q)-sum(b[i] for i in q)
        if k:b[-k]=gap
        else:
            for i in q:b[i]+=gap/len(q)
    b[x]=sum(cost(*r) for r in dispatch)-sum(cost(*r) for r in plan)
    req(set(b)==set(rowids(starts,cust)) and all(isfinite(v)for v in b.values()),'row balance')
    req(all(abs(cost(k,q)-sum(b[i]for i in q)-b.get(-k,0.))<1.e-6 for k,q in plan+dispatch),
        'unbalanced reference')
    return b,dispatch

def row(k,q,ids):
    r=np.zeros(len(ids))
    if k:r[ids[-k]]=1.
    for i in q:r[ids[i]]+=1.
    return r

def as_prices(keys,v):
    return 0,{k:float(t)for k,t in zip(keys,v)if k>0},{-k:float(t)for k,t in zip(keys,v)if k<0}

def basis(folder,starts,cust,depot,keys):
    """Read positive LP weights. Count repeated visits with multiplicity."""
    raw=(folder/'target17.txt').read_text('ascii').splitlines()
    target=float(raw[0].split()[1])
    support=[];w=[];rows=[];rhs=[]
    ids={i:j for j,i in enumerate(keys)}
    for line in raw[1:]:
        a,k,*q=line.split()
        k=int(k);q=tuple(map(int,q))
        w.append(float(a));support.append((k,q))
        rows.append(row(k,q,ids))
        rhs.append(f.visit(starts[k],q,cust,depot)[0])
    E=np.stack(rows);c=np.array(rhs)
    dy,du=prior.end_prices(folder,support,starts,cust,depot)
    terminal=np.array([dy[k] if k>0 else du[-k]for k in keys])
    req(min(w)>0 and np.max(np.abs(np.asarray(w)@E-1))<2.e-5 and
        abs(np.dot(c,w)-target)<2.e-4 and np.max(np.abs(E@terminal-c))<2.e-4 and
        abs(terminal.sum()-target)<2.e-4,'training root support mismatch')
    return E,c,terminal,target,support,w

def ordinary(starts,cust,cost,plans):
    cand=[*plans]
    for k in starts:
        if k:cand.append((k,()))
        cand.extend((k,(i,))for i in cust)
    return [(r,cost(*r)) for r in dict.fromkeys(cand)if isfinite(cost(*r))]


def nearest_affine(b,E,c):
    z=b+np.linalg.lstsq(E,c-E@b,rcond=1.e-10)[0]
    _,s,vt=np.linalg.svd(E,full_matrices=True)
    Z=vt[int((s>1.e-9).sum()):].T
    req(np.max(np.abs(E@z-c))<TP and (not Z.size or np.max(np.abs(E@Z))<TP),'affine residual')
    return z,Z

def restricted(z,Z,A,d,feasible):
    """Independent KKT check, including non-negative active multipliers."""
    from scipy.optimize import minimize,lsq_linear
    C=A@Z;h=d-A@z
    if np.min(h)>=-TP:return z.copy(),0.
    req(Z.shape[1]>0 and np.max(A@feasible-d)<=2.e-4,'inconsistent support rows')
    x0=Z.T@(feasible-z)
    # Scale variables, not just the objective. Rows already implied by
    # the support equations can be O(1e-15) on the null space. Retain
    # them in the independent feasibility check, not the SLSQP Jacobian.
    norm=np.linalg.norm(C,axis=1)
    free=norm>1.e-10
    req(free.any()and (h[~free]>=-TP).all(),'inconsistent dependent inequality')
    W=C[free]/norm[free,None]
    zeta=h[free]/norm[free]
    error=[]
    for scale in (1.,max(1.,float(np.linalg.norm(x0)))):
        out=minimize(lambda u:np.dot(u,u)*.5,x0/scale,jac=lambda u:u,
                     constraints=[{'type':'ineq','fun':lambda u:zeta/scale-W@u,'jac':lambda u:-W}],
                     method='SLSQP',options={'ftol':1.e-12,'maxiter':400})
        trial=out.x*scale
        if not np.isfinite(trial).all():continue
        active=free & ((h-C@trial)<5.e-6)
        if not active.any():continue
        H=C[active].T
        # Remove any tangent residual with an orthogonal projection onto
        # the identified face. Both candidates must pass the same KKT test.
        polish=np.linalg.lstsq(H.T,h[active],rcond=1.e-10)[0]
        for t in (polish,trial):
            gap=h-C@t
            if not np.isfinite(t).all()or gap.min()<-TP:continue
            dual=lsq_linear(H,-t,bounds=(0.,np.inf),method='bvls',tol=1.e-11,max_iter=1000)
            err=float(np.linalg.norm(H@dual.x+t)/(1.+np.linalg.norm(t)))
            if (np.min(dual.x)>=-1.e-8 and err<1.e-5 and
                abs(gap[active]@dual.x)<1.e-4*(1.+np.dot(t,t))):
                return z+Z@t,err
            error.append(err)
    raise ValueError('unverified projection '+str(error))

def project(parts,keys,cost,base,E,c,terminal,target,units):
    # A small active set suffices. No need to enumerate the exponentially
    # many subsequences. Price every maximal parent for the offline check.
    x=parts[1];orders=parts[-1]
    ids={i:j for j,i in enumerate(keys)}
    z,Z=nearest_affine(base,E,c)
    placed={};err=0.
    clean=z.copy()
    A=np.stack([row(k,q,ids)for (k,q),v in units])
    d=np.array([v for r,v in units])
    req(np.max(A@terminal-d)<2.e-4,'unclosed basic column')
    def add(r,v):
        sig=(r[0],tuple(sorted(r[1])))
        if sig in placed and placed[sig][1]<=v+1.e-9:return False
        placed[sig]=(row(*r,ids),float(v))
        return True
    for step in range(80):
        price=as_prices(keys,clean)
        table=decode(parts,[price],1)[0]
        count=0
        for i in np.flatnonzero((A@clean-d)>TP):
            r,v=units[i];count+=add(r,v)
        for j in np.flatnonzero(table['rc']<-TP):
            r=checked_witness(table[j],orders[j],x,price,1,cost)
            count+=add(r,cost(*r))
        gap=max(0.,float((A@clean-d).max()),-float(table['rc'].min()))
        if gap<=TP:
            req(abs(clean.sum()-target)<2.e-4 and
                np.max(np.abs(E@clean-c))<=TP and
                np.linalg.norm(clean-base)<=np.linalg.norm(terminal-base)+1.e-4,
                'closest label not corroborated')
            return clean,dict(rounds=step+1,rows=len(placed),kkt=err,gap=gap)
        req(count>0,'projection stuck at '+str(gap))
        H,g=zip(*placed.values())
        clean,err=restricted(z,Z,np.stack(H),np.array(g),terminal)
    raise RuntimeError('teacher separation did not converge')


def label(info):
    path,folder=locate(info)
    parent,key=info[:2]
    parts=current(path)
    plan,x,starts,cust,depot=parts[:5]
    req(x==info[3],'event mismatch')
    cost=checker(starts,cust,depot)
    b,dispatch=baseline(parts,cost,old_duals(path))
    keys=rowids(starts,cust)
    base=np.array([b[i]for i in keys])
    E,c,terminal,target,support,w=basis(folder,starts,cust,depot,keys)
    units=ordinary(starts,cust,cost,plan+dispatch)
    y,extra=project(parts,keys,cost,base,E,c,terminal,target,units)
    return dict(parent=parent,key=key,inner=parent in INNER,sig=info[2],n=len(cust),x=x,
                keys=keys,reference=base.tolist(),projected=y.tolist(),closed=terminal.tolist(),
                target=target,starts=len(starts),price_drift=float(np.linalg.norm(y-base)),
                terminal_drift=float(np.linalg.norm(terminal-base)),cheap_surcharge=float(base.sum()-target),
                **extra)

def source():
    return {p:f.sha(HERE/p)for p in ('credit26.py','family26.py','order26.py',
             'exchange26.py','order_dp26.hpp','order_dp26.cpp')}

def data_dir(name):
    req(name and name.isascii() and name.isalnum(),'invalid study key')
    p=OUT/'values'/name
    req(p.resolve()==p,'unexpected output redirection')
    return p

def describe(d):
    for inner in (False,True):
        group=[a for a in d if a['inner']==inner]
        if not group:continue
        print('inner' if inner else 'fit',len(group),'parents',len(set(a['parent']for a in group)),
              'changed',sum(a['price_drift']>1.e-4 for a in group),
              'reference_optimum',sum(a['cheap_surcharge']<1.e-4 for a in group))
        for field in ('n','price_drift','terminal_drift','rounds','rows','gap','kkt'):
            x=np.array([a[field]for a in group])
            print(field,*[format(v,'.6g')for v in [x.min(),np.median(x),x.mean(),x.max()]])

def generate(name,limit=0):
    import scipy
    start=time.perf_counter();validate()
    raw=training()
    p=data_dir(name)
    spec=dict(source=source(),decoder=f.sha(EXE),index=prior.PIN,sample=MANIFEST,eligible=SET,
              fields=sorted(INNER),limit=limit,scipy=scipy.__version__,numpy=np.__version__)
    req(limit>=0,'negative limit')
    if limit:raw=raw[:limit]
    if p.exists():req(f.read(p/'plan.json')==spec,'different target specification')
    else:
        p.mkdir(parents=True)
        (p/'plan.json').write_bytes(f.encoded(spec))
    records=[]
    for i,info in enumerate(raw):
        path=p/(pr.checked(info[1])+'.json')
        if path.exists():
            result=f.read(path)
            req(result['sig']==info[2] and result['parent']==info[0] and
                result['key']==info[1] and result['inner']==(info[0] in INNER),'changed label')
        else:
            try:result=label(info)
            except Exception:
                print('Failure in',i,info[1],flush=True)
                raise
            with path.open('xb')as fh:fh.write(f.encoded(result))
        records.append(result)
        if (i+1)%50==0:print(i+1,'of',len(raw),round(time.perf_counter()-start,1),'s',flush=True)
    req(spec['source']==source(),'label code changed during the run')
    tag=f.digest(f.encoded(records))
    done=p/'done.json'
    manifest=dict(plan=f.sha(p/'plan.json'),labels=tag,count=len(records))
    if done.exists():req(f.read(done)==manifest,'modified target set')
    else:
        with done.open('xb')as fh:fh.write(f.encoded(manifest))
    print('labels',tag,'seconds',round(time.perf_counter()-start,2))
    describe(records)

def load(name):
    validate()
    p=data_dir(name);cfg=f.read(p/'plan.json');proof=f.read(p/'done.json')
    req(cfg['limit']==0 and cfg['source']==source() and cfg['decoder']==f.sha(EXE) and
        cfg['index']==prior.PIN and cfg['sample']==MANIFEST and cfg['eligible']==SET
        and proof['plan']==f.sha(p/'plan.json') and proof['count']==502,'wrong training labels')
    raw=training()
    rec=[f.read(p/(pr.checked(r[1])+'.json'))for r in raw]
    req(f.digest(f.encoded(rec))==proof['labels'],'label hash')
    for a,b in zip(rec,raw,strict=True):
        req(a['sig']==b[2] and a['parent']==b[0] and a['key']==b[1] and
            a['inner']==(b[0] in INNER) and a['x']==b[3],'misaligned training data')
    return raw,rec

def selfcheck():
    E=np.array([[1.,1.,1.],[2.,2.,2.]])
    c=np.array([6.,12.])
    z,Z=nearest_affine(np.array([7.,1.,1.]),E,c)
    req(np.allclose(z,[6.,0.,0.]),'projection of references')
    H=np.array([[1.,0.,0.],[1.,0.,0.],[0.,1.,0.]])
    d=np.array([2.,2.,4.])
    y,g=restricted(z,Z,H,d,np.array([1.,2.,3.]))
    req(np.allclose(y,[2.,2.,2.]) and g<1.e-6,'KKT projection')
    # Old projected route and one empty external return.
    src={0:(0.,0.,0.,10.),1:(3.,0.,0.,2.)}
    depot=(0.,0.,60.);cust={i:(float(i),0.,1.,0.,40.,1.)for i in [3,2,4]}
    b,r=baseline(([(0,(2,3)),(1,())],4,src,cust),checker(src,cust,depot),{2:1.,3:1.})
    req(b=={2:3.,3:3.,4:2.,-1:3.},'initial balancing example')
    req(row(1,(2,3,2),{2:0,3:1,-1:2}).tolist()==[2.,1.,1.],'cyclic incidence')
    print('Prior balance, empty return, rank-deficient support and projection KKT passed.')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('selfcheck','generate','status'))
    parser.add_argument('name',nargs='?',default='start')
    parser.add_argument('--limit',type=int,default=0)
    args=parser.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    selfcheck()
    if args.action=='generate':generate(args.name,args.limit)
    if args.action=='status':describe(load(args.name)[1])
