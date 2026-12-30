"""Extra, training-only invariants of the smoke test. No such tracing in timings."""
from protocol import f,req
import math

def supplied(file,state,actions):
    n=len(state[3])
    dual={0:0.};all_routes=set();customers=set();vehicles=set();rounds=0
    with file.open(encoding='ascii') as r:
        op,seed,cap,arcs=next(r).split()
        req(op=='B' and int(seed)==1222 and int(cap)==min(160,4*n+4),'draw setup')
        for line in r:
            op,*a=line.split()
            if op=='E':
                req(not r.readline(),'draw suffix')
                break
            if op=='D':
                i,x=int(a[0]),float(a[1])
                req(i not in dual and math.isfinite(x),'dual')
                dual[i]=x
            elif op=='I':
                req(tuple(map(int,a))==(rounds,len(all_routes)),'draw boundary')
                rounds+=1;customers.clear();vehicles.clear()
            else:
                trial,rc,k,*seq=a
                k=int(k);seq=tuple(map(int,seq))
                req(op=='P' and int(trial)==rounds and k in state[4] and seq and
                    len(set(seq))==len(seq) and set(seq)<=set(state[3]) and
                    (k,seq) not in all_routes and k not in vehicles and not set(seq)&customers,'draw overlap')
                cost,_=f.visit(state[4][k],seq,state[3],state[5])
                price=cost-dual[-k]-math.fsum(dual[i] for i in seq)
                f.close(price,rc,1.e-6)
                req(price<-1.e-5,'nonnegative supply')
                all_routes.add((k,seq));customers.update(seq)
                if k:vehicles.add(k)
        else:raise ValueError('incomplete draws')
    req(set(dual)==set(state[3])|{-i for i in state[4]},'incomplete dual')
    req(len(all_routes)==int(actions['sent']) and rounds==int(actions['draws']),'draw totals')

def check(folder,flags,state):
    if flags.get('HP_CHECK22')!='1':return
    a,=f.rows(folder/'actions.csv')
    if flags.get('HP_SAMPLE22') and int(a['graphs']):supplied(folder/'draws22.txt',state,a)
    batches=priced=submitted=witnesses=0
    with (folder/'admitted22.txt').open(encoding='ascii') as trace:
        for line in trace:
            if line.strip()=='E':
                req(not trace.readline(),'admission suffix')
                break
            token,exact,n,keep,cap=line.split()
            n=int(n);keep=int(keep);cap=int(cap)
            req(token=='B' and exact=='1' and cap==max(16,2*len(state[3])) and n>cap,'not a large exact batch')
            minimum={};forced={};count=0
            for _ in range(n):
                yes,best,rc,loss,k,*seq=next(trace).split()
                key=int(k);rc=float(rc)
                req(key in state[4] and set(map(int,seq))<=state[3].keys() and
                    math.isfinite(rc) and rc<0 and math.isfinite(float(loss)) and
                    yes in ('0','1') and best in ('0','1'),'invalid price or identity')
                minimum[key]=min(minimum.get(key,math.inf),rc)
                if best=='1':
                    req(yes=='1' and key not in forced,'minimum witness removed')
                    forced[key]=rc
                count+=int(yes)
            req(forced==minimum and 0<count==keep<=max(cap,len(forced)),'incorrect minimum or size')
            batches+=1;priced+=n;submitted+=keep;witnesses+=len(forced)
        else:raise ValueError('incomplete admission')
    req((batches,priced,submitted,witnesses)==tuple(int(a[key]) for key in
        ('packets','priced','submitted','witnesses')),'admission totals')