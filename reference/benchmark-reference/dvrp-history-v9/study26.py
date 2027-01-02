"""Save reproducible reports for one training-only repair value experiment.

Run 'graph' with the numerical Python, 'fit' with the PyTorch environment
and 'audit' with numerical Python. No branch-and-price or test data here.
"""
from diagnostics26 import HERE,LAB,sha
import sys
import os
import argparse
import datetime
import json
import subprocess


def run(steps,dataset,model,target,epochs):
    tasks={
        'encoder':['exporter26.py','build'],
        'targets':['credit26.py','generate',dataset],
        'oracle':['bank26.py',dataset],
        'mechanism':['mechanism26.py','audit','--dataset',dataset],
        'graph':['exporter26.py','graph',dataset],
        'fit':['learn26.py','fit',model,'--dataset',dataset,'--target',target,'--epochs',str(epochs)],
        'audit':['learn26.py','audit',model],
    }
    if not all(key.isascii()and key.isalnum()for key in [dataset,model])or len(set(steps))!=len(steps):
        raise ValueError('unsafe study key')
    stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S.%fZ')
    p=LAB/'diagnostics'/stamp
    if p.resolve()!=p:raise ValueError('unexpected redirect')
    p.mkdir(parents=True,exist_ok=False)
    print(p,flush=True)
    def digest():
        files=[*(HERE/z for z in ('credit26.py','family26.py','exchange26.py','order26.py',
               'order_dp26.cpp','order_dp26.hpp','market26.hpp','exporter26.py','bank26.py',
               'learn26.py','study26.py','mechanism26.py','value/export26.cpp','value/CMakeLists.txt'))]
        return {q.relative_to(HERE).as_posix():sha(q) for q in files}
    flags={**os.environ,'OMP_NUM_THREADS':'1','MKL_NUM_THREADS':'1','OPENBLAS_NUM_THREADS':'1'}
    for key in steps:
        before=digest()
        args=tasks[key]
        file=p/(key+'.log')
        with file.open('xb')as out:
            trial=subprocess.run([sys.executable,'-B','-u','-X','utf8',str(HERE/args[0]),*args[1:]],
                                 cwd=HERE.parents[2],env=flags,stdout=out,stderr=subprocess.STDOUT)
        info=dict(args=args,source=before,unchanged=before==digest(),python=sys.version,
                  executable=sys.executable,exit=trial.returncode,digest=sha(file))
        (p/(key+'.json')).write_text(json.dumps(info,sort_keys=True,indent=2)+'\n','utf8')
        print(key,trial.returncode,info['digest'][:12],flush=True)
        lines=file.read_text('utf8',errors='replace').splitlines()
        if trial.returncode or not info['unchanged']:
            print('\n'.join(lines[-16:]))
            raise RuntimeError('failed or changed inputs in '+key)
        if key in ('oracle','audit'):
            i=next(i for i,r in enumerate(lines)if r.startswith('all '))
            j=next(i for i,r in enumerate(lines)if r.startswith('already '))
            print('\n'.join(lines[i:j]))
        elif key=='mechanism':print('\n'.join(r for r in lines if r.startswith('all ')))
        else:print('\n'.join(lines[-16:])[-840:])


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('actions',nargs='+',choices=['encoder','targets','oracle','mechanism','graph','fit','audit'])
    p.add_argument('--dataset',default='start')
    p.add_argument('--model',default='project1')
    p.add_argument('--target',choices=['projected','closed'],default='projected')
    p.add_argument('--epochs',type=int,default=120)
    a=p.parse_args()
    run(a.actions,a.dataset,a.model,a.target,a.epochs)
