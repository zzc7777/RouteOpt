"""Tiny independent contract for a route-relative edit. Used in trace audits."""
from common27 import req
import random


def script(q,x,op,begin=-1,end=-1):
    """Return old order after editing and the admission flag; end is inclusive."""
    req(q and len(set(q))==len(q) and x not in q and op in range(4),'source or action')
    if op<2:
        req(begin==end==-1,'deletion on keep action')
        rem=q
    else:
        req(0<=begin<=end<len(q),'invalid cut')
        rem=q[:begin]+q[end+1:]
    req(rem and len(rem)+(op%2)>=2,'lost source or native unit column')
    return rem,op%2


def slow(left,right,take):
    m=len(left)
    cap=m-2+take
    return max(((left[i]+right[j],-i,-j) for j in range(m)
                 for i in range(max(0,j-cap+1),j+1)),default=None)


def fast(left,right,take):
    m=len(left)
    cap=m-2+take
    if cap<1:return
    # The invalid intervals touch one of the two ends.
    best=None
    for end in range(m):
        lo=max(0,end-cap+1)
        item=max((left[i],-i)for i in range(lo,end+1))
        score=(item[0]+right[end],item[1],-end)
        if best is None or score>best:best=score
    return best


def check():
    assert script((2,15,22,25,24),23,3,1,1)==((2,22,25,24),1)
    assert script((12,72,75),39,2,1,1)==((12,75),0)
    assert script((24,),39,1)==((24,),1)
    for bad in [((),9,0),((2,3),9,2,0,0),((2,3),9,3,0,1),
                ((2,3),9,1,1,1),((2,9),9,1),((3,3),9,0)]:
        try:script(*bad)
        except Exception:continue
        raise ValueError('illegal script accepted')
    rng=random.Random(27)
    for _ in range(600):
        m=rng.randrange(1,25)
        a,b=[[rng.randrange(-10,10)for _ in range(m)]for _ in range(2)]
        for t in (0,1):req(fast(a,b,t)==slow(a,b,t),'boundary pointer')
    print('1200 endpoint cases, interval, insertion and source guards passed.')


if __name__=='__main__':check()
