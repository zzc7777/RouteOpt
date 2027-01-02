"""Balanced development only. No reserved parent names or imported test prices."""
from common28 import *
from build28 import guard
from live_run27 import check_calls
import argparse
import run26, run25 as old, cross_run27 as parent, queue_run27 as qr
prior = old.prior
ARMS = ('A','P','R','N','manual','zero','edit','point')
screen_summary = run26.screen_summary
audit_activity = qr.audit_activity


def flags(m,model,trace=False,day=False):
    req(m in ARMS,'unknown method')
    if m in ('zero','edit'):
        env = parent.flags('manual',None,trace,day)
        env.update(HP_ACTION27='direct',HP_EDIT25='net',HP_INTERVAL28=m,
                   HP_MODEL27=str(check_model(model)))
        return env
    return parent.flags(m,'margin1',trace,day)


def fingerprint(arms):
    # Only the legacy pointer arm reads the previous checkpoint.
    qr.LIST = DIR
    qr.BINARY = BINARY
    h = qr.fingerprint({k:v for k,v in arms.items() if 'HP_INTERVAL28' not in v})
    files = [HERE/n for n in ('common28.py','run28.py','build28.py','train28.py','interval28.inc',
                              'targets28.py','test28.py','witness28.py')]
    files += [V10/n for n in ('cross_run27.py','cross_build27.py','cross_witness27.py')]
    for env in arms.values():
        if 'HP_INTERVAL28' in env:
            file = Path(env['HP_MODEL27'])
            log = file.parent/'fit.json'
            info = f.read(log)
            req(file == check_model(info['name']),'wrong network')
            files += [file,log,storage('targets',info['data'])/'done.json']
    h.update({str(p):f.sha(p) for p in files})
    return h


def run(a):
    guard()
    check_calls()
    prior.OUT=OUT
    prior.method_check=audit_activity
    old.OUT=OUT
    methods=a.methods
    req(methods[0]=='A' and len(set(methods))==len(methods)>=2 and 1<=a.count<=10 and 1<=a.pack<=40,
        'expect unique arms and full control')
    home=OUT/'runs'/pr.checked(a.name)
    req(home.resolve()==home,'unexpected redirect')
    home.mkdir(parents=True,exist_ok=True)
    trace=a.kind=='trace';day=False
    lib={m:flags(m,a.model,trace,day)for m in methods}
    spec=dict(kind=a.kind,trace=trace,rep=a.rep,passes=a.passes,arms=lib,
              development_only=True,positive_stages=True,limit=45,hashes=fingerprint(lib))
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
        if a.passes==2:schedule+=[[2,g if day else g[::-1],m[::-1]]for p,g,m in schedule[::-1]]
        spec['schedule']=schedule
        f.publish(home/'plan.json',f.encoded(spec),a.verify)
        print(home.name,a.kind,len(groups),'groups',methods,flush=True)
        if trace:
            import witness28
            witness28.replay(home,spec,a.verify)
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
    p.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    p.add_argument('--methods',nargs='+',choices=ARMS,default=["A","manual","edit"])
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model',default='gain1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
