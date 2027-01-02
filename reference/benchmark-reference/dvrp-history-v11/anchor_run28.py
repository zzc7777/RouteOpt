"""Same ordinary bank, same total quota. Learn edits at the current feasible start."""
from common28 import *
from types import FunctionType, SimpleNamespace
import inspect, transfer28
from collections import defaultdict
import argparse
import blocked_build28, anchor_build28 as build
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
        if m=='insert':return dict(base.flags('history',a.model,trace),HP_LIVE28='insert',HP_ANCHOR28='1')
        if m=='any':return dict(base.flags('edit','blocked1',trace),HP_MIX28='1')
        if m=='edit':return dict(base.flags('edit',a.model,trace),HP_MIX28='1',HP_ANCHOR28='1')
        req(m=='A','unknown control')
        return base.flags(m,a.model,trace)
    lib={m:flags(m)for m in a.methods}
    scripts={}
    for arm,model,prog,script in [('edit','anchor1',build.PROGRAM,'anchor_data28.py'),
                                   ('any','blocked1',blocked_build28.PROGRAM,'blocked_data28.py')]:
        info=f.read(storage('mask',model)/'fit.json')
        signed=f.read(storage('graphs',info['data'])/'done.json')
        files=signed['source']['scripts']
        req(script in files and source(files)==files and signed['source']['program']==f.sha(prog)
            and live_train28.check(model)==Path(lib[arm]['HP_LMODEL28']),'unverified '+arm+' graph')
        scripts.update(files)
    dep=FunctionType(base.fingerprint.__code__,dict(vars(base),DIRECT=build.EVENT,PROGRAM=build.PROGRAM))
    def fingerprint():
        h=dep(lib)
        paths=['timed_run28.py','timing28.py','arrival_build28.py','arrival_data28.py','arrival28.inc',
               'event_build28.py','event28.inc','event_run28.py','event_witness28.py','blocked_witness28.py',
               'delta_build28.py','delta_run28.py','delta_witness28.py','transfer28.py',
               'anchor_build28.py','anchor_witness28.py','anchor_run28.py',*scripts]
        h.update({str((HERE/p).resolve()):f.sha(HERE/p)for p in paths})
        req(h[str(build.PROGRAM)]==f.sha(build.PROGRAM),'wrong anchor binary')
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
            if m=='edit':
                req(new<=cut-skip and source>=int(r['any']['nsource28']),'unexpected anchor population')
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


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--source',choices=['solomon','gh','nds'],default='solomon')
    cli.add_argument('--rep',type=int,choices=range(12,17),default=16)
    cli.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    cli.add_argument('--count',type=int,default=2)
    cli.add_argument('--pack',type=int,default=6)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    a.model='anchor1'
    a.methods=['A','insert','edit','any']
    a.kernel='anchor'
    a.passes=1 if a.kind=='trace'else 2
    if a.source=='solomon':
        fn=timed_run28.run
        FunctionType(fn.__code__,dict(vars(timed_run28),configure=configure,identity=identity))(a)
    else:
        req(a.kind=='fixed' and (a.count,a.pack,a.rep)==(2,6,16),'no sampling overrides for transfer')
        a.plan=False
        code=inspect.getsource(transfer28.main)
        req(code.count("kernel='delta'")==1,'verify transfer driver')
        ctx=dict(vars(transfer28),delta=SimpleNamespace(configure=configure,identity=identity))
        exec(compile(code.replace("kernel='delta'","kernel='anchor'"),'<paired transfer>','exec'),ctx)
        ctx['main'](a)
