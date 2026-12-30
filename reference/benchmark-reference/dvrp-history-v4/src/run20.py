"""Run whole dynamic trajectories on the development panel. No stage replay or oracle input."""
from pathlib import Path
import host20
import argparse,os,sys,subprocess,time,zipfile,uuid,math
from types import SimpleNamespace
from build20 import root,v3,dst
import confirm19 as c
f=c.f
EXE=dst/'x/b/Release/dvrp_solve.exe'
DEV=('c107','c207','r109','rc107','r209','rc207','r107','r207')
ARMS=('A','FH','FU','FG','FC','FQ','FM')
def flags():
    cfg=c.methods()['arms']
    cfg['FM']=dict(cfg['FQ'],HP_MODEL18=str(c.v2/'path18.txt'))
    return {k:dict(cfg[k],HP_DAY20='1') for k in ARMS}
def inputs(a,out):
    if a.panel=='dev':
        days=f.panel(SimpleNamespace(project=root,replicate=a.rep,mode='dev',manifest=None))[0]
        f.require({d['parent'] for d in days}==set(DEV),'development split changed')
        return {k:next(d for d in days if d['parent']==k) for k in DEV}
    f.require(a.rep==1,'pilot disclosure must be 1')
    pilot=f.read(v3/'hold19.json')
    result={}
    with zipfile.ZipFile(root/'build/hp19-evidence/audit19.zip') as z:
        for k,r in pilot.items():
            f.require(k.startswith('hg_') and k.endswith('_10_1') and k.isidentifier(),'pilot input')
            p=out/'inputs'/(k+'_d100_r01.txt')
            data=z.read('external/inputs/'+p.name)
            f.require(f.digest(data)==r['input_sha'],'pilot identity')
            f.publish(p,data)
            sig,coords,n=f.identity(p)
            f.require((sig,coords,n)==(r['static'],r['layout'],100),'pilot signature')
            result[k]=dict(parent=k,file=str(p),sha=r['input_sha'],static_id=sig,planned=n)
    return result
def split(s,all_names):
    names=list(all_names) if s=='all' else s.split(',')
    f.require(len(names)>0 and len(set(names))==len(names) and set(names)<=set(all_names),
              'Choose from '+','.join(all_names))
    return names
def schedule(cases,arms,repeats):
    for rep in range(1,repeats+1):
        for i,k in enumerate(cases):
            shift=(i+(rep-1)//2)%len(arms)
            order=arms[shift:]+arms[:shift]
            if rep%2==0:order.reverse()
            for m in order:yield (k,m,rep)
def protocol(a,out):
    days=inputs(a,out)
    names=split(a.cases,days)
    arms=split(a.arms,ARMS)
    opts=flags()
    files=[EXE,dst/'digests.json',v3/'arms19.json',Path(__file__),Path(__file__).with_name('build20.py'),
           c.v2/'full18.py',v3/'confirm19.py',Path(host20.__file__)]
    for k in arms:
        if 'HP_MODEL18' in opts[k]:files.append(Path(opts[k]['HP_MODEL18']))
    h={str(p):f.sha(p) for p in files}
    return dict(panel=a.panel,rep=a.rep,cases={k:days[k] for k in names},
                arms={k:opts[k] for k in arms},files=h,
                args=['--profile','aligned','--resource-mode','full','--stage-seconds',str(a.limit)],
                exe=str(EXE),limit=a.limit,schedule=list(schedule(names,arms,a.repeats)))
def jobdir(out,k,m,r):return out/('p'+str(r))/k/m
def job(plan,out,k,m,r):
    import psutil
    target=jobdir(out,k,m,r)
    if (target/'receipt.json').exists():return
    case=plan['cases'][k]
    src=Path(case['file'])
    f.require(f.sha(src)==case['sha'] and all(f.sha(p)==h for p,h in plan['files'].items()),'input/code changed')
    h=host20.check()
    env={k:v for k,v in os.environ.items() if not k.upper().startswith(('HP_','D6_','HG_'))}
    place=target/uuid.uuid4().hex[:12]
    place.mkdir(parents=True)
    env.update(plan['arms'][m],HP_CSV=str(place/'stages.csv'))
    cmd=[plan['exe'],str(src),*plan['args']]
    create=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0)|getattr(subprocess,'CREATE_NO_WINDOW',0)
    start=time.time()
    print('begin',time.strftime('%H:%M:%S'),r,k,m,flush=True)
    psutil.cpu_percent(None)
    with (place/'log.txt').open('wb') as log:
        t=time.perf_counter()
        proc=subprocess.Popen(cmd,cwd=place,env=env,stdout=log,stderr=subprocess.STDOUT,creationflags=create)
        peak=0
        low=h['free_gib']
        try:
            handle=psutil.Process(proc.pid)
            while proc.poll() is None:
                peak=max(peak,handle.memory_info().rss)
                low=min(low,psutil.virtual_memory().available/2**30)
                try:proc.wait(timeout=.5)
                except subprocess.TimeoutExpired:pass
        except (psutil.NoSuchProcess,psutil.AccessDenied):pass
        proc.wait()
        h.update(peak_sample_mb=round(peak/2**20,2),min_free_gib=low)
        outer=time.perf_counter()-t
    h.update(cpu_during=psutil.cpu_percent(None),free_after=psutil.virtual_memory().available/2**30)
    rec=dict(key=[k,m,r],started=start,outer=outer,exit=proc.returncode,host=h,dir=place.name,
             args=cmd,input=case['sha'],files={p.name:f.sha(p) for p in place.iterdir() if p.is_file()})
    f.publish(target/'receipt.json',f.encoded(rec))
    if proc.returncode not in (0,3,4,5):
        raise RuntimeError((place,(place/'log.txt').read_bytes()[-600:]))
    zs=f.rows(place/'stages.csv')
    f.require(zs and len(zs)<=case['planned']+1 and (proc.returncode!=0 or
         (len(zs)==case['planned']+1 and all(z['status']=='Optimal' for z in zs))),str(target))
    print('end',r,k,m,round(outer,4),zs[-1]['stage'],zs[-1]['status'],
          't0',round(float(zs[0]['seconds']),4),'dyn',round(sum(float(z['seconds']) for z in zs[1:]),4),flush=True)
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--panel',choices=['dev','pilot'],default='dev')
    p.add_argument('--rep',type=int,default=4)
    p.add_argument('--cases',default='c107')
    p.add_argument('--arms',default='A,FH,FU')
    p.add_argument('--limit',type=int,default=45)
    p.add_argument('--repeats',type=int,choices=[1,2,3,4],default=1)
    p.add_argument('--max-jobs',type=int)
    a=p.parse_args()
    f.require(1<=a.limit<=900 and 1<=a.rep<=20,'limits')
    out=a.out.resolve()
    out.mkdir(parents=True,exist_ok=True)
    with f.exclusive(out):
        plan=protocol(a,out)
        f.publish(out/'plan.json',f.encoded(plan))
        done=0
        for k,m,r in plan['schedule']:
            if (jobdir(out,k,m,r)/'receipt.json').exists():continue
            if a.max_jobs!=None and done>=a.max_jobs:break
            job(plan,out,k,m,r)
            done+=1
    print('New jobs',done,flush=True)
if __name__=='__main__':main()