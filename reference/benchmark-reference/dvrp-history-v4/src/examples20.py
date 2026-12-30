"""Illustrative timing only. Explicitly re-exposed r03 instances with a nonempty initial plan."""
from pathlib import Path
import argparse
from types import SimpleNamespace
import run20 as r
from run20 import f,root
EXAMPLES=('r106','c103','rc103')
def plan_for(a):
    f.require(a.rep==3 and a.panel=='examples' and 1<=a.limit<=900 and 1<=a.repeats<=4,
              'Examples use disclosure 3')
    rows=f.rows(root/f.BENCH/'parents.csv')
    allowed={z['parent'] for z in rows if z['split']=='test' and 0<int(z['planned'])<100 and
             int(z['planned'])==int(z['reached']) and z['end_status']=='Optimal' and z['recording'].endswith('_r03')}
    f.require(set(EXAMPLES)==allowed,'Expected the three previously completed days with positive initial demand')
    panel=f.panel(SimpleNamespace(project=root,mode='reexposed',manifest=None,replicate=3))[0]
    names=r.split(a.cases,EXAMPLES)
    days={k:next(z for z in panel if z['parent']==k) for k in names}
    arms=r.split(a.arms,r.ARMS)
    flags=r.flags()
    files=[r.EXE,r.dst/'digests.json',r.v3/'arms19.json',Path(__file__),Path(r.__file__),
           Path(__file__).with_name('build20.py'),r.c.v2/'full18.py',r.v3/'confirm19.py',Path(r.host20.__file__)]
    for k in arms:
        if 'HP_MODEL18' in flags[k]:files.append(Path(flags[k]['HP_MODEL18']))
    return dict(panel=a.panel,rep=3,cases=days,arms={k:flags[k] for k in arms},files={str(p):f.sha(p) for p in files},
                args=['--profile','aligned','--resource-mode','full','--stage-seconds',str(a.limit)],
                exe=str(r.EXE),limit=a.limit,schedule=list(r.schedule(names,arms,a.repeats)))
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--out',type=Path,required=True)
    ap.add_argument('--cases',default='all')
    ap.add_argument('--arms',default='A,FH,FU')
    ap.add_argument('--rep',type=int,default=3)
    ap.add_argument('--panel',default='examples')
    ap.add_argument('--limit',type=int,default=45)
    ap.add_argument('--repeats',type=int,default=1)
    ap.add_argument('--max-jobs',type=int)
    a=ap.parse_args()
    directory=a.out.resolve()
    directory.mkdir(parents=True,exist_ok=True)
    with f.exclusive(directory):
        plan=plan_for(a)
        f.publish(directory/'plan.json',f.encoded(plan))
        new=0
        for k,m,p in plan['schedule']:
            if (r.jobdir(directory,k,m,p)/'receipt.json').exists():continue
            if a.max_jobs!=None and new>=a.max_jobs:break
            r.job(plan,directory,k,m,p)
            new+=1
        print('New examples',new,flush=True)
