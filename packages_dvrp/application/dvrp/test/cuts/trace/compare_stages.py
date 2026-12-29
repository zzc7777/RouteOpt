"""Re-solve selected dynamic stages with external starts on identical state.
Use a --replay-only or --record-selection build. Only the latter records selected rows.
History is consumed up to the target STAGE only. Objectives are checked after solving.
"""
import argparse
import csv
from datetime import datetime
import json
import math
import os
from pathlib import Path
import re
import subprocess
import time

from run_trace import ROOT, digest, fields, snapshot


def stage_key(case):
    if not re.fullmatch('[a-zA-Z]+[0-9]+:[1-9][0-9]*',case):
        raise argparse.ArgumentTypeError('use a case and a positive stage, e.g. rc103:2')
    case,stage = case.lower().split(':')
    return case,int(stage)


def work(path,stage):
    state,solve,metrics = snapshot(path,stage)
    with path.open(encoding='utf8') as f:
        data = [fields(l) for l in f if l.startswith('ROOT_CUT ') and fields(l)['stage']==str(stage)]
    positive = [d for d in data if int(d['updates'])>0]
    result = {k:int(metrics[k]) for k in ('nodes','cg_iterations','labels','dominance_checks',
               'light_calls','heavy_calls','exact_calls','cut_rounds','cut_lm','cut_round_rollbacks')}
    result['calls'] = sum(result[k] for k in ('light_calls','heavy_calls','exact_calls'))
    result['root_batches'] = len(positive)
    result['root_updates'] = sum(int(v['updates']) for v in positive)
    result['root_memory_calls'] = sum(int(v['memory_calls']) for v in data)
    # Legacy counters are read only for cross-checking archived runs.
    for key in ('mixed_31_bases','mixed_31_violated','mixed_31_selected','mixed_31_covered','mixed_evaluations','mixed_selected'):
        result[key] = int(metrics.get(key,0))
    return state,solve,result


def verify_options(config,state,arm,updates):
    """Reject the wrong build or command even when the objective happens to agree."""
    expected = dict(profile='"aligned"',initial_cuts='lm',search_cutoff='NA',resource_mode='full',
                    lm_scope='per-start',options_id=fields(state[-1])['options_id'])
    if arm!='lm':
        expected.update(mixed_r1c='true',mixed_only='true',mixed_selection='compact',mixed_updates=str(updates))
    if any(config.get(k)!=v for k,v in expected.items()) or \
            config.get('mixed_search','beam')!=('triples' if arm=='triples' else 'beam') or \
            (arm=='lm' and config.get('mixed_r1c','false')!='false'):
        raise ValueError('unexpected solver options for '+arm)


def solve(directory,history,cases,arms,updates,limit):
    if not arms or any(arm not in ('lm','beam') for arm in arms):
        raise ValueError('only lm and beam are available for new replays')
    directory = directory.resolve()
    history = history.resolve()
    kind = (directory/'trace_kind.txt').read_text(encoding='ascii')
    if kind not in ('replay','selection'):
        raise ValueError('build using build_trace.py --replay-only or --record-selection')
    exe = directory/('b/Release/dvrp_solve.exe' if os.name=='nt' else 'b/dvrp_solve')
    plan = json.loads((history/'plan.json').read_bytes())
    if plan['smoke'] or plan['design']!='only':
        raise ValueError('expected completed comparison data in the pure-mixed setup')
    out = directory/('paired-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
    out.mkdir()
    print(out,flush=True)
    meta = dict(solver=digest(exe),history=str(history),history_plan=digest(history/'plan.json'),
                source_hashes=digest(directory/'source_hashes.json'),runs=[])
    cases = list(dict.fromkeys(cases))
    arms = list(dict.fromkeys(arms))
    with (out/'summary.csv').open('w',encoding='utf8',newline='') as f:
        writer = None
        for case,stage in cases:
            stem = case+'_r01'
            instance = ROOT/'packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1'/(stem+'.txt')
            if digest(instance)!=plan['inputs'][instance.name]:
                raise ValueError('input hash mismatch')
            ordinary = history/(stem+'-lm.log')
            expected,_,_ = snapshot(ordinary,stage)
            if not any(l.startswith('START ') and fields(l).get('kind')=='external' for l in expected):
                raise ValueError('stage has no external vehicle: '+case+':'+str(stage))
            for arm in arms:
                tag = f'{case}-{stage}-{arm}'
                sub = out/tag
                sub.mkdir()
                cmd = [str(exe),str(instance),'--profile','aligned','--resource-mode','full',
                       '--lm-scope','per-start','--cuts','lm','--mixed-r1c','off' if arm=='lm' else 'only',
                       '--stage-seconds',str(limit),'--initial-cuts','lm']
                if arm!='lm':
                    cmd+=['--mixed-selection','compact','--mixed-updates',str(updates)]
                env = dict(os.environ,DVRP_TRACE_HISTORY=str(ordinary),DVRP_TRACE_STAGE=str(stage))
                if kind=='selection':
                    env['DVRP_TRACE_SELECTED'] = str(sub/'selected.txt')
                for key in ('calls','memory','residue'):
                    env['DVRP_TRACE_'+key.upper()] = str(sub/(key+'.csv'))
                began = time.monotonic()
                with (sub/'solve.log').open('wb') as log,(sub/'errors.log').open('wb') as err:
                    try:
                        code = subprocess.run(cmd,env=env,stdout=log,stderr=err,timeout=limit+10,
                            creationflags=(subprocess.BELOW_NORMAL_PRIORITY_CLASS if os.name=='nt' else 0)).returncode
                    except subprocess.TimeoutExpired:
                        code = -1
                record = dict(tag=tag,cmd=cmd,code=code,elapsed=time.monotonic()-began,
                              instance=digest(instance),log=digest(sub/'solve.log'),history=digest(ordinary))
                if (sub/'selected.txt').exists():
                    record.update(selection=digest(sub/'selected.txt'))
                meta['runs'].append(record)
                (out/'manifest.json').write_text(json.dumps(meta,indent=2),encoding='utf8')
                if code:
                    raise RuntimeError(f'{tag} stopped: {code} '+(sub/'errors.log').read_text(errors='replace')[-500:])
                state,solve,stats = work(sub/'solve.log',stage)
                if expected[:-1]!=state[:-1] or fields(state[-1])['policy']!=('lm' if arm=='lm' else 'mixed_only'):
                    raise ValueError('stage or policy mismatch: '+tag)
                with (sub/'solve.log').open(encoding='utf8') as log:
                    config, = (fields(line) for line in log if line.startswith('CONFIG '))
                verify_options(config,state,arm,updates)
                reference = history/(stem+('-lm.log' if arm=='lm' else '-mixed_only.log'))
                old,prior,previous = work(reference,stage)
                if old[:-1]!=state[:-1] or solve['status']!='Optimal' or prior['status']!='Optimal' or \
                        solve['executed']!='true' or not math.isclose(float(solve['ub']),float(prior['ub']),abs_tol=1.e-6,rel_tol=0.):
                    raise ValueError('different stage state or objective: '+tag)
                if arm=='lm' or (arm=='beam' and updates==24):
                    if state!=old or stats!=previous:
                        raise ValueError('baseline drift: '+tag+' '+str({k:(previous[k],v) for k,v in stats.items()
                                                                      if v!=previous[k]}))
                row = dict(case=case,stage=stage,arm=arm,upper=solve['ub'],**stats)
                if writer is None:
                    writer = csv.DictWriter(f,fieldnames=row)
                    writer.writeheader()
                writer.writerow(row)
                f.flush()
                print(tag,'ub',solve['ub'],'nodes',stats['nodes'],'CG',stats['cg_iterations'],
                      'labels',stats['labels'],'root',stats['root_batches'],'mixed_selected',stats['mixed_selected'],
                      'delta vs historical',stats['labels']-previous['labels'],flush=True)


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--history',type=Path,required=True)
    cli.add_argument('--cases',type=stage_key,required=True,nargs='+')
    cli.add_argument('--arms',choices=('lm','beam'),nargs='+',default=['lm','beam'])
    cli.add_argument('--updates',type=int,default=24)
    cli.add_argument('--stage-seconds',type=int,default=600)
    opts = cli.parse_args()
    if opts.updates<1 or opts.stage_seconds<1:
        cli.error('positive quota and limit required')
    solve(opts.directory,opts.history,opts.cases,opts.arms,opts.updates,opts.stage_seconds)
