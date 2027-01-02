"""Same event observations, lexicographic repair labels. No new solver run."""
import argparse
from collections import Counter
import numpy as np
from common28 import *
import event_data28 as data
import event_build28 as build
from event_test28 import brute


def label(seq,off,orig,x,v,o,d,leg,prev):
    # The entire difference in (route length + prices of displaced visits)
    # is smaller than bound. One more old stop thus beats any tie-break.
    M=(np.diff(off).max()+2)*max(d.max(),leg.max())+np.abs(prev).sum()+1.
    quote=np.concatenate([prev.copy(),np.zeros(len(o))])
    quote[np.unique(seq)]+=M
    quote[x]=M*(np.diff(off).max()+1)
    req(np.isfinite(quote).all(),'infinite teacher')
    keep,take=data.teach(seq,off,orig,x,v,o,d,leg,quote)
    keep[np.repeat(take==0,np.diff(off))]=1
    req((np.add.reduceat(keep,off[:-1])>0).all(),'teacher removed entire route')
    return keep,take


def test():
    rng=np.random.default_rng(28121)
    counts=Counter()
    for i in range(100):
        m=2+i%6
        k=i%2
        n=m+2
        x=n-1
        q=rng.permutation(np.arange(1,n-1,dtype=np.int64))
        v=np.zeros((n,6))
        v[:,2]=rng.integers(1,6,n)
        v[:,3]=rng.integers(0,16,n)
        v[:,5]=rng.integers(0,3,n)
        v[:,4]=200.
        o=np.zeros((2,4))
        d=rng.integers(1,128,(n,n))/10.
        leg=np.stack([d[0],rng.integers(1,128,n)/10.])
        o[k,2]=float(i%7)
        o[k,3]=v[q,2].sum()+i%4
        if i%6==0:v[x,2]=o[k,3]+2.
        v[x,4]=v[x,3]+rng.integers(1,90)
        prev=rng.uniform(-350,500,n)
        prev[[0,x]]=0.
        keep,take=label(q,np.array([0,m]),np.array([k]),x,v,o,d,leg,prev)
        valid=brute(q,k,x,v,o,d,leg)
        chosen=tuple(q[keep==1])
        req(bool(take[0])==bool(valid),'conditional feasibility')
        if not valid:
            req(chosen==tuple(q),'missing fallback')
            counts['fallback']+=1
            continue
        size=max(map(len,valid))
        def net(t):
            return valid[t]+sum(prev[c] for c in q if c not in t)
        req(chosen in valid and len(chosen)==size and
            abs(net(chosen)-min(net(t)for t in valid if len(t)==size))<1.e-6,'wrong lexicographic solution')
        counts['keep' if size==m else 'trim']+=1
    req(len(counts)==3,'insufficient cases')
    print('Exhaustive preservation checks',dict(counts),flush=True)


def generate(name,base):
    build.guard()
    root=storage('graphs',base)
    parent=f.read(root/'done.json')
    meta=data.identity(build.PROGRAM)
    req(parent['source']==meta and parent['limit']==0,'require a complete event bank')
    meta['scripts'].update(source(['preserve28.py','event_test28.py']))
    dest=storage('graphs',name)
    dest.mkdir(parents=True,exist_ok=False)
    cases=f.read(root/'cases.json')
    req(f.sha(root/'cases.json')==parent['cases'] and
        f.sha(root/'bank/edits.txt')==parent['bank'] and
        f.sha(root/'input.dat')==parent['input'],'unverified observations')
    f.publish(dest/'cases.json',(root/'cases.json').read_bytes())
    proof={}
    stats=Counter()
    for family,key,sig,fresh,_ in cases:
        req(pr.SPLIT[family]=='train','non-training label')
        if key not in parent['files']:continue
        path=data.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        file=root/(key+'.npz')
        req(f.sha(path)==sig and f.sha(file)==parent['files'][key],'changed state')
        with np.load(file,allow_pickle=False) as a:
            _,x,starts,cust,depot=data.test25.projected(path)
            req(x==fresh,'wrong event')
            ids=[0,*sorted(cust)]
            x=ids.index(x)
            draft=a['seq']
            shifted=a['off']
            old=draft!=x
            seq=draft[old]
            off=shifted-np.arange(len(shifted))
            req(np.all(np.add.reduceat((~old).astype(int),shifted[:-1])==1),'event node')
            rows=[(int(k),tuple(ids[j]for j in seq[s:t])) for k,s,t in zip(a['start'],off[:-1],off[1:],strict=True)]
            state,names,cars=data.describe(path,rows)
            q,b,orig,j,d,leg,prev=state
            req(np.array_equal(q,seq) and np.array_equal(off,b) and ids==names and x==j,'old routing order')
            v=np.array([(*depot[:2],0.,0.,depot[2],0.),*(cust[c]for c in ids[1:])],np.float64)
            o=np.array([starts[k]for k in cars],np.float64)
            keep,take=label(seq,off,orig,x,v,o,d,leg,prev)
            req(np.array_equal(take,a['feasible_x']),'changed conditional reachability')
            target=np.ones(len(draft),np.uint8)
            target[old]=keep
            alt=a['pure'][0]
            req(np.all(np.add.reduceat(target.astype(int)-alt,shifted[:-1])>=0),'less preservation')
            z=a['z']
            req(np.array_equal(z[0,:,17]==1,~old),'feature alignment')
            out=dest/file.name
            np.savez(out,z=z,pure=target[None,:],seq=draft,off=shifted)
            proof[key]=f.sha(out)
            stats.update(actions=len(rows),visits=len(draft),omitted=int((keep==0).sum()),
                         modified=int((np.add.reduceat((1-keep).astype(int),off[:-1])>0).sum()),
                         reduced=int((alt!=target).sum()))
        if len(proof)%100==0:print(len(proof),dict(stats),flush=True)
    req(proof.keys()==parent['files'].keys() and stats['visits']==parent['visits'],'changed coverage')
    f.publish(dest/'done.json',f.encoded(dict(source=meta,files=proof,cases=parent['cases'],graphs=len(proof),
        base=base,base_sha=f.sha(root/'done.json'),visits=stats['visits'],totals=dict(stats))))
    print('Preservation labels',len(proof),dict(stats))


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name',nargs='?')
    cli.add_argument('--base',default='event1')
    args=cli.parse_args()
    test()
    if args.name:
        setup()
        with f.exclusive(OUT):
            generate(args.name,args.base)
