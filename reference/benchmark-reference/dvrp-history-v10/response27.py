"""Do the learned edits realize the extra pricing opportunities we saw?

Diagnostic only. Compare best attainable price for all generated child orders
(no shortlist), the whole unedited library and the upper envelope of ALL
admissible decisions. This is not evidence that a changed LP will run faster.
"""
from common27 import *
import counter27,policy27,export27,contracts27
from collections import Counter,defaultdict
from numba import njit
import argparse
import numpy as np


@njit
def achieve(body,offsets,preferred,x,v,o,d,a,prices,pair,moves):
    nt=len(pair)
    best=np.zeros(nt)
    count=0
    w=np.empty(len(v),np.int64)
    for p in range(len(preferred)):
        q=body[offsets[p]:offsets[p+1]]
        for op,i,j in moves[p]:
            if op<0:continue
            take=op%2
            if op<2:old=q
            else:
                if i<0:continue
                w[:i]=q[:i]
                w[i:i+len(q)-j-1]=q[j+1:]
                old=w[:i+len(q)-j-1]
            if not len(old) or len(old)+take<2:continue
            k1,k2,lengths=counter27.realize(old,x if take else -1,preferred[p],v,o,d,a)
            if k1<0:continue
            count+=int(op>=2)
            for t in range(nt):
                one,two=pair[t]
                r1=prices[one,x] if take else 0.
                r2=prices[two,x] if take else 0.
                for h in old:
                    r1+=prices[one,h];r2+=prices[two,h]
                for k in (k1,k2):
                    if k>=0:
                        best[t]=max(best[t],min(r1+prices[one,len(v)+k],
                                             r2+prices[two,len(v)+k])-lengths[k])
            break
    return count,best


def moves(y,items,whole=False):
    mat=np.full((len(items),4,3),-1,dtype=np.int64)
    p=0
    for i,row in enumerate(items):
        m=len(row[-1])
        v=y[p:p+m];p+=m
        score=(v[:,:4]/np.float32(m)).sum(0)
        order=sorted(range(2 if whole else 4),key=lambda z:(-score[z],z))
        for j,op in enumerate(order):
            if op<2:mat[i,j,0]=op
            else:
                h=4+2*(op%2)
                ptr=contracts27.slow(v[:,h],v[:,h+1],op%2)
                if ptr:mat[i,j]=[op,-ptr[1],-ptr[2]]
    return mat


def compare(names,graph):
    cut=f.read(OUT/'native/done.json')['support_end']
    models={name:policy27.params(policy27.check(name).read_bytes()) for name in names}
    parents=Counter();stats=defaultdict(Counter)
    for case,items,z in export27.load(graph):
        par,key=case[:2]
        if par not in INNER or parents[par]>=4:continue
        parents[par]+=1
        pars,tags,path=counter27.frame(case,items,cut[key])
        g,_=counter27.pay(*pars)
        base=g[:,:,0].max(0)
        ideal=g.max((0,2))
        for name,model in models.items():
            v=policy27.predict(model,items,z)
            for w in (False,True):
                count,value=achieve(*pars,moves(v,items,w))
                req(np.all(value<=(base if w else ideal)+2.e-5),'unattainable action')
                for i,tag in enumerate(tags):
                    a=stats[tag,name,int(w)]
                    a['opportunities']+=int(ideal[i]>base[i]+1.e-5)
                    a['improved']+=int(value[i]>base[i]+1.e-5)
                    a['lost']+=int(value[i]<base[i]-1.e-5)
                    a['rescued']+=int(base[i]<=1.e-5<value[i])
                    a['uncovered']+=int(value[i]<=1.e-5<base[i])
                    a['offered']+=value[i]
                    a['base']+=base[i]
                    a['ideal']+=ideal[i]
                    a['plus']+=max(0.,value[i]-base[i])
    for (tag,name,w),a in sorted(stats.items()):
        print(tag,name,'whole'if w else 'direct','gain/loss/new/dropped',
              *(int(a[j])for j in ('improved','lost','rescued','uncovered')),
              'value / base / ideal / extra',*(round(a[j],3)for j in ('offered','base','ideal','plus')))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('models',nargs='+')
    p.add_argument('--graph',default='visits1')
    a=p.parse_args()
    setup()
    compare(a.models,a.graph)
