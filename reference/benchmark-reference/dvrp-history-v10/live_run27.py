"""Development comparisons with and without price-conditioned edits."""
from common27 import *
from live_build27 import guard,LIVE,BINARY,EXT
import argparse
import inspect
import live_policy27
import run25 as old
import run26,run27
prior=old.prior
ARMS=('A','P','R','N','manual','static','lock','react')
screen_summary=run26.screen_summary
audit_activity=run27.audit_activity


def flags(m,model,trace=False,day=False):
    req(m in ARMS,'bad method')
    if m in ARMS[:4]:return run26.flags(m,model,trace,day)
    env=run26.flags('R',model,trace,day)
    if m=='manual':env.update(HP_ACTION27='rule',HP_RESPOND27='manual')
    else:
        prior,conditional=live_policy27.files(model)
        env.update(HP_ACTION27='direct',HP_MODEL27=str(prior),HP_EDIT25='net')
        if m!='static':env.update(HP_RESPOND27=m,HP_PRESSURE27=str(conditional))
    return env


def fingerprint(arms):
    old.BASE=LIVE;old.EXE=BINARY
    h=old.fingerprint(arms)
    more={HERE/name for name in ('run27.py','live_run27.py','live_build27.py','live_witness27.py',
          'live_policy27.py','live_train27.py','live_audit27.py','live_labels27.py','witness27.py',
          'contracts27.py','common27.py','learn27.py','policy27.py','native27.py','label27.py',
          'export27.py','advantage27.py','counter27.py','actions27.inc','rewrite27.hpp','build27.py',*EXT)}
    more.update(V9/name for name in ('run26.py','exchange26.py','witness26.py'))
    for env in arms.values():
        if 'HP_MODEL27'not in env:continue
        path=Path(env['HP_MODEL27'])
        info=path.parent/'fit.json'
        spec=f.read(info)
        labels=storage('imitation',spec['initial'])/'done.json'
        more.update([path,info,path.parent/'pressure.txt',labels,
                    storage('quotes',spec['dataset'])/'done.json',
                    storage('graph',f.read(labels)['graph'])/'done.json',OUT/'native'/'done.json'])
    h.update({str(q):f.sha(q)for q in sorted(more)})
    return h


def check_calls():
    # The unpriced v8 network acts on finished routes; the new encoder
    # acts on parents before feasibility checks, even for an empty bank.
    src=inspect.getsource(old.method_check)
    original="int(mode=='net' and int(t['variants'])>0)"
    req(src.count(original)==1,'different legacy validator')
    revised=src.replace(original,"int(mode=='net' and int(t['parents' if 'HP_ACTION27'in flags else 'variants'])>0)")
    state=vars(old).copy()
    exec(compile(revised,'<v8 validator with parent count>','exec'),state)
    old.method_check=state['method_check']


def run(a):
    guard()
    check_calls()
    prior.OUT=OUT
    prior.method_check=audit_activity
    old.OUT=OUT
    methods=a.methods
    req(methods[0]=='A' and len(set(methods))==len(methods)>=2 and 0<=a.count<=100 and 1<=a.pack<=40,
        'expect unique arms and full control')
    home=OUT/'runs'/pr.checked(a.name)
    req(home.resolve()==home,'unexpected redirect')
    home.mkdir(parents=True,exist_ok=True)
    trace=a.kind=='trace';day=a.kind=='day'
    lib={m:flags(m,a.model,trace,day)for m in methods}
    spec=dict(kind=a.kind,trace=trace,rep=a.rep,passes=a.passes,arms=lib,
              development_only=True,positive_stages=True,limit=45,hashes=fingerprint(lib))
    with f.exclusive(OUT),f.exclusive(home):
        old.archive(spec['hashes'],a.verify)
        if day:
            spec['cases']=pr.case_list(pr.MAIN,a.rep)
            groups=list(pr.MAIN)
        else:
            spec['states']=prior.panel(a.rep,a.count,trace,a.verify)
            keys=list(spec['states'])
            step=1 if trace else a.pack
            groups=[keys[i:i+step] for i in range(0,len(keys),step)]
        schedule=[]
        for j,g in enumerate(groups):
            z=j%len(methods)
            schedule.append([1,g,methods[z:]+methods[:z]])
        if a.passes==2:schedule+=[[2,g if day else g[::-1],m[::-1]]for p,g,m in schedule[::-1]]
        spec['schedule']=schedule
        f.publish(home/'plan.json',f.encoded(spec),a.verify)
        print(home.name,a.kind,len(groups),'groups',methods,flush=True)
        if day:prior.continuous(home,spec,a.verify)
        elif trace:
            import live_witness27
            live_witness27.replay(home,spec,a.verify)
        else:
            # Verify the additional repair checks on the signed trial folders
            # after the same v8 replay and proof checks, before reporting.
            old.fixed(home,spec,a.verify)
            for j,(p,g,names)in enumerate(schedule):
                for m in names:
                    entry=home/f'p{p}'/f'b{j}'/m
                    folder=entry/f.read(entry/'receipt.json')['folder']
                    audit_activity(folder,lib[m],f.rows(folder/'stages.csv'))
            screen_summary(home,spec,a.verify)
        req(fingerprint(lib)==spec['hashes'],'source changed while running')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name')
    p.add_argument('--kind',choices=['trace','fixed','day'],default='fixed')
    p.add_argument('--methods',nargs='+',choices=ARMS,default=list(ARMS))
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model',default='current1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
