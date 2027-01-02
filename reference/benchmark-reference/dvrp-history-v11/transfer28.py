"""Frozen developmental transfer probe. No holdout or model selection paths."""
from common28 import *
import argparse
import delta_run28 as delta
import nds25 as nds
import run25 as old

ARCH=pr.ROOT/'build/hp25'
INDEX={
    'cohorts/legacy200/states.json':'055daec301a28d7687aa445fa43b8978a4634b6c3a9fd0d215dc523663ca91c0',
    'cohorts/legacy200/days.csv':'ceb8ee2e5164ded16febeae0120ce570dd0634aa105b4c100e4291e7b6a8250b',
    'cohorts/legacy800/states.json':'fa2f91aa6080fb287ad62150f34251d0797745c2fdea50e3378116dbebae77de',
    'cohorts/legacy800/days.csv':'135a34a81b082689457e6a05cc22aa461de5f3057d367fb70069bb4be40c92bb',
    'nds/valid/cold_recheck/lock.json':'2ea3219baa1edb7a2f036f97427e01f98aca22601391fffc6a377680ac44b99d',
    'nds/valid/cold_recheck/days.csv':'c06e3d109f57cedc507b964f99846b2a7a074e323a9eca7b5188aa57727b09d6'
}
COUNTS={'gh':8,'nds':3}


def samples(corpus):
    gh=corpus=='gh'
    req(corpus in COUNTS,'unknown corpus')
    pins={path:h for path,h in INDEX.items()if path.startswith('cohorts/')==gh}
    for path,h in pins.items():
        p=ARCH/path
        req(p.resolve()==p and f.sha(p)==h,'archive changed '+path)
    entries={}
    if gh:
        days=[]
        groups=[]
        for code in (200,800):
            home=ARCH/'cohorts'/('legacy'+str(code))
            z=f.rows(home/'days.csv')
            req(len(z)==6 and all(int(r['reached'])==100 for r in z),'incomplete GH archive')
            groups.append(z)
            for name,item in f.read(home/'states.json')['states'].items():
                slot=item['parent'],int(item['stage'])
                req(item['split']=='val' and slot not in entries,'not a development record')
                entries[slot]=(name,ARCH/'inputs'/(pr.checked(name)+'.dat'),item['sha'])
        for a,b in zip(*groups,strict=True):days.extend([a,b])
    else:
        # capture(..., True) verifies archived cold receipts and snapshots.
        # Never call the external generation, download or recording paths.
        panel=nds.read_inputs('valid')
        days,states,_=nds.capture(panel,True)
        req(len(days)==8 and len(states)==697,'wrong NDS archive')
        for name,(item,state,path,digest)in states.items():
            slot=item['parent'],int(state[0])
            req(item['split']=='valid' and slot not in entries,'unexpected NDS split')
            entries[slot]=('v28_'+name,path,digest)
    groups={}
    missed=[]
    count=COUNTS[corpus]
    for day in days:
        p=day['parent']
        req(p not in groups and p not in pr.SPLIT and int(day['planned'])==100,'wrong base period')
        n=int(day['reached'])
        req(sorted(t for k,t in entries if k==p)==list(range(1,n+1)),'non-consecutive record')
        indices=[1+((2*j+1)*100)//(2*count)for j in range(count)]
        groups[p]=indices
        missed.extend([dict(parent=p,stage=j)for j in indices if j>n])
    frames=[]
    ordered={}
    files={}
    parents=list(groups)
    for j in range(count):
        keys=[]
        for p in parents[j:]+parents[:j]:
            stage=groups[p][j]
            if (p,stage)not in entries:continue
            name,path,digest=entries[p,stage]
            req(path.resolve()==path and path.is_relative_to(ARCH) and f.sha(path)==digest,'bad snapshot')
            req(name not in ordered,'duplicate input')
            ordered[name]=dict(parent=p,stage=stage,split='val',sha=digest)
            files[name]=path
            keys.append(name)
        if keys:frames.append(keys)
    req(len(ordered)+len(missed)==len(groups)*count and set(parents)=={r['parent']for r in ordered.values()},
        'unmatched panel')
    return dict(source=corpus,pinned=pins,planned=groups,unreached=missed,states=ordered),files,frames


def main(a):
    home=storage('runs',a.name)
    home.mkdir(parents=True,exist_ok=True)
    driver,lib,dep=delta.configure(a)
    def fingerprint():
        h=dep()
        dependencies=[HERE/'transfer28.py']
        if a.source=='nds':dependencies+=[Path(n.__file__)for n in (nds,nds.data,nds.gh)]
        h.update({str(p):f.sha(p)for p in dependencies})
        return h
    with f.exclusive(OUT),f.exclusive(home):
        info,files,groups=samples(a.source)
        pr.MAIN=tuple(info['planned'])
        for k,path in files.items():
            target=OUT/'inputs'/(pr.checked(k)+'.dat')
            req(target.resolve()==target,'redirected states')
            f.publish(target,path.read_bytes(),a.verify)
            pr.snapshot(k,info['states'][k])
        methods=list(lib)
        schedule=[]
        for j,keys in enumerate(groups):
            i=j%len(methods)
            schedule.append([1,keys,methods[i:]+methods[:i]])
        schedule+=[[2,g[::-1],order[::-1]]for _,g,order in schedule[::-1]]
        spec=dict(**info,kernel='delta',kind='fixed',trace=False,arms=lib,passes=2,schedule=schedule,
                  positive_stages=True,development_only=True,limit=45,hashes=fingerprint())
        old.archive(spec['hashes'],a.verify)
        f.publish(home/'plan.json',f.encoded(spec),a.verify)
        print('Selected positive stages',len(files),'unreached',info['unreached'],flush=True)
        if a.plan:return
        old.fixed(home,spec,a.verify)
        for j,(p,g,names)in enumerate(schedule):
            for m in names:
                entry=home/f'p{p}'/f'b{j}'/m
                folder=entry/f.read(entry/'receipt.json')['folder']
                driver.audit_activity(folder,lib[m],f.rows(folder/'stages.csv'))
        driver.screen_summary(home,spec,a.verify)
        rows=f.rows(home/'trials.csv')
        if all(t['status']=='Optimal'for t in rows):
            delta.identity(home,spec)
        else:
            print('Retaining failures at their populated penalty. No all-optimal claim.')
        req(fingerprint()==spec['hashes'],'transfer dependencies changed')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('source',choices=COUNTS)
    cli.add_argument('name')
    cli.add_argument('--verify',action='store_true')
    cli.add_argument('--plan',action='store_true')
    a=cli.parse_args()
    a.kernel='delta'
    a.kind='fixed'
    a.model='blocked1'
    a.methods=['A','insert','edit','mix']
    main(a)
