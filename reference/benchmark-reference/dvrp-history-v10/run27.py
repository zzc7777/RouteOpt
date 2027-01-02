"""Paired controls for an OLD route editing policy. Development only."""
from common27 import *
from build27 import guard
import argparse
import policy27
import run25 as old
import run26
prior=old.prior
ARMS=('A','P','R','N','rule','whole','fixed','direct')
screen_summary=run26.screen_summary


def flags(m,model,trace=False,day=False):
    req(m in ARMS,'invalid arm')
    if m in ARMS[:4]:return run26.flags(m,model,trace,day)
    options=dict(run26.flags('R',model,trace,day),HP_ACTION27=m)
    if m!='rule':options.update(HP_EDIT25='net',HP_MODEL27=str(policy27.check(model)))
    return options


def fingerprint(arms):
    old.BASE=BASE;old.EXE=EXE
    h=old.fingerprint(arms)
    more={HERE/name for name in ('run27.py','witness27.py','contracts27.py','common27.py',
            'learn27.py','policy27.py','native27.py','label27.py','export27.py',
            'actions27.inc','rewrite27.hpp','build27.py')}
    more.update(V9/name for name in ('run26.py','exchange26.py','witness26.py'))
    for env in arms.values():
        if 'HP_MODEL27'not in env:continue
        path=Path(env['HP_MODEL27'])
        info=path.parent/'fit.json'
        labels=storage('imitation',f.read(info)['labels'])/'done.json'
        more.update([path,info,labels,storage('graph',f.read(labels)['graph'])/'done.json',
                     OUT/'native'/'done.json'])
        req(not set(f.read(info)['fit'])&INNER and set(f.read(info)['inner'])<=INNER
            and all(pr.SPLIT[t]=='train'for t in f.read(info)['fit']),'mixed training data')
    h.update({str(q):f.sha(q)for q in sorted(more)})
    return h


def audit_activity(folder,params,rows):
    info=old.method_check(folder,params,rows)
    if 'HP_ACTION27'in params:
        for z,t in zip(rows,info,strict=True):
            req(int(t['seed_extra'])<=min(160,2*int(z['n'])+4)
                and not any(int(t[k])for k in ('joined','derived','edges','child_offers','parallel')),
                'additional edit or pricing intervention')
    return info


def run(a):
    guard()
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
            import witness27
            witness27.replay(home,spec,a.verify)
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
    p.add_argument('--model',default='conv1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
