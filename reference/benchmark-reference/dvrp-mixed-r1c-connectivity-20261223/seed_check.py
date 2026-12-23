"""Post-hoc seed truncation diagnosis, only on historical supports."""
import compare as base
from compare import *
def check(fp):
    rows=[]
    with open(fp,'rb') as f:
        for r in inputs()[:44]:
            A,x=matrix(r);n=r['n'];k=r['k']
            base.H=3
            S,G,vm,orig=features(A,x,n,k)
            # Only add positive pairs, never add zero-score pairs beyond original padding.
            allpairs=sorted(set(tuple(p) for p in orig)|set(zip(*np.where(np.triu(S)>0))),key=lambda p:(-S[p],p))
            for c in (3,4):
                u,ids,keys=compressed(A,n,c)
                K=encode(keys,n)
                V=np.fromfile(f,dtype=np.float64,count=len(keys)*len(plans(c))).reshape(len(keys),-1)
                for name,seeds in [('original',orig),('wider',np.array(allpairs,dtype=np.int16))]:
                    for B in [16,64,128]:
                        end=extend(n,S,seeds[:B])
                        if c==4:end=extend(n,S,combos(n,3)[end[:B]])
                        T=combos(n,c)[end]
                        for d in ([1,2] if c==3 else [1]):
                            pr=priority(T,G,vm,d)
                            sel=np.vstack([T[pr],T[~pr]])[:B]
                            assert len(sel)==B
                            I=np.searchsorted(K,encode(np.sort(ids[sel],axis=1),n))
                            for j,(q,Q) in enumerate(plans(c)):
                                if len(q)-c!=d:continue
                                v=V[I,j].max();z=V[:,j].max()
                                rows.append([B,r['id'],name,c,d,q+'/'+str(Q),min(len(seeds),B),int(v>EPS),int(v>=z-EPS),max(0.,v)])
    with open('seeds.csv','w',encoding='utf8',newline='') as f:
        w=csv.writer(f);w.writerow('B id rule c d template seeds found best positive_max'.split());w.writerows(rows)
    for t in (16,64,128):
        for name in ('original','wider'):
            z=np.array([r[6:] for r in rows if r[0]==t and r[2]==name])
            print(t,name,len(z),z[:,0].mean(),z[:,1].sum(),z[:,2].sum(),z[:,3].mean(),[(r[1],r[5])for r in rows if r[0]==t and r[2]==name and r[7]==0][:5])
if __name__=='__main__':
    if len(sys.argv)>1:check(sys.argv[1])
    else:
        with tempfile.TemporaryDirectory() as td:
            dest=Path(td)/'oracle.bin'
            oracle(inputs()[:44],dest)
            check(dest)
