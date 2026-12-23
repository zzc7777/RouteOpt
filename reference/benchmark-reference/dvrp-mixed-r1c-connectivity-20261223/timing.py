"""Paired timings: masks/seed features + candidate ranking + literal scoring. Does not query the oracle while choosing."""
from compare import *
def run(A,x,n,k,B,use_graph):
    t=time.perf_counter()
    S,G,vm,seeds=features(A,x,n,k)
    tri=extend(n,S,seeds[:B])
    quad=extend(n,S,combos(n,3)[tri[:B]])
    picks={}
    for c,d,end in [(3,1,tri),(3,2,tri),(4,1,quad)]:
        if use_graph:
            p=priority(combos(n,c)[end],G,vm,d)
            end=np.r_[end[p],end[~p]]
        picks[c,d]=combos(n,c)[end[:B]]
    mid=time.perf_counter()
    best=[]
    for (c,d),T in picks.items():
        ext=n+combos(k,d)
        J=np.column_stack([np.repeat(T,len(ext),axis=0),np.tile(ext,(B,1))])
        for q,Q in plans(c):
            if len(q)==c+d:
                best.append(val(A,x,J,q,Q).max())
    return mid-t,time.perf_counter()-t,best
def timing():
    R=inputs()[:44]
    # Do not use any precomputed V to select or price the candidates.
    for r in [R[0],R[-1]]:
        for v in (False,True):run(*matrix(r),r['n'],r['k'],64,v)
    lookup={}
    for r in csv.DictReader(open('detail.csv',newline='',encoding='utf8')):
        if r['panel']=='rc103' and r['swap']=='0' and r['B']=='64' and r['rule'] in ['beam','last']:
            lookup.setdefault((r['id'],r['rule']),[]).append(float(r['selected']))
    rows=[]
    for j,r in enumerate(R):
        A,x=matrix(r)
        for use in (j%2==0,j%2!=0):
            name='last' if use else 'beam'
            sel,wall,best=run(A,x,r['n'],r['k'],64,use)
            assert np.max(abs(np.array(best)-lookup[r['id'],name]))<1e-8
            rows.append([r['id'],name,sel,wall])
    for m in ['beam','last']:
        print(m,np.sum([t[2:] for t in rows if t[1]==m],axis=0),np.median([t[2:] for t in rows if t[1]==m],axis=0))
    with open('timing.csv','w',newline='',encoding='utf8') as f:
        w=csv.writer(f);w.writerow(['id','method','generation_seconds','whole_seconds']);w.writerows(rows)
if __name__=='__main__':timing()
