"""A conserved ordinary bank plus strictly new GNN repairs, never learned sorting."""
from common28 import *
from types import FunctionType
from collections import defaultdict
import argparse
import blocked_build28, delta_build28 as build
import event_run28 as event, timed_run28, direct_run28 as base, live_train28
import run25 as old


def configure(a):
    blocked_build28.guard()
    build.guard()
    event.check_calls()
    old.E=(*old.E,'starter_tag','quote_tag','bank28','input28','nsource28','ncut28',
           'changed28','event28','skip28','novel28')
    old.OUT=old.prior.OUT=OUT
    old.prior.method_check=base.audit_activity
    trace=a.kind=='trace'
    def flags(m):
        if m=='insert':return dict(base.flags('history',a.model,trace),HP_LIVE28='insert')
        if m=='mix':return dict(base.flags('edit',a.model,trace),HP_MIX28='1')
        req(m in ('A','edit'),'unknown control')
        return base.flags(m,a.model,trace)
    lib={m:flags(m)for m in a.methods}
    info=f.read(storage('mask',a.model)/'fit.json')
    signed=f.read(storage('graphs',info['data'])/'done.json')
    scripts=signed['source']['scripts']
    req('blocked_data28.py' in scripts and source(scripts)==scripts and
        signed['source']['program']==f.sha(blocked_build28.PROGRAM) and
        live_train28.check(a.model)==Path(lib['edit']['HP_LMODEL28']),'unverified graph policy')
    dep=FunctionType(base.fingerprint.__code__,dict(vars(base),DIRECT=build.EVENT,PROGRAM=build.PROGRAM))
    def fingerprint():
        h=dep(lib)
        paths=['timed_run28.py','timing28.py','arrival_build28.py','arrival_data28.py','arrival28.inc',
               'event_build28.py','event28.inc','event_run28.py','event_witness28.py','blocked_witness28.py',
               'delta_build28.py','delta_run28.py','delta_witness28.py',*scripts]
        h.update({str((HERE/p).resolve()):f.sha(HERE/p)for p in paths})
        req(h[str(build.PROGRAM)]==f.sha(build.PROGRAM),'wrong delta binary')
        return h
    return base,lib,fingerprint


def identity(home,spec):
    event.identity(home,spec)
    states=defaultdict(dict)
    across={}
    for t in f.rows(home/'trials.csv'):
        k,m=t['block'],t['arm']
        if m=='A':continue
        states[k,t['pass_id']][m]=t
        tag=tuple(t[j]for j in ('input28','bank28','quote_tag','skip28','novel28','ncut28','changed28'))
        req(across.setdefault((k,m),tag)==tag,'pass changed')
    for (key,p),r in states.items():
        ref=r['insert']
        for m,t in r.items():
            skip,cut,source,new,n=(int(t[j])for j in ('skip28','ncut28','nsource28','novel28','changed28'))
            req(0<=skip<=cut<=source and 0<=n<=new<=2*(cut-skip) and
                t['input28']==ref['input28'] and int(t['kept'])==int(ref['kept'])+new and
                (new or t['bank28']==ref['bank28']),'lost baseline columns')
            if m!='insert':
                req(all(t[j]==r['edit'][j]for j in ('bank28','kept','skip28','novel28','ncut28','nsource28')),
                    'changed graph or bank')
            if not n:
                req(t['quote_tag']==ref['quote_tag'] and t['signature']==ref['signature'] and
                    all(t[j]==ref[j]for j in ('root_it','nodes','addH','simplex','exact')),
                    'changed pricing in the absence of new columns '+key)
            elif t['quote_tag']==ref['quote_tag']:
                raise ValueError('claimed novel column without changing the actual quote')
    for m in spec['arms']:
        if m in ('A','insert'):continue
        items=[r[m] for (key,p),r in states.items() if p=='1']
        print(m,'distinct new keys, offered new keys, affected stages',
             sum(int(t['novel28'])for t in items),sum(int(t['changed28'])for t in items),
             sum(int(t['changed28'])>0 for t in items),flush=True)


def run(a):
    req(a.kernel=='delta' and 'insert' in a.methods and 'edit'in a.methods,'missing control')
    req(a.kind!='trace' or set(a.methods)=={'A','insert','edit','mix'},'incomplete trace')
    fn=timed_run28.run
    FunctionType(fn.__code__,dict(vars(timed_run28),configure=configure,identity=identity))(a)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--model',default='blocked1')
    cli.add_argument('--methods',nargs='+',default=['A','insert','edit','mix'])
    cli.add_argument('--rep',type=int,choices=range(12,17),default=16)
    cli.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    cli.add_argument('--count',type=int,default=2)
    cli.add_argument('--pack',type=int,default=6)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    a.kernel='delta'
    a.passes=1 if a.kind=='trace'else 2
    run(a)
