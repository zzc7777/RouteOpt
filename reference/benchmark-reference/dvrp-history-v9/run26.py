"""Fixed-input or continuous development runs for the single startup edit.

Only previously declared validation parents are eligible. Each arm runs
on the identical binary. Trace mode is never used for time comparisons.
"""
from build26 import (pr,req,f,guard,BASE,OUT,HERE,V8,EXE,EXTRA)
from exchange26 import INNER,REPEAT
from pathlib import Path
from collections import defaultdict
import argparse
import run25 as old
import learn26
import bank26
import exporter26
import credit26
import family26
import numpy as np

prior=old.prior
LEGACY=dict(A='A',P='R0b4p4P',R='R0b2p4TMO-firstbase_repeatp',N='N0b2p4TMO-firstbase_repeatp',
            direct='R0b2p1TM-units',rank='N0b2p1TM-units_repeatp')
ARMS=(*LEGACY,'plan','ref','net','guide')


def weights(name):
    p=learn26.root(name)
    info=f.read(p/'fit.json')
    q=p/'value26.txt'
    req(info['name']==name and f.sha(q)==info['model'] and info['source']==f.sha(HERE/'learn26.py'),
        'model mismatch')
    req(set(info['inner'])==INNER and set(info['fit_parents']).isdisjoint(INNER)
        and all(pr.SPLIT[t]=='train' for t in [*info['inner'],*info['fit_parents']]),'invalid training split')
    tag=info['dataset']
    req(f.sha(credit26.data_dir(tag)/'done.json')==info['labels'] and
        f.sha(exporter26.home(tag)/'done.json')==info['graph'] and
        f.read(credit26.data_dir(tag)/'plan.json')['source']==credit26.source()and
        f.read(exporter26.home(tag)/'plan.json')['source']==exporter26.source(),'changed features or labels')
    return q


def flags(m,model,trace=False,day=False):
    if m in LEGACY:
        a=old.flags(LEGACY[m],trace,day)
        if 'HP_MODEL25'in a:req(f.sha(Path(a['HP_MODEL25']))==REPEAT,'legacy network changed')
        return a
    req(m in ARMS,'invalid method')
    a=dict(old.flags(LEGACY['direct'],trace,day),HP_FAMILY26=m)
    if m in ('net','guide'):a.update(HP_EDIT25='net',HP_MODEL26=str(weights(model)))
    return a


def fingerprint(arms):
    # The legacy fingerprint uses its own source directory, but must hash
    # the actual compiled binary, DLL, rendered source and evidence.
    old.BASE=BASE;old.EXE=EXE
    h=old.fingerprint(arms)
    more={HERE/j for j in [*EXTRA,'build26.py','run26.py','witness26.py','learn26.py','bank26.py',
                           *credit26.source(),*exporter26.source()]}
    for y in arms.values():
        if 'HP_MODEL26'in y:
            model=Path(y['HP_MODEL26'])
            tag=f.read(model.parent/'fit.json')['dataset']
            more.update([model,model.parent/'fit.json',credit26.data_dir(tag)/'plan.json',
                         credit26.data_dir(tag)/'done.json',exporter26.home(tag)/'plan.json',
                         exporter26.home(tag)/'done.json'])
    h.update({str(q):f.sha(q) for q in sorted(more)})
    return h


def audit_activity(folder,params,rows):
    info=old.method_check(folder,params,rows)
    if 'HP_FAMILY26'in params:
        for z,t in zip(rows,info,strict=True):
            req(int(t['calls'])<=1 and not any(int(t[k])for k in
                ('offered','returned','tried','edges','inline','derived','child_offers','joined')),
                'additional pricing intervention')
            req(int(t['seed_extra'])==int(t['kept'])<=min(160,2*int(z['n'])+4),
                'startup column budget')
            if params['HP_FAMILY26']=='plan':req(not int(t['kept']),'plan has extra family')
    return info


def screen_summary(home,plan,verify):
    data=f.rows(home/'trials.csv')
    scores=defaultdict(dict)
    for z in data:scores[int(z['pass_id']),z['block']][z['arm']]=z
    req(len(scores)==len(plan['states'])*plan['passes'],'incomplete pairs')
    def stats(groups):
        a=sum(float(v['A']['score']) for v in groups)
        req(a>0,'empty baseline')
        d={}
        for m in plan['arms']:
            r=[v[m]for v in groups]
            t=sum(float(v['score'])for v in r)
            d[m]=dict(rate=100*(1-t/a),score=t/plan['passes'],stages=len(r),
                      optimal=sum(v['status']=='Optimal'for v in r),
                      coverage=sum(int(v['calls'])>0 for v in r),
                      proofs_lost=sum(v['A']['status']=='Optimal'and v[m]['status']!='Optimal'for v in groups),
                      proofs_gained=sum(v['A']['status']!='Optimal'and v[m]['status']=='Optimal'for v in groups))
            for field in ('lp','root','light_s','heavy_s','exact_s','build','offer','copy','infer',
                          'seed_extra','net','root_it','exact','simplex','nodes','ng_changes','xl','addH','score'):
                d[m][field]=sum(float(v[field])for v in r)/plan['passes']
        return d
    summary={'all':stats(list(scores.values()))}
    for k in pr.MAIN:summary[k]=stats([g for g in scores.values()if g['A']['parent']==k])
    f.publish(home/'paired.json',f.encoded(summary),verify)
    for m,r in summary['all'].items():
        print('mean-sum',m,'score',round(r['score'],5),'saved',round(r['rate'],2),'lost',
              r['proofs_lost'],'gained',r['proofs_gained'],'seconds LP, HEUR, EXACT, construction, net',
              *(round(t,5)for t in [r['lp'],r['light_s']+r['heavy_s'],r['exact_s'],
                                    r['build']+r['offer'],r['infer']]),flush=True)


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
            import witness26
            witness26.replay(home,spec,a.verify)
        else:
            # Verify the extra family checks on the signed trial folders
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
    p.add_argument('--methods',nargs='+',choices=ARMS,default=['A','R','plan','ref','net'])
    p.add_argument('--rep',type=int,choices=range(12,17),default=16)
    p.add_argument('--count',type=int,default=2)
    p.add_argument('--pack',type=int,default=6)
    p.add_argument('--passes',type=int,choices=[1,2],default=2)
    p.add_argument('--model',default='project1')
    p.add_argument('--verify',action='store_true')
    run(p.parse_args())
