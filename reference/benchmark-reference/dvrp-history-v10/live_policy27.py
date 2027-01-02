"""Price inputs to a cached graph. Input y is from the current LP only."""
from common27 import *
import numpy as np
import policy27
import test25

K=8
DYN=f'PRICED27 {K} {H}'


def context(items,z,x,y,lens,order,scale):
    if y is None:return np.zeros((len(z),K),np.float32)
    req(x in y and scale>=1. and len(order)==len(z),'bad price input')
    current=(np.array([y[j]/scale for a,b,k,q in items for j in q],np.float64))
    origin=np.array([0. if not k else y.get(-k,0.)/scale for a,b,k,q in items])
    delta=current-z[:,22]
    offsets=np.cumsum(lens)-lens
    cum=np.cumsum(delta)
    prefix=cum-delta
    prefix-=prefix[offsets][order]
    total=np.add.reduceat(delta,offsets)[order]
    vehicle=origin[order]
    price=np.add.reduceat(current,offsets)[order]+vehicle-z[:,8]
    return np.clip(np.column_stack((np.ones(len(z)),current,np.full(len(z),y[x]/scale),
        vehicle,delta,price,prefix,total-prefix-delta)),-5.,5.).astype(np.float32)


def volume(path):
    _,_,starts,cust,depot=test25.projected(path)
    return max(1.,max(f.distance(v,depot)for v in cust.values()))


def source(dataset,initial):
    return dict(code=hashes(['live_train27.py','live_policy27.py','live_labels27.py',
            'learn27.py','policy27.py','counter27.py','advantage27.py']),
            labels=f.sha(storage('quotes',dataset)/'done.json'),
            initial=f.sha(storage('imitation',initial)/'done.json'))


def files(name,verify=True):
    p=storage('actors',name)
    base,quote=p/'policy.txt',p/'pressure.txt'
    if verify:
        spec=f.read(p/'fit.json')
        req(spec['name']==name and spec['network']==f.sha(base)and spec['pressure']==f.sha(quote)
            and spec['source']==source(spec['dataset'],spec['initial'])
            and set(spec['inner'])==INNER and not set(spec['parents'])&INNER
            and all(pr.SPLIT[k]=='train'for k in spec['parents']),'actor mismatch')
    return base,quote


def read_matrix(raw):
    header,data=raw.decode('ascii').split('\n',1)
    req(header==DYN,'dynamic header')
    a=np.array(data.split(),np.float32).reshape(H,K)
    req(np.isfinite(a).all(),'nonfinite update')
    return a


def cached(arrays,items,z):
    w,b,q,v,d,a,c=arrays
    lens,order,cust=policy27.groups(items)
    h=np.maximum(z@w.T+b,0.)
    def pool(indices,query):
        n=int(indices.max())+1
        u=h@query
        mx=np.full(n,-np.inf,np.float32)
        np.maximum.at(mx,indices,u)
        e=np.exp(np.maximum(-30.,u-mx[indices]))
        val=np.zeros((n,H),np.float32)
        sums=np.zeros(n,np.float32)
        np.add.at(sums,indices,e)
        np.add.at(val,indices,e[:,None]*h)
        return (val/sums[:,None])[indices]
    return np.hstack((h,pool(order,q[0]),pool(cust,q[1])))@v.T+d


def outputs(arrays,extra,encoded,feedback):
    return np.maximum(0.,encoded+feedback@extra.T)@arrays[-2].T+arrays[-1]
