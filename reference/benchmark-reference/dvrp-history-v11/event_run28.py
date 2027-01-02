"""Test a one-shot event repair without any learned candidate ordering.

Only named, previously seen development versions can enter this driver.
"""
from common28 import *
from types import FunctionType
import inspect
import argparse
import event_build28 as build, timed_run28, direct_run28 as base, live_train28
import run25 as old


def check_calls():
    # Keep the v8 validator except for the one place where a classifier
    # may be used in a fixed queue. There is no per-round network here.
    src=inspect.getsource(old.method_check)
    a="req(int(t['net'])==int(mode=='net' and int(t['variants'])>0),'network call')"
    b="if mode!='net':req(float(t['infer'])==0,'rule infer')"
    req(src.count(a)==src.count(b)==1,'unexpected v8 validator')
    src=src.replace(a,"""if 'HP_LIVE28' in flags:
            source,cut,changed,event=(int(t[j])for j in ('nsource28','ncut28','changed28','event28'))
            ai=flags['HP_LIVE28']=='mask'
            req(mode=='rule' and 0<=cut<=source<=int(t['parents']) and
                int(t['net'])==int(ai and source>0) and
                (int(t['net'])>0)==(float(t['infer'])>0.) and
                0<=changed<=event<=int(t['offered']) and changed<=2*cut and
                not any(int(t[j])for j in ('derived','joined','seed_extra','seed_base','edges','tried')) and
                (ai or cut==0),'event edits')
        else:"""+a).replace(b,"if mode!='net' and 'HP_LIVE28' not in flags:req(float(t['infer'])==0,'rule infer')")
    anchor="and flags.get('HP_JOIN25')=='X'),'subsequence trace')"
    req(src.count(anchor)==1,'unexpected v8 trace validator')
    src=src.replace(anchor,"and (flags.get('HP_JOIN25')=='X' or flags.get('HP_LIVE28'))),'subsequence trace')"+
                   "\n    if flags.get('HP_TRACE25') and flags.get('HP_LIVE28'):req(not f.rows(folder/'skipped25.csv'),'unexpected second repair')")
    state=vars(old).copy()
    exec(compile(src,'<one event per historical bank>','exec'),state)
    old.method_check=state['method_check']


def configure(a):
    build.guard()
    check_calls()
    old.E=(*old.E,'starter_tag','quote_tag','bank28','input28','nsource28','ncut28','changed28','event28')
    old.OUT=old.prior.OUT=OUT
    old.prior.method_check=base.audit_activity
    def flags(m):
        req(m in ('A','history','insert','edit'),'unknown event policy')
        return dict(base.flags('history',a.model,a.kind=='trace'),HP_LIVE28='insert') if m=='insert' else \
            base.flags(m,a.model,a.kind=='trace')
    lib={m:flags(m)for m in a.methods}
    info=f.read(storage('mask',a.model)/'fit.json')
    training=storage('graphs',info['data'])
    signed=f.read(training/'done.json')
    scripts=signed['source']['scripts']
    req('event_data28.py' in scripts and source(scripts)==scripts and signed['source']['program']==f.sha(build.PROGRAM) and
        live_train28.check(a.model)==Path(lib['edit']['HP_LMODEL28']), 'not an event policy')
    dep=FunctionType(base.fingerprint.__code__,dict(vars(base),DIRECT=build.EVENT,PROGRAM=build.PROGRAM))
    def fingerprint():
        h=dep(lib)
        paths=['timed_run28.py','timing28.py','arrival_build28.py','arrival_data28.py','arrival28.inc',
               'event_build28.py','event28.inc','event_run28.py','event_witness28.py',*scripts]
        h.update({str((HERE/p).resolve()):f.sha(HERE/p)for p in paths})
        req(h[str(build.PROGRAM)]==f.sha(build.PROGRAM),'wrong event build')
        return h
    return base,lib,fingerprint


def identity(home,spec):
    source={}
    seen={}
    quotes={}
    records={}
    for r in f.rows(home/'trials.csv'):
        key,m=r['block'],r['arm']
        if m=='A':continue
        tag=tuple(r[j]for j in ('input28','nsource28','seed_base','seed_extra','starter_tag'))
        if m in ('edit','insert'):
            req(source.setdefault(key,tag)==tag,'changed input or initialization')
        actual=tuple(r[j]for j in ('bank28','quote_tag','kept','ncut28','changed28','event28'))
        req(seen.setdefault((m,key),actual)==actual,'changed across passes')
        if m in ('history','insert'):
            req(quotes.setdefault(key,actual[:3])==actual[:3],'identity repair changed reference')
        if m=='edit' and r['pass_id']=='1':
            records[key]=tuple(int(r[j])for j in ('nsource28','ncut28','event28','changed28','addH'))
    req(len(records)==len(spec['states']),'missing neural activity')
    print('One pass, parents / edited / all x / x with removal / total offers',
          tuple(sum(z)for z in zip(*records.values())),flush=True)


def run(a):
    req('edit'in a.methods and 'insert'in a.methods,'missing within-design control')
    fn=timed_run28.run
    FunctionType(fn.__code__,dict(vars(timed_run28),configure=configure,identity=identity))(a)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--model',default='event1')
    cli.add_argument('--methods',nargs='+')
    cli.add_argument('--rep',type=int,choices=range(12,17),default=16)
    cli.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    cli.add_argument('--count',type=int,default=2)
    cli.add_argument('--pack',type=int,default=6)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    a.kernel='event'
    if not a.methods:a.methods=['A','history','insert','edit'] if a.kind=='trace' else ['A','insert','edit']
    a.passes=1 if a.kind=='trace'else 2
    run(a)
