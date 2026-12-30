"""A preregistered three-position pilot plus an explicit optional full panel.
The shared DP18 verifier rechecks receipts, proof, route witnesses, inputs and solver hashes.
"""
from build19 import root,v2,here
import full18 as f
from pathlib import Path
from types import SimpleNamespace
import sys,os,json,random,argparse
from prepare19 import prepare
NAMES=('A','FA','G','FG','V','FQ','FL','FH','FU')
def configuration():
    from run19 import flags,p
    return dict(exe=str(p.exe),candidate='FU',rule='FH',arms={k:flags(k) for k in NAMES},
        artifacts=[str(z) for z in (
           here/'eval19.py',here/'run19.py',here/'parentlabels19.py',here/'build19.py',here/'shift19.inc',
           here/'prepare19.py',here/'gh19.json',here/'hold19.json',here/'ancestor19.txt.json',
           v2/'full18.py',v2/'pilot18.py',v2/'panels18.py',v2/'build18.py',v2/'restore18.py',
           v2/'routes18.inc',v2/'net18.inc',v2/'fit18.py',v2/'prepare18.py',v2/'reserve18.py',
           root/'build/hp19/digests.json',root/'packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py')])
def freeze(out,mode,source,unseen=False):
    if mode=='pilot':
        prepare(source)
        manifest=source/'pilot.csv'
    else:
        manifest=source
        f.require(mode=='external' and unseen,'A full run requires a declared unseen manifest')
    args=SimpleNamespace(project=root,manifest=manifest,replicate=None,declare_unseen=True,mode='external')
    # First run the external eligibility checks, including known DP18 pilot identities.
    cases,refs=f.panel(args)
    known=f.read(here/'hold19.json')
    if mode=='pilot':
        f.require(len(cases)==len(known)==6 and all(x['static_id']==known[x['parent']]['static']
            and x['sha']==known[x['parent']]['input_sha'] and x['layout_id']==known[x['parent']]['layout']
            for x in cases),'Only the six prespecified static and dynamic instances')
        f.require(len({x['parent'] for x in cases})==6,'Repeated pilot parent')
    else:
        f.require(not any(x['parent'] in known or any(z['static']==x['static_id'] or z['layout']==x['layout_id']
                  for z in known.values()) for x in cases),'Do not reuse the pilot in a full evaluation')
    f.require(not any(x['known_layout'] for x in cases),'Identical training layout')
    # Persist the configuration in a new directory before any optimization.
    out.mkdir(exist_ok=False,parents=True)
    cfg=out/'methods.json'
    f.publish(cfg,f.encoded(configuration()))
    spec,files=f.specification(cfg)
    files.update(refs)
    f.require(tuple(spec['arms'])==NAMES and spec['rule']=='FH' and spec['candidate']=='FU','Methods')
    plan=dict(**spec,mode=mode,declaration=True,cases=cases,seed=f.SEED,limit=f.LIMIT,passes=2,version=1,
              files={str(z):f.sha(z) for z in sorted(files)},runner=str(f.SOURCE),
              args=['--profile','aligned','--resource-mode','full','--stage-seconds',str(f.LIMIT)])
    random.Random(f.SEED).shuffle(cases)
    f.publish(out/'lock.json',f.encoded(plan))
    tag=f.digest(f.encoded(plan));f.publish(out/'lock.sha256',(tag+'\n').encode())
    print('Frozen',tag,mode,len(cases),'trajectories; no solver started.')
def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('action',choices=['freeze','check','run','validate'])
    ap.add_argument('--out',required=True,type=Path)
    ap.add_argument('--source',type=Path,help='pilot cache folder or separate external CSV manifest')
    ap.add_argument('--mode',choices=['pilot','external'],default='pilot')
    ap.add_argument('--declare-unseen',action='store_true')
    ap.add_argument('--max-jobs',type=int)
    z=ap.parse_args()
    out=z.out.resolve()
    if z.action=='freeze' and not (out/'lock.json').exists():
        f.require(z.source is not None,'Supply --source for a new lock')
        return freeze(out,z.mode,z.source.resolve(),z.declare_unseen)
    tag,plan=f.load_lock(out)
    f.require(plan['mode']==z.mode and tuple(plan['arms'])==NAMES and plan['candidate']=='FU'
              and plan['rule']=='FH' and str(here/'eval19.py') in plan['files'],'Wrong lock')
    if z.action in ('freeze','validate'):
        print('Validated',tag,z.mode,len(plan['cases']),'trajectories; no solver started.');return
    cli=[z.action,'--out',str(out)]
    if z.max_jobs is not None:
        f.require(z.action=='run' and z.max_jobs>0,'Job cap only with run')
        cli+=['--max-jobs',str(z.max_jobs)]
    return f.main(cli)
if __name__=='__main__':sys.exit(main())