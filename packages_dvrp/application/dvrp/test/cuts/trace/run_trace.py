"""Serial, paired single-stage replay. Do not interpret trace timing as a benchmark."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess
from datetime import datetime

ROOT=Path(__file__).resolve().parents[6]
CASES=(('rc103',2),('rc103',4),('rc103',8),('rc103',15),('rc202',1),('r102',3))
MODES=('lm','mixed_only')


def fields(line):
    return dict(x.split('=',1) for x in line.split() if '=' in x)


def read(path):
    with path.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))


def snapshot(path,stage):
    with path.open(encoding='utf8') as f:
        block=[]
        for line in f:
            if line.startswith('STAGE '):
                if block:
                    break
                if fields(line)['id']==str(stage):
                    block.append(line.rstrip())
            elif block:
                block.append(line.rstrip())
    if not block:
        raise ValueError(f'missing stage {stage} in {path}')
    def one(tag):
        row,=[fields(l) for l in block if l.startswith(tag+' ')]
        return row
    return [l for l in block if l.startswith(('STAGE ','START ','STAGE_CUTS '))],one('SOLVE'),one('METRICS')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(directory,history,explain_rc202=False,root_audit=None):
    directory=directory.resolve()
    marker=directory/'trace_kind.txt'
    kind = marker.read_text(encoding='ascii').strip() if marker.exists() else 'pricing'
    if kind not in ('pricing','root'):
        raise ValueError('replay and selection builds require compare_stages.py')
    if (kind=='root') != bool(root_audit):
        raise ValueError('use --root-audit with a matching --root-audit build')
    if root_audit:
        case,stage=root_audit.split(':')
        if not case.isalnum() or int(stage)<=0 or explain_rc202:
            raise ValueError('provide one dynamic case:stage without --explain-rc202')
        cases=((case.lower(),int(stage)),)
    else:
        cases=(('rc202',1),) if explain_rc202 else CASES
    exe=directory/('b/Release/dvrp_solve.exe' if os.name=='nt' else 'b/dvrp_solve')
    plan=json.loads((history/'plan.json').read_bytes())
    out=directory/('run-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
    out.mkdir()
    print(out,flush=True)
    metadata={'solver':digest(exe),'history':str(history),'history_plan':digest(history/'plan.json'),'runs':[]}
    for case,stage in cases:
        stem=case+'_r01'
        instance=ROOT/'packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1'/(stem+'.txt')
        if digest(instance)!=plan['inputs'][instance.name]:
            raise ValueError('instance digest mismatch')
        ordinary=history/(stem+'-lm.log')
        for mode in (('mixed_only',) if root_audit else MODES):
            tag=f'{case}-{stage}-{mode}'
            sub=out/tag
            sub.mkdir()
            cmd=[str(exe),str(instance),'--profile','aligned','--resource-mode','full','--lm-scope','per-start',
                 '--cuts','lm','--mixed-r1c','only' if mode=='mixed_only' else 'off',
                 '--stage-seconds','600','--initial-cuts','lm']
            if mode=='mixed_only':
                cmd+=['--mixed-selection','compact','--mixed-updates','24']
            env=dict(os.environ,DVRP_TRACE_HISTORY=str(ordinary),DVRP_TRACE_STAGE=str(stage))
            env.pop('DVRP_TRACE_VETO',None)
            if root_audit:
                env['DVRP_TRACE_ROOT']=str(sub/'root.txt')
            if explain_rc202:
                env['DVRP_TRACE_VETO']=str(sub/'veto.csv')
            for key in ('calls','memory','residue'):
                env['DVRP_TRACE_'+key.upper()]=str(sub/(key+'.csv'))
            print('solving',tag,flush=True)
            with (sub/'solve.log').open('wb') as log,(sub/'errors.log').open('wb') as err:
                code=subprocess.run(cmd,stdout=log,stderr=err,env=env,timeout=600,
                    creationflags=(subprocess.BELOW_NORMAL_PRIORITY_CLASS if os.name=='nt' else 0)).returncode
            if code:
                raise RuntimeError((sub/'errors.log').read_text(errors='replace')[-500:]+f' return code {code}')
            state,solve,metrics=snapshot(sub/'solve.log',stage)
            ref,prior,previous=snapshot(history/(stem+'-'+mode+'.log'),stage)
            if state!=ref or solve['status']!='Optimal' or solve['executed']!='true' or abs(float(solve['ub'])-float(prior['ub']))>1e-6:
                raise ValueError(tag+' state, strategy or objective mismatch')
            counts=('nodes','cg_iterations','labels','dominance_checks','cut_rounds','cut_lm','light_calls',
                    'heavy_calls','exact_calls','join_checks','cut_round_rollbacks')
            drift={k:[previous[k],metrics[k]] for k in counts if previous[k]!=metrics[k]}
            entry=dict(tag=tag,cmd=cmd,history_sha256=digest(ordinary),drift=drift)
            if root_audit:
                entry.update(domain=digest(sub/'root.txt.domain'),
                             customer=digest(exe.with_name('dvrp_audit_customer'+exe.suffix)),
                             pricer=digest(exe.with_name('dvrp_audit_price'+exe.suffix)))
                entry.update(instance=digest(instance),root=digest(sub/'root.txt'),log=digest(sub/'solve.log'),
                             reference=digest(history/(stem+'-'+mode+'.log')))
            metadata['runs'].append(entry)
            (out/'manifest.json').write_text(json.dumps(metadata,indent=2),encoding='utf8')
            if root_audit and drift:
                raise ValueError(f'{tag}: different work counters: {drift}')
            print('verified',tag,solve['ub'],metrics['labels'],'drift',drift,flush=True)
    return out


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--history',type=Path,required=True)
    cli.add_argument('--explain-rc202',action='store_true',help='Only replay RC202/1, with per-row dominance tests')
    cli.add_argument('--root-audit',metavar='CASE:STAGE',help='One pure-mixed dynamic stage, e.g. rc103:2')
    opts=cli.parse_args()
    run(opts.directory,opts.history.resolve(),opts.explain_rc202,opts.root_audit)
