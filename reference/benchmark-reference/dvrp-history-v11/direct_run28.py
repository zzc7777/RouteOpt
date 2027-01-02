"""Quote old-order edits under actual current root prices. Fixed development only."""
from common28 import *
from direct_build28 import guard,DIRECT,PROGRAM
import argparse
import inspect
import run25 as old,run26,queue_run27 as qr,live_train28
prior = old.prior
ARMS = ('A','history','oldrank','undo','dp','edit')
screen_summary = run26.screen_summary


def flags(m,model,trace=False,day=False):
    req(m in ARMS and not day,'unknown method')
    if m=='A':return run26.flags('A',None,trace,False)
    env = dict(HP_METHOD='record',HP_ARM10='A',HP_EDIT25='rule',HP_TWIN25='1',
               HP_FAN25='0',HP_BATCH25='4',HP_PASSES25='4')
    if trace:env['HP_TRACE25']='1'
    if m=='oldrank':
        path=pr.ROOT/'build/hp25/training/grow2'
        log=f.read(path/'fit.json')
        req(log['model']==f.sha(path/'policy.txt') and set(log['inner'])==INNER,'legacy model')
        env.update(HP_EDIT25='net',HP_MODEL25=str(path/'policy.txt'))
    if m in ('dp','undo','edit'):
        env['HP_LIVE28']='mask' if m=='edit' else m
        if m=='edit':
            env['HP_LMODEL28']=str(live_train28.check(model))
    return env


def fingerprint(lib):
    qr.LIST=DIRECT
    qr.BINARY=PROGRAM
    h=qr.fingerprint(lib)
    paths=[HERE/fn for fn in ('common28.py','live_build28.py','live28.inc','live_data28.py',
            'live_train28.py','direct_build28.py','direct_run28.py','direct_witness28.py')]
    paths+=[V10/'cross_build27.py']
    for env in lib.values():
        if 'HP_LMODEL28' not in env:continue
        file=Path(env['HP_LMODEL28'])
        info=file.parent/'fit.json'
        t=f.read(info)
        req(live_train28.check(t['name'])==file,'mask mismatch')
        paths+=[file,info,storage('graphs',t['data'])/'done.json']
    h.update({str(p):f.sha(p)for p in paths})
    return h


def check_calls():
    # No seed call. Every price from the first one can invoke the mask.
    s = inspect.getsource(old.method_check)
    def edit(a,b):
        nonlocal s
        req(s.count(a)==1,'validator interface '+a)
        s = s.replace(a,b)
    edit("derived<=max(0,int(t['calls'])-1)*", "derived<=max(0,int(t['calls'])-int('HP_LIVE28' not in flags))*")
    edit("if flags.get('HP_JOIN25')!='X' and not flags.get('HP_MOVE25'):",
         "if flags.get('HP_JOIN25')!='X' and not flags.get('HP_MOVE25') and not flags.get('HP_LIVE28'):")
    edit("and flags.get('HP_JOIN25')=='X'),'subsequence trace'",
         "and (flags.get('HP_JOIN25')=='X' or flags.get('HP_LIVE28'))),'subsequence trace'")
    edit("req(int(t['net'])==int(mode=='net' and int(t['variants'])>0),'network call')",
         """if flags.get('HP_LIVE28')=='mask':
            req(mode=='rule' and 'HP_LMODEL28' in flags and
                int(t['net'])==(int(t['calls']) if int(t['kept']) else 0) and (not derived or int(t['net'])>0) and
                (int(t['net'])>0)==(float(t['infer'])>0.),'mask calls')
        else:req(int(t['net'])==int(mode=='net' and int(t['variants'])>0),'network call')""")
    edit("if mode!='net':req(float(t['infer'])==0,'rule infer')",
         "if mode!='net' and flags.get('HP_LIVE28')!='mask':req(float(t['infer'])==0,'rule infer')")
    state = vars(old).copy()
    exec(compile(s,'<v8 validator for live edits>','exec'),state)
    old.method_check = state['method_check']


def audit_activity(folder,params,rows):
    info=old.method_check(folder,params,rows)
    if 'HP_LIVE28' in params:
        for z,t in zip(rows,info,strict=True):
            req(not any(int(t[i])for i in ('seed_extra','seed_base','joined','edges','child_offers',
                'parallel','tried','inline_rounds')) and int(t['offered'])<=
                int(t['calls'])*min(160,4*int(z['n'])+4),'direct pricing limit')
    return info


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
            import direct_witness28
            direct_witness28.replay(home,spec,a.verify)
        else:
            # Verify the additional repair checks on the signed trial folders
            # after the same v8 replay and proof checks, before reporting.
            old.fixed(home,spec,a.verify)
            for j,(p,g,names)in enumerate(schedule):
                for m in names:
                    entry=home/f'p{p}'/f'b{j}'/m
                    folder=entry/f.read(entry/'receipt.json')['folder']
                    audit_activity(folder,lib[m],f.rows(folder/'stages.csv'))
            starts={}
            extra={}
            for r in f.rows(home/'trials.csv'):
                if r['arm'] in ('A','oldrank'):continue
                key=r['block']
                sig=tuple(r[t]for t in ('seed_extra','starter_tag','kept','variants') if t in r)
                req(starts.setdefault(key,sig)==sig,'different inherited libraries')
                rec=extra.setdefault(r['arm'],[0,0])
                rec[0]+=int(r['derived'])
                rec[1]+=int(r['net'])
            print('additional negatives and network calls',extra,flush=True)
            screen_summary(home,spec,a.verify)
        req(fingerprint(lib)==spec['hashes'],'source changed while running')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name')
    p.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    p.add_argument('--methods',nargs='+',choices=ARMS,default=["A","history","edit"])
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model',default='smooth1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
