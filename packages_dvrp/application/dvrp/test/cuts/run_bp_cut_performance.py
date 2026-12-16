"""C3 serial BP experiment. Test-only switches, generated inputs/logs under build/.

Independent integer route audit; no known UB. Default 30s screen includes all six
Solomon classes and difficult R201/100, RC101/45. Use --seconds 300 --repeats 3
for the predeclared follow-up cases c201:50,rc201:50 (including regressions).
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import time
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'branching'))
from run_arc_performance import fixture, fields, Memory, check_witness


def run(command, out, key, wall_limit):
    begin, peak, reason = time.perf_counter(), 0, None
    with (out/(key+'.log')).open('w') as stdout, (out/(key+'.err')).open('w') as stderr:
        p = subprocess.Popen(command, stdout=stdout, stderr=stderr, cwd=out,
                             creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        (out/'active.json').write_text(json.dumps(dict(pid=p.pid, command=command, key=key)))
        try:
            while p.poll() is None:
                if os.name == 'nt':
                    m = Memory(); m.cb = ctypes.sizeof(m)
                    if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(p._handle), ctypes.byref(m), m.cb):
                        peak = max(peak, m.PeakWorkingSetSize)
                if time.perf_counter()-begin >= wall_limit:
                    reason = 'ExternalTimeLimit'; p.kill(); break
                time.sleep(.01)
            p.wait()
        finally:
            if p.poll() is None:
                p.kill(); p.wait()
    log = (out/(key+'.log')).read_text(errors='replace')
    match = re.search(r'^SOLVE .*$', log, re.M); f = fields(match[0]) if match else {}
    r = dict(status=reason or f.get('status', 'ProcessFailure'), exit=p.returncode,
             wallSeconds=time.perf_counter()-begin, peakMiB=peak/1048576, log=key+'.log')
    for k,v in f.items():
        if k not in ('status','message'): r[k] = None if v == 'null' else float(v)
    r['message'] = f.get('message')
    return r, log


def external(out):
    path=out/'external20.txt'
    text=['external20','VEHICLE','NUMBER CAPACITY','25 1','CUSTOMER',
          'CUST NO. XCOORD YCOORD DEMAND READY TIME DUE DATE SERVICE TIME DISCLOSURE_TIME','0 0 0 0 0 100 0 0']
    customers={100+2*i:[1,0,1,0,90,0] for i in range(20)}
    text += [f'{i} 1 0 1 0 90 0 0' for i in customers]
    starts={0:[0,0,0,1],**{200+k:[0,0,10,0] for k in range(6)}}
    text += [f'START {200+k} {900+k} 0 0 10 0' for k in range(6)]
    path.write_text('\n'.join(text)+'\n')
    return path, dict(customers=customers,starts=starts,depot=[0,0,100])


def validate_group(group):
    """Even when NO run finishes, a lower bound cannot exceed another verified incumbent."""
    values=[r['ub'] for r in group if r['status']=='Optimal']
    if values:assert max(values)-min(values)<1e-5, ('optima disagree',group[0]['case'])
    feasible=[r['ub'] for r in group if r.get('validated')]
    if feasible:
        best=min(feasible)
        for r in group:
            assert r.get('lb') is None or r['lb']<=best+1e-5, ('bound above verified witness',r)
        if values:assert best>=values[0]-1e-5, ('witness below optimum',group[0]['case'])


def main():
    p=argparse.ArgumentParser();p.add_argument('--output',required=True)
    p.add_argument('--exe',default='build/cuts-c2-20261118/full/Release/dvrp_refactor_test.exe')
    p.add_argument('--frozen',default='build/cuts-c3-20261118/frozen/Release/dvrp_refactor_test.exe')
    p.add_argument('--frozen-commit',default='757c535',help='Record the actual frozen source used by this run')
    p.add_argument('--cases',default='c101:100,c201:50,r101:100,r201:100,rc101:45,rc201:50,external20')
    p.add_argument('--seconds',type=float,default=30);p.add_argument('--repeats',type=int,default=1)
    p.add_argument('--profiles',default='off:root,rcc:root,lm:root,both:root,rcc:tree,lm:tree,both:tree')
    p.add_argument('--dynamic',action='store_true',help='Real disclosure prefix with independent physical replay inside the test executable')
    p.add_argument('--dynamic-n',type=int,default=20)
    args=p.parse_args();root=Path.cwd().resolve();out=(root/args.output).resolve()
    assert out.is_relative_to(root/'build') and not out.exists()
    assert 1 < args.seconds <= 300 and args.repeats > 0
    out.mkdir(parents=True);exe=(root/args.exe).resolve();frozen=(root/args.frozen).resolve()
    digest=lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
    before={str(f.relative_to(root)):digest(f) for d in ('packages','reference/dvrp','reference/instance','packages_dvrp/application/dvrp/instance') for f in (root/d).rglob('*') if f.is_file()}
    inputs={} if args.dynamic else {c:(external(out) if c=='external20' else fixture(root,c,out)) for c in args.cases.split(',')}
    profiles=[tuple(x.split(':')) for x in args.profiles.split(',')]
    (out/'metadata.json').write_text(json.dumps(dict(arguments=vars(args),binaryHash=digest(exe),frozenHash=digest(frozen),
        frozenCommit=args.frozen_commit,threads=1,heuristics=True,ng=8,knownUpperBound=False,hardWall=args.seconds,
        internalSeconds=args.seconds-1,inputs={k:digest(v[0]) for k,v in inputs.items()}),indent=2))
    rows=[]
    try:
        if args.dynamic:
            inp=root/'packages_dvrp/application/dvrp/instance/legacy_java/c101_D_25_E_25.txt'
            (out/'dynamic-input.json').write_text(json.dumps(dict(input=str(inp),sha256=digest(inp),n=args.dynamic_n)))
            for repeat in range(1,args.repeats+1):
                for backend in ('plain','bucket'):
                    for mode,scope in profiles:
                        key=f'dynamic-{args.dynamic_n}-{backend}-{mode}-{scope}-{repeat}';trace=out/(key+'.trace')
                        command=[str(exe),'performance-dynamic',str(inp),str(args.dynamic_n),str(args.seconds-1),backend,mode,scope,str(trace)]
                        r,_=run(command,out,key,args.seconds);log=trace.read_text(errors='replace')
                        match=re.search(r'^AUDIT .*$',log,re.M);audit=fields(match[0]) if match else {}
                        if audit:r.update(audit)
                        r.update(backend=backend,mode=mode,scope=scope,repeat=repeat,trace=trace.name)
                        r['cutRounds']=sum(float(fields(line).get('cut_rounds',0)) for line in log.splitlines() if line.startswith('SOLVE '))
                        r['cutCount']=sum(float(fields(line).get('cut_rcc',0))+float(fields(line).get('cut_lm',0)) for line in log.splitlines() if line.startswith('SOLVE '))
                        rows.append(r)
                        with (out/'results.jsonl').open('a') as f:f.write(json.dumps(r)+'\n')
                        print(key,r['status'],r.get('seconds'),r.get('actual'),r['cutCount'],flush=True)
                        assert r['status'] in ('Completed','StoppedTimeLimit','ExternalTimeLimit'),r
                        if r['status']=='Completed':assert r['exit']==0 and r['verified']=='1',r
            return
        for case,(inp,stage) in inputs.items():
            configs=[(b,m,s) for b in ('plain','bucket') for m,s in profiles]+[(b,'frozen','root') for b in ('plain','bucket')]
            for repeat in range(1,args.repeats+1):
                for backend,mode,scope in (configs if repeat%2 else configs[::-1]):
                    key=f'{case.replace(":","-")}-{backend}-{mode}-{scope}-{repeat}'
                    if mode=='frozen':command=[str(frozen),'performance-ng',str(inp),str(args.seconds-1),'arc',backend,'ng']
                    else:command=[str(exe),'performance-cuts',str(inp),str(args.seconds-1),'arc',backend,mode,scope]
                    r,log=run(command,out,key,args.seconds);r.update(case=case,backend=backend,mode=mode,scope=scope,repeat=repeat)
                    r['validated']=check_witness(log,stage,r.get('ub'));rows.append(r)
                    with (out/'results.jsonl').open('a') as f:f.write(json.dumps(r)+'\n')
                    print(key,r['status'],round(r.get('seconds',r['wallSeconds']),3),r.get('ub'),'nodes',r.get('nodes_solved'),'cuts',r.get('cut_rcc'),r.get('cut_lm'),flush=True)
                    assert r['status'] not in ('Error','ProcessFailure','NumericalUnresolved','Infeasible'), (key,r)
                    if r['status']=='Optimal':assert r['validated'] and r['exit']==0
            validate_group([r for r in rows if r['case']==case])
        summary=[]
        for case in inputs:
            for backend,mode,scope in configs:
                g=[r for r in rows if (r['case'],r['backend'],r['mode'],r['scope'])==(case,backend,mode,scope)]
                summary.append(dict(case=case,backend=backend,mode=mode,scope=scope,statuses=[r['status'] for r in g],
                    secondsMedian=statistics.median(r.get('seconds',r['wallSeconds']) for r in g),
                    nodes=[r.get('nodes_solved') for r in g],rootLp=[r.get('root_lp') for r in g]))
        (out/'summary.json').write_text(json.dumps(summary,indent=2))
    finally:
        changed=[p for p,h in before.items() if not (root/p).is_file() or digest(root/p)!=h]
        (out/'integrity.json').write_text(json.dumps(dict(files=len(before),changed=changed)))
        assert not changed, changed


if __name__=='__main__':main()
