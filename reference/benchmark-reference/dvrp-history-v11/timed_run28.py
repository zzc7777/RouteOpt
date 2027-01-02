"""Replay matched kernels with an explicit clock and sequence identity guard."""
from common28 import *
import timing28, live_run28, direct_run28, live_train28
import argparse, importlib
from types import FunctionType
import run25 as old
prior=old.prior


def configure(a):
    name = a.kernel
    is_arrival = name=='arrival'
    base = live_run28 if name=='live' else direct_run28
    directory,exe = timing28.paths(name)
    timing28.guard(name)
    base.check_calls()
    old.E = (*old.E,'bank28','starter_tag','quote_tag')
    old.OUT = prior.OUT = OUT
    prior.method_check = base.audit_activity
    log = f.read(storage('mask',a.model)/'fit.json')
    req(log['data']==('admit1' if is_arrival else 'full1'),'wrong model family')
    def flags(m):
        if not is_arrival or m!='insert':
            if is_arrival:req(m in ('A','history','oldrank','edit'),'unknown admission policy')
            return base.flags(m,a.model,a.kind=='trace')
        env = base.flags('history',a.model,a.kind=='trace')
        return dict(env,HP_LIVE28='insert')
    lib = {m:flags(m) for m in a.methods}
    fn = base.fingerprint
    patched = FunctionType(fn.__code__,dict(fn.__globals__,LIVE=directory,DIRECT=directory,PROGRAM=exe))
    def fingerprint():
        h = patched(lib)
        paths = ['timing28.py','timed_run28.py']
        if is_arrival:
            paths += ['arrival_build28.py','arrival_data28.py','arrival28.inc','order_teacher28.py','arrival_witness28.py']
        h.update({str(HERE/p):f.sha(HERE/p)for p in paths})
        req(str(exe) in h and h[str(exe)]==f.sha(exe),'wrong timed program')
        return h
    return base,lib,fingerprint


def identity(home,spec):
    summary = {}
    signatures = {}
    own = {}
    for r in f.rows(home/'trials.csv'):
        arm = r['arm']
        if arm=='A':continue
        pair = r['block'],arm
        current = tuple(r[key]for key in ('bank28','starter_tag','seed_extra','kept','variants'))
        req(own.setdefault(pair,current)==current,'changed across passes')
        paired = arm!='oldrank' and (spec['kernel']!='arrival' or 'HP_LIVE28'in spec['arms'][arm])
        if paired:req(signatures.setdefault(r['block'],current)==current,'different history or startup')
        record=summary.setdefault(arm,[0,0,0])
        for j,key in enumerate(('derived','net','addH')):
            record[j]+=int(r[key])
    print('Direct edits, network calls, total historical negatives',summary,flush=True)


def run(a):
    base,lib,fingerprint=configure(a)
    methods=a.methods
    req(methods[0]=='A' and len(set(methods))==len(methods)>=2 and 1<=a.count<=10 and 1<=a.pack<=40,
        'expect unique arms and full control')
    home=storage('runs',a.name)
    home.mkdir(parents=True,exist_ok=True)
    trace=a.kind=='trace'
    spec=dict(kind=a.kind,trace=trace,rep=a.rep,passes=a.passes,arms=lib,kernel=a.kernel,
              development_only=True,positive_stages=True,limit=45,hashes=fingerprint())
    with f.exclusive(OUT),f.exclusive(home):
        old.archive(spec['hashes'],a.verify)
        spec['states']=prior.panel(a.rep,a.count,trace,a.verify)
        keys=list(spec['states'])
        step=1 if trace else a.pack
        groups=[keys[i:i+step]for i in range(0,len(keys),step)]
        schedule=[]
        for j,g in enumerate(groups):
            z=j%len(methods)
            schedule.append([1,g,methods[z:]+methods[:z]])
        if a.passes==2:schedule+=[[2,g[::-1],m[::-1]]for p,g,m in schedule[::-1]]
        spec['schedule']=schedule
        f.publish(home/'plan.json',f.encoded(spec),a.verify)
        print(home.name,a.kind,len(groups),'groups',methods,flush=True)
        if trace:
            module=importlib.import_module(a.kernel+'_witness28')
            module.replay(home,spec,a.verify)
        else:
            old.fixed(home,spec,a.verify)
            for j,(p,g,names)in enumerate(schedule):
                for m in names:
                    entry=home/f'p{p}'/f'b{j}'/m
                    folder=entry/f.read(entry/'receipt.json')['folder']
                    base.audit_activity(folder,lib[m],f.rows(folder/'stages.csv'))
            identity(home,spec)
            base.screen_summary(home,spec,a.verify)
        req(fingerprint()==spec['hashes'],'source changed while running')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('kernel',choices=timing28.KERNELS)
    p.add_argument('name')
    p.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    p.add_argument('--methods',nargs='+',required=True)
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model')
    p.add_argument('--verify',action='store_true')
    a=p.parse_args()
    if not a.model:a.model='admit1'if a.kernel=='arrival'else'smooth1'
    run(a)
