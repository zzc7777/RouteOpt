"""Sensitivity to lexicographic ties. Relabel identifiers only, not LP supports."""
from compare import *
def run(fp):
    P=inputs()
    rows=[]
    with open(fp,'rb') as f:
        for r in P[:44]:
            A,x=matrix(r);n,k=r['n'],r['k']
            trials=[np.arange(n)]+[np.random.default_rng(51000+i).permutation(n) for i in range(5)]
            groups=[features(np.vstack([A[o],A[n:]]),x,n,k) for o in trials]
            for c in [3,4]:
                u,ids,keys=compressed(A,n,c)
                K=encode(keys,n)
                V=np.fromfile(f,dtype=np.float64,count=len(keys)*len(plans(c))).reshape(len(keys),-1)
                for t,(o,(S,G,vm,seeds)) in enumerate(zip(trials,groups)):
                    end=extend(n,S,seeds)
                    if c==4:end=extend(n,S,combos(n,3)[end[:64]])
                    T=combos(n,c)[end]
                    for d in ([1,2] if c==3 else [1]):
                        pr=priority(T,G,vm,d)
                        for name,sel in [('beam',T[:64]),('last',np.vstack([T[pr],T[~pr]])[:64])]:
                            I=np.searchsorted(K,encode(np.sort(ids[o[sel]],axis=1),n))
                            for j,(q,Q) in enumerate(plans(c)):
                                if len(q)-c!=d:continue
                                v=V[I,j].max();z=V[:,j].max()
                                rows.append([t,r['id'],name,c,d,q+'/'+str(Q),int(v>EPS),int(v>=z-EPS),max(0.,v)])
    with open('ties.csv','w',encoding='utf8',newline='') as f:
        w=csv.writer(f);w.writerow('order id rule c d template found best positive_max'.split());w.writerows(rows)
    for t in range(6):
        for name in ('beam','last'):
            z=np.array([r[6:] for r in rows if r[0]==t and r[2]==name])
            print(t,name,len(z),z[:,0].sum(),z[:,1].sum(),z[:,2].mean())
if __name__=='__main__':
    with tempfile.TemporaryDirectory() as td:
        dst=Path(td)/'oracle.bin'
        oracle(inputs()[:44],dst)
        run(dst)
