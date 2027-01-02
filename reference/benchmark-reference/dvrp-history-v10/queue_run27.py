"""Fixed controls for direct generative action queues on prior columns only."""
from common27 import *
from queue_build27 import guard,LIST,BINARY
from live_run27 import check_calls
import argparse
import policy27
import run25 as old
import run26,run27
prior=old.prior
ARMS=('A','P','R','N','manual','whole','fixed','edit','joint','jointwhole','jointfixed','single')
screen_summary=run26.screen_summary


def flags(m,model,trace=False,day=False):
    req(m in ARMS,'arm')
    if m in ARMS[:4]:return run26.flags(m,model,trace,day)
    mode=dict(manual='rule',jointwhole='whole',jointfixed='fixed',whole='whole',fixed='fixed').get(m,'direct')
    which='team1' if m.startswith('joint')else model
    opts=run27.flags(mode,which,trace,day)
    if m!='single':opts.update(HP_QUEUE27='1')
    return opts


def fingerprint(arms):
    # Use the tested v10 fingerprint with the active isolation path.
    run27.BASE=LIST;run27.EXE=BINARY
    detail=run27.fingerprint(arms)
    files=['queue_run27.py','queue_witness27.py','queue_build27.py','requests27.inc',
           'live_run27.py','advantage27.py','counter27.py','menu27.py','joint27.py','together27.py']
    detail.update({str(HERE/name):f.sha(HERE/name)for name in files})
    return detail


def audit_activity(folder,params,rows):
    info=run27.audit_activity(folder,params,rows)
    if 'HP_QUEUE27'in params:
        for z,t in zip(rows,info,strict=True):
            cap=min(2*int(z['n'])+4,160)*4
            req(int(t['variants'])<=cap+1,'command budget')
    return info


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
            import queue_witness27
            queue_witness27.replay(home,spec,a.verify)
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
    p.add_argument('--methods',nargs='+',choices=ARMS,default=list(ARMS[:10]))
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model',default='margin1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
