"""NumPy forward pass, indexed without reference to C++ internal ids."""
from common27 import *
import numpy as np


def groups(items):
    lens=np.array([len(row[-1])for row in items],dtype=np.int64)
    cust=np.fromiter((u for row in items for u in row[-1]),dtype=np.int64)
    order=np.repeat(np.arange(len(lens)),lens)
    req(len(lens)>0 and lens.min()>0 and cust.min()>0,'empty original order')
    # Dense local ids use only equality, never the actual number of a customer.
    return lens,order,np.unique(cust,return_inverse=True)[1].reshape(-1)


def source(labels):
    return dict(code=hashes(['learn27.py','policy27.py','label27.py','native27.py',
                        'common27.py','export27.py','rewrite27.hpp','actions27.inc']),
                labels=f.sha(storage('imitation',labels)/'done.json'))


def check(name):
    p=storage('models',name)
    info=f.read(p/'fit.json')
    req(info['name']==name and info['file']==f.sha(p/'policy.txt') and
        info['source']==source(info['labels']),'model or training identity changed')
    params((p/'policy.txt').read_bytes())
    return p/'policy.txt'


def params(raw):
    header,rows=raw.decode('ascii').split('\n',1)
    req(header==HEADER,'model header')
    data=np.array(rows.split(),dtype=np.float32)
    off=0
    arrays=[]
    for shape in [(H,F),(H,),(2,H),(H,3*H),(H,),(D,H),(D,)]:
        end=off+int(np.prod(shape))
        arrays.append(data[off:end].reshape(shape))
        off=end
    req(off==len(data) and np.isfinite(data).all(),'weight count')
    return arrays


def predict(arrays,items,z):
    w,b,q,v,d,a,c=arrays
    lens,order,cust=groups(items)
    req(z.shape==(len(order),F),'feature vector shape')
    h=np.maximum(z@w.T+b,0.)
    def messages(ids,query):
        n=int(ids.max())+1
        u=h@query
        mx=np.full(n,-np.inf,np.float32)
        np.maximum.at(mx,ids,u)
        e=np.exp(np.maximum(-30.,u-mx[ids]))
        sums=np.zeros(n,np.float32)
        val=np.zeros((n,H),np.float32)
        np.add.at(sums,ids,e)
        np.add.at(val,ids,e[:,None]*h)
        return (val/sums[:,None])[ids]
    mixed=np.hstack((h,messages(order,q[0]),messages(cust,q[1])))
    return np.maximum(mixed@v.T+d,0.)@a.T+c
