"""Test early initialization with the same GNN and conserved ordinary bank."""
from common28 import *
from types import FunctionType, SimpleNamespace
import inspect, transfer28
from collections import defaultdict
import argparse
import blocked_build28, front_build28 as build
import event_run28 as event, timed_run28, direct_run28 as base, live_train28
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
                not any(int(t[j])for j in ('derived','joined','seed_base','edges','tried')) and
                (ai or cut==0),'event edits')
        else:"""+a).replace(b,"if mode!='net' and 'HP_LIVE28' not in flags:req(float(t['infer'])==0,'rule infer')")
    anchor="and flags.get('HP_JOIN25')=='X'),'subsequence trace')"
    req(src.count(anchor)==1,'unexpected v8 trace validator')
    src=src.replace(anchor,"and (flags.get('HP_JOIN25')=='X' or flags.get('HP_LIVE28'))),'subsequence trace')"+
                   "\n    if flags.get('HP_TRACE25') and flags.get('HP_LIVE28'):req(not f.rows(folder/'skipped25.csv'),'unexpected second repair')")
    extra="else:req(not base and not extra,'unexpected initial columns')"
    rounds="priced_rounds=int(t['calls'])-int(base>0)"
    req(src.count(extra)==src.count(rounds)==1,'unexpected v8 first batch checks')
    src=src.replace(rounds,"priced_rounds=int(t['calls'])-int(base>0 or extra>0)").replace(extra,
        """elif flags.get('HP_FRONT28'):
                req(not base and extra==min(160,2*int(z['n'])+4,int(t['kept'])) and
                    bool(extra)==bool(int(t['calls'])) and 0<=int(t['frontnew28'])<=int(t['frontx28'])<=extra and
                    int(t['frontnew28'])+int(t['changed28'])<=int(t['novel28']),'bad initial repair counts')
            else:req(not base and not extra and not int(t['frontx28']) and not int(t['frontnew28']),'unexpected initial columns')""")
    state=vars(old).copy()
    exec(compile(src,'<one event per historical bank>','exec'),state)
    old.method_check=state['method_check']


def configure(a):
    blocked_build28.guard()
    build.guard()
    check_calls()
    old.E=(*old.E,'starter_tag','quote_tag','bank28','input28','nsource28','ncut28',
           'changed28','event28','skip28','novel28','frontnew28','frontx28')
    old.OUT=old.prior.OUT=OUT
    old.prior.method_check=old.method_check
    trace=a.kind=='trace'
    def flags(m):
        if m=='insert':return dict(base.flags('history',a.model,trace),HP_LIVE28='insert',HP_FRONT28='1')
        if m=='edit':return dict(base.flags('edit',a.model,trace),HP_MIX28='1',HP_FRONT28='1')
        if m=='now':return dict(base.flags('edit',a.model,trace),HP_MIX28='1')
        req(m=='A','unknown control')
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
               'delta_build28.py','delta_run28.py','delta_witness28.py','transfer28.py',
               'front_build28.py','front_run28.py','front_witness28.py',*scripts]
        h.update({str((HERE/p).resolve()):f.sha(HERE/p)for p in paths})
        req(h[str(build.PROGRAM)]==f.sha(build.PROGRAM),'wrong startup binary')
        return h
    return SimpleNamespace(audit_activity=old.method_check,screen_summary=base.screen_summary),lib,fingerprint


def identity(home,spec):
    states=defaultdict(dict)
    across={}
    for t in f.rows(home/'trials.csv'):
        k,m=t['block'],t['arm']
        if m=='A':continue
        states[k,t['pass_id']][m]=t
        tag=tuple(t[j]for j in ('input28','bank28','starter_tag','quote_tag','skip28','novel28',
            'ncut28','changed28','frontnew28','frontx28','seed_extra'))
        req(across.setdefault((k,m),tag)==tag,'pass changed')
    for (key,p),r in states.items():
        ref=r['insert']
        for m,t in r.items():
            skip,cut,source,new,n,x=(int(t[j])for j in ('skip28','ncut28','nsource28','novel28','changed28','frontnew28'))
            req(0<=skip<=cut<=source and 0<=n+x<=new<=2*(cut-skip) and t['input28']==ref['input28'] and
                int(t['kept'])==int(ref['kept'])+new and (new or t['bank28']==ref['bank28']),'lost ordinary columns')
            if m!='insert':
                req(all(t[j]==r['edit'][j]for j in ('bank28','kept','skip28','novel28','ncut28','nsource28','net')),
                    'changed graph or input bank')
            if not n+x and m=='edit':
                req(all(t[j]==ref[j]for j in ('starter_tag','quote_tag','signature','root_it','nodes','addH','simplex','exact')),
                    'difference without contributing new keys '+key)
    for m in ('insert','edit','now'):
        items=[r[m]for (key,p),r in states.items()if p=='1']
        print(m,'initial, new initial, quoted, new quoted',
              *(sum(int(t[j])for t in items)for j in ('seed_extra','frontnew28','addH','changed28')),flush=True)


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
    a.model='blocked1'
    a.methods=['A','insert','edit','now']
    a.kernel='front'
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
        exec(compile(code.replace("kernel='delta'","kernel='front'"),'<paired transfer>','exec'),ctx)
        ctx['main'](a)
