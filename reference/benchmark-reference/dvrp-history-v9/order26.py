"""What was still discovered by exact pricing after cold heuristic calls?

Training fold only. Match actual submitted, elementary multi-stop routes
against order-preserving repairs of real preceding columns. A membership
test below is structural. It neither runs a solver nor assumes preservation
of a prior proof or prices after an intervention.
"""
import argparse
from collections import Counter,defaultdict
import hashlib

from exchange26 import (train_points,old,prior,pr,f,req,signature,projected,
                        repaired,checker,INNER,np,EPS,isfinite,os)


def templates(path,cust,fresh):
    lines=path.read_text('ascii').splitlines()
    n,m,p,k=map(int,lines[0].split()[6:10])
    req(n==len(cust),'wrong physical state')
    orders={}
    for j,row in enumerate(lines[n+m+2:n+m+2+p+k]):
        key,size,*seq=map(int,row.split()[0 if j<p else 2:])
        req(len(seq)==size and fresh not in seq,'corrupt previous column')
        q=tuple(dict.fromkeys(i for i in seq if i in cust))
        if q:orders[q]=orders.get(q,False) or j<p
    return orders


class InOrder:
    """Bit i marks a prior order, not an arbitrary edge.

    After canonical first-occurrence projection all symbols in an order
    are unique. Intersecting the masks of consecutive precedence relations
    in a query is exactly its set of supporting parent orders.
    """
    def __init__(self,orders):
        self.orders=list(orders)
        self.plan=0
        self.bits=defaultdict(int)
        self.before=defaultdict(int)
        for index,q in enumerate(self.orders):
            req(q and len(set(q))==len(q),'expected distinct old visits')
            bit=1<<index
            if orders[q]:self.plan|=bit
            for j,v in enumerate(q):
                self.bits[v]|=bit
                for a in q[:j]:self.before[a,v]|=bit

    def parents(self,q):
        if not q:return 0
        out=self.bits[q[0]]
        for i,j in zip(q,q[1:]):
            out &= self.before[i,j]
            if not out:break
        return out

    def insert_one(self,q):
        if len(q)<3:return 0
        out=0
        for j in range(len(q)):
            out |= self.parents(q[:j]+q[j+1:])
        return out

    def split(self,q):
        # At least two old customers on each side. Two orders can coincide.
        for j in range(2,len(q)-1):
            if self.parents(q[:j]) and self.parents(q[j:]):return True
        return False


def additions(folder,passes):
    """Root-only writer format, adaptive11.hpp, Early9::note/finish."""
    raw=(folder/'added.bin').read_bytes()
    req(len(raw)%4==0,'truncated int32')
    v=np.frombuffer(raw,dtype='<i4')
    i=0
    for info in passes:
        it,level,count=[int(info[k]) for k in ('iter','level','add')]
        req(level in (0,1,2) and count>=0,'invalid call')
        rows=[]
        for _ in range(count):
            req(i+4<=len(v) and int(v[i])==it and int(v[i+1])==level,'shifted pricing trace')
            key,size=int(v[i+2]),int(v[i+3]);i+=4
            req(0<=size<=len(v)-i,'bad sequence')
            if level==2:rows.append((key,tuple(v[i:i+size].tolist())))
            i+=size
        yield rows
    req(i==len(v),'unaccounted additions')


def inspect(item,audited=None):
    parent,key,x,path,hashes,edits,z=item
    stamp=prior.LAB/'teach'/key
    folder=stamp/f.read(stamp/'record.json')['folder']
    a,t,active,hits=old.opportunities(key,hashes,edits,z)
    passes=f.rows(folder/'passes.csv')
    # Original hashes exclude these two ancillary files. Align call
    # counts, phase totals and signed prices, and issue a new audit hash.
    # This cannot retroactively authenticate the earlier writing process.
    # Early9::capture writes COST pricing only, while save() accumulates
    # feasibility pricing too. In this fixed training archive each extra
    # phase-I LP preceding feasibility closure has a single LIGHT pass.
    by_level=Counter(int(v['level'])for v in passes)
    delta=tuple(int(a['root_'+k])-by_level[i]for i,k in enumerate(('light','heavy','exact')))
    phase=int(a['root_phase1'])
    req(phase in (1,2) and delta==(phase-1,0,0),'unaccounted pricing level')
    price_diff=float(a['root_price'])-sum(float(u['pricing']) for u in passes)
    req(abs(price_diff)<1.e-7 if phase==1 else
        0.<=price_diff<=float(a['light_s'])+1.e-7,'uncorroborated pricing total')
    for exact,label in [(True,'xadd'),(False,'hadd')]:
        adds=sum(int(u['add'])for u in passes if (int(u['level'])==2)==exact)
        req(adds==int(a[label]),'original root addition count mismatch')
    if audited is not None:
        audited[key]=(f.sha(folder/'passes.csv'),f.sha(folder/'added.bin'))
    probes=old.prices(folder/'prices.csv')
    trace={i-1:(j,y,u)for j,(i,y,u)in enumerate(probes)}
    plan,x0,starts,cust,depot=projected(path)
    req(x0==x and len(cust)==int(a['n']),'different input')
    direct={}
    for r,val in zip(edits,np.round(z[:,10].astype(float)*200.,1),strict=True):
        sig=signature(r)
        direct[sig]=min(val,direct.get(sig,float('inf')))
    cost=checker(starts,cust,depot)
    incumbent=repaired(cost,plan,x,starts,cust)
    for r in incumbent:
        sig=signature(r)
        direct[sig]=min(cost(*r),direct.get(sig,float('inf')))
    library=InOrder(templates(path,cust,x))
    have=hits.any(axis=0)
    for j,(_,y,u) in enumerate(probes):
        have[j]|=any(cost(k,q)-u.get(k,0.)-sum(y[v]for v in q)<-EPS for k,q in incumbent)
    cnt=Counter(states=1,phase_extra=phase-1,phase_s=price_diff,
                stage_s=float(a['seconds']),exact_s=float(a['exact_s']),
                hard_calls=len(trace),hard_s=float(t.sum()),productive=int(active.sum()),
                productive_s=float(t[active].sum()),no_direct=int((active&~have).sum()),
                no_direct_s=float(t[active&~have].sum()))
    seen=0
    for idx,rows in enumerate(additions(folder,passes)):
        if idx not in trace:continue
        j,y,u=trace[idx]
        seen+=1
        req(bool(rows)==bool(active[j]),'bad exact count')
        if not rows:continue
        mark=set()
        minrc={}
        def touch(kind,rc):
            mark.add(kind)
            cnt['cols_'+kind]+=1
            minrc[kind]=min(minrc.get(kind,0.),rc)
        for r in rows:
            k,q=r
            req(k in starts and set(q)<=cust.keys(),'unknown row in submitted root column')
            v=f.visit(starts[k],q,cust,depot)[0]
            rc=v-u.get(k,0.)-sum(y[i]for i in q)
            req(isfinite(rc) and rc<-EPS+1.e-6,'mismatched prices '+key+' '+str(rc))
            touch('all',rc)
            if len(q)!=len(set(q)):
                touch('repeated',rc)
                continue
            touch('physical',rc)
            if len(q)<2:continue
            body=tuple(i for i in q if i!=x)
            touch('multi',rc)
            if x in q:touch('new',rc)
            if direct.get(signature(r),float('inf'))<=v+EPS:
                touch('same_cover',rc)
            else:
                touch('novel',rc)
            b=library.parents(body)
            if b:
                touch('ordered',rc)
                if b&library.plan:touch('dispatch',rc)
            plus=b or library.insert_one(body)
            if plus:touch('one_more',rc)
            if plus or library.split(body):touch('two_sources',rc)
        for s in mark:
            cnt['calls_'+s]+=1
            cnt['secs_'+s]+=float(t[j])
            if not have[j]:cnt['new_s_'+s]+=float(t[j]);cnt['new_t_'+s]+=1
            if minrc[s]<=minrc['all']+EPS:
                cnt['best_'+s]+=1;cnt['best_s_'+s]+=float(t[j])
    req(seen==len(trace),'missing exact iteration')
    return cnt

def selfcheck():
    from itertools import permutations,combinations
    memo={(1,2,4,3):True,(5,1,2,3,4):False,(2,1):False,(4,5):True}
    a=InOrder(memo)
    def seq(q,p):
        it=iter(p)
        return all(i in it for i in q)
    for d in range(1,6):
        for q in permutations(range(1,6),d):
            direct=sum(1<<i for i,p in enumerate(memo) if seq(q,p))
            relaxed=sum(1<<i for i,p in enumerate(memo)
                        if d>=3 and any(seq(t,p) for t in combinations(q,d-1)))
            req(direct==a.parents(q) and relaxed==a.insert_one(q),'lost order witness')
            req(a.split(q)==any(any(seq(q[:j],p)for p in memo) and any(seq(q[j:],p)for p in memo)
                                  for j in range(2,d-1)),'wrong two source split')
    req(not a.parents(()) and not a.parents((9,)),'fabricated parent')
    print('Order witnesses checked against enumeration.')


def run():
    stats=defaultdict(Counter);audited={}
    for item in train_points():
        n=round(float(item[-1][0,34])*60)
        result=inspect(item,audited)
        for group in ('all','large' if n>=30 else 'short',item[0]):stats[group].update(result)
    req(stats['all']['productive']==907 and stats['all']['states']==183,'teacher changed')
    req(len(audited)==183,'auxiliary trace count')
    seal=hashlib.sha256()
    for g,(passes,added) in sorted(audited.items()):
        seal.update((g+' '+passes+' '+added+'\n').encode('ascii'))
    print('Auxiliary files originally unsigned. New paired digest',seal.hexdigest())
    for g in ('all','large','short'):
        m=stats[g]
        print(g,*[k+'='+format(m[k],'.6g') for k in ('states','phase_extra','phase_s','stage_s','exact_s','hard_calls',
              'hard_s','productive','productive_s','no_direct','no_direct_s')])
        print('kind, cols, productive calls, s, best calls, best s, new calls, new s')
        for family in ('all','repeated','physical','new','same_cover','novel','dispatch',
                       'ordered','one_more','two_sources'):
            print(family,*[format(m[z+family],'.6g')for z in
                   ('cols_','calls_','secs_','best_','best_s_','new_t_','new_s_')])
    return stats


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('selfcheck','audit'))
    a=cli.parse_args()
    selfcheck()
    if a.action=='audit':
        if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
        run()
