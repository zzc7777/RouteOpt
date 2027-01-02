"""Teacher utility of a *set* of proposed historical orders.

For each eligible training price take the best positive violation found
across the proposed families, normalised by the best among all families.
One repeated violation is counted once per price irrespective of the
number of parents which can generate it. These are opportunity labels
on an unmodified cold trajectory. This objective has no timing guarantee.
"""
from exchange26 import np,EPS,req


def qualities(rc):
    """Rows are pricing queries, columns are witnessed old sequences."""
    req(rc.ndim==2 and rc.shape[1]>0 and not np.isnan(rc).any() and
        not np.isneginf(rc).any(),'bad matrix of prices')
    val=np.where(rc<-EPS,-rc,0.)
    best=val.max(axis=1)
    keep=best>0.
    return val[keep]/best[keep,None]


def greedy(q,limit):
    """Greedy hindsight selection. No order from this routine runs online."""
    m=q.shape[1]
    count=min(limit,m)
    selected=np.zeros(m,bool)
    chosen=[]
    current=np.zeros(len(q))
    for _ in range(count):
        gain=np.maximum(0.,q-current[:,None]).sum(0)
        gain[selected]=-np.inf
        k=int(np.argmax(gain))
        if gain[k]<=0:break
        chosen.append(k);selected[k]=True
        current=np.maximum(current,q[:,k])
    if len(chosen)<count:chosen.extend(np.flatnonzero(~selected)[:count-len(chosen)])
    return np.asarray(chosen,dtype=np.int64)

def check():
    # A large single violation must not suppress the independent query.
    a=np.array([[-4000.,-4000.,0.,-1.e-7],[3.,0.,-.1,np.inf],[0.,1.,0.,2.]])
    y=qualities(a)
    req(y.tolist()==[[1.,1.,0.,0.],[0.,0.,1.,0.]],'normalisation')
    req(greedy(y,2).tolist()==[0,2],'duplicated high-gain proposal')
    req(greedy(y,8).tolist()==[0,2,1,3],'unstable tie')
    req(greedy(qualities(a[2:]),3).tolist()==[0,1,2],'empty teaching case')
    print('Price coverage: duplicate, small magnitude and empty case checks passed.')

if __name__=='__main__':check()
