from compare import *
def more(path):
    results=list(csv.DictReader(open('detail.csv',encoding='utf8')))
    for panel,phase,B in [('rc103','replay',64),('synthetic','weighted',8)]:
        top=defaultdict(lambda: [0.,0.,0.])
        for row in results:
            if (row['panel'],row['phase'],int(row['B']),int(row['swap']))!=(panel,phase,B,0):continue
            if row['rule'] not in ['beam','last']:continue
            r=top[row['id']];j=1+(row['rule']=='last')
            r[0]=max(r[0],float(row['oracle']));r[j]=max(r[j],float(row['selected']))
        gain=[]
        for r in inputs():
            if r['panel']!=panel or r['phase']!=phase:continue
            A,x=matrix(r);n,k=r['n'],r['k']
            small=val(A,x,allrows(n,k,2,1),'111',2).max()
            gain.append(np.array(top[r['id']])-max(0.,small))
        print(panel,'strictly stronger than best mixed pair at point (oracle,beam,last)',(np.array(gain)>EPS).sum(axis=0))
    r=next(v for v in inputs() if v['panel']=='rc103' and v['id']=='9-15')
    n,k=r['n'],r['k'];A,x=matrix(r)
    S,G,vm,seeds=features(A,x,n,k)
    print('9-15 seeds',seeds+1,'positive pairs',np.sum(S>0)//2)
    with open(path,'rb') as f:
        for a in inputs()[:44]:
            A0,x0=matrix(a)
            for c in [3,4]:
                u,ids,keys=compressed(A0,a['n'],c)
                V=np.fromfile(f,dtype=np.float64,count=len(keys)*len(plans(c))).reshape(len(keys),-1)
                if a['id']!='9-15':continue
                T=combos(n,c)
                V=V[np.searchsorted(encode(keys,n),encode(np.sort(ids[T],axis=1),n))]
                end=extend(n,S,seeds)
                if c==4:end=extend(n,S,combos(n,3)[end[:64]])
                for j,(q,Q) in enumerate(plans(c)):
                    d=len(q)-c;pr=priority(T[end],G,vm,d)
                    last=np.r_[end[pr],end[~pr]]
                    if V[last[:64],j].max()>EPS:continue
                    good=V[:,j]>EPS
                    withseed=np.logical_or.reduce([((T==i).any(axis=1)&(T==l).any(axis=1)) for i,l in seeds])
                    allpairs=np.logical_or.reduce([((T==i).any(axis=1)&(T==l).any(axis=1)) for i,l in zip(*np.where(np.triu(S)>0))])
                    print(c,q,Q,'violated / contains seed / reachable / first rank / any positive pair',good.sum(),sum(good&withseed),good[last].sum(),np.flatnonzero(good[last])[:1]+1,int(sum(good&allpairs)))
            if a['id']=='9-15':break
if __name__=='__main__':
    if len(sys.argv)>1:more(sys.argv[1])
    else:
        with tempfile.TemporaryDirectory() as td:
            dest=Path(td)/'oracle.bin'
            oracle(inputs()[:44],dest)
            more(dest)
