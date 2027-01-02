"""Measure ordered, one-extra-stop reachability in archived inner training LPs.

This is a structural upper bound for the one-stop price search. Endogenous
LP prices do not appear here. It cannot predict the number of accepted
columns, the proof probability, or solver time.
"""
import argparse
from collections import Counter
import os

if __name__=='__main__':
    for var in ('MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','OMP_NUM_THREADS'):
        os.environ[var]='1'

import rankcheck25 as r
from alignment25 import solution

req=r.req


def sources(k,q,x,E):
    """Candidates passing through a terminal route with one old stop absent."""
    return {E[k,q[:j]+q[j+1:]] for j,v in enumerate(q) if v!=x and (k,q[:j]+q[j+1:]) in E}


def one_transfer_usage(routes, fresh, active):
    """A feasible training route may vote for a direct or one-stop continuation.

    Each sibling group has the same nonempty sequence of old customers.
    For an elementary training route q that contains this order, the new
    request and start fix at most one sibling. As all of these routes
    cover the first old customer, the votes within a family sum to <=1.
    """
    E={q:i for i,q in enumerate(routes)}
    req(E and len(E)==len(routes),'duplicate action')
    value=r.np.zeros(len(routes))
    for mass,k,q in active:
        if len(set(q))!=len(q):continue
        if (k,q) in E:value[E[k,q]]+=mass
        for i in sources(k,q,fresh,E):
            value[i]+=mass
    return value


def run(names, budgets=(2,4)):
    nets={name:r.load(name) for name in names}
    ref=next(iter(nets.values()))[0]
    for fit,_ in nets.values():
        req(fit['twin'] and not fit['release'] and not fit.get('event') and
            all(ref['manifest'][j]==fit['manifest'][j] for j in ('inputs','features','edits')),
            'mismatched actions or inputs')
    c=Counter()
    for key,sig,x,h,edits,features in r.states(ref):
        path=r.prior.LAB/'inputs'/(key+'.dat')
        req(r.f.sha(path)==sig,'training hash')
        plan,event,starts,cust,depot=r.prior.projected(path)
        req(event==x and {v for _,q in plan for v in q}==set(cust)-{x},'old pending customers')
        E={q:i for i,q in enumerate(edits)}
        req(len(E)==len(edits) and E,'actions')
        scores={'rule':r.rule(features)}
        scores.update({key:predict(features,edits)for key,(_,predict)in nets.items()})
        selected={}
        for name,v in scores.items():
            order=sorted(range(len(edits)),key=lambda i:(-v[i],edits[i]))
            for batch in budgets:
                selected[name,batch]=set(order[:min(160,batch*len(cust)+4)])
        c['states']+=1
        for mass,k,q in solution(key,h):
            c['routes']+=1
            if len(set(q))!=len(q):
                c['repeat']+=1
                continue
            if (k,q) in E:
                c['direct']+=1
                continue
            c['outside']+=1
            reachable=sources(k,q,x,E)
            if not reachable:continue
            r.f.visit(starts[k],q,cust,depot)
            c['one more']+=1
            c['with fresh']+=x in q
            for (name,b),top in selected.items():
                if reachable & top:
                    c[name+'/b'+str(b)]+=1
    return dict(c)


def selfcheck():
    E={(1,(2,8)):0,(1,(2,3)):1,(0,(2,8)):2,(1,(3,8)):3}
    req(sources(1,(2,3,8),8,E)=={0,3},'cannot reclassify a new disclosure as old')
    req(sources(0,(2,3,8),8,E)=={2},'vehicle changes forbidden')
    req(sources(1,(8,3,2),8,E)==set(),'cannot reorder the surviving stops')
    chosen=[*E,(1,(2,3,8))]
    targets=[(.6,1,(2,3,8)),(.3,1,(2,3)),(.1,1,(3,8,2,2))]
    r.np.testing.assert_allclose(one_transfer_usage(chosen,8,targets),[.6,.3,0.,.6,.6])
    req(one_transfer_usage(chosen,8,[(1.,1,(2,8,4,3,6))]).sum()==0.,'two transfers needed')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('names',nargs='*',default=['miss1','choice1','aligned1'])
    cli.add_argument('--selfcheck',action='store_true')
    args=cli.parse_args()
    selfcheck()
    if not args.selfcheck:
        print(run(args.names))
