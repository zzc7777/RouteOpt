"""Larger mixed-SRC diagnostic: production root CG -> FROZEN pool comparisons.

Not mixed-cut pricing, not a BP speed benchmark. Post-cut pool objectives are
NOT lower bounds for the full problem. Python 3.10+, numpy, scipy; CMake/CPLEX.
"""
from __future__ import annotations
import argparse
from collections import Counter
import ctypes
from datetime import datetime
import hashlib
from itertools import combinations
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import time
import warnings

sys.dont_write_bytecode = True
os.environ["OMP_NUM_THREADS"] = "1"
os.environ["OPENBLAS_NUM_THREADS"] = "1"
import numpy as np
import scipy
from scipy.optimize import linprog, milp, Bounds, LinearConstraint
from scipy.sparse import csc_matrix, vstack
from run_strength import distance10, audit_solution, ROOT

HERE = Path(__file__).resolve().parent
TOL = 1e-6
PROFILES = ("none", "customer3", "mixed21", "both")


def dump(path, value):
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False), encoding="utf-8")
    temp.replace(path)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_hashes():
    # Include untracked/new source files too, but no generated/ignored build files.
    names=subprocess.check_output(['git','-c',f'safe.directory={ROOT.as_posix()}',
        'ls-files','-z','--cached','--others','--exclude-standard','packages_dvrp'],cwd=ROOT).decode('utf-8').split('\0')
    files = [ROOT/name for name in set(names) if name and (ROOT/name).is_file()
             and (Path(name).suffix in (".cpp", ".hpp", ".cmake", ".py") or Path(name).name == "CMakeLists.txt")]
    return {p.relative_to(ROOT).as_posix(): digest(p) for p in sorted(files)}


def validate_stage(s):
    cs, starts = s["customers"], s["starts"]
    if not 0 <= len(cs) <= 100 or not 1 <= len(starts) <= 31:
        raise ValueError("experiment limit: 100 customers / 30 external starts")
    if len({c[0] for c in cs}) != len(cs) or len({t[0] for t in starts}) != len(starts):
        raise ValueError("duplicate customer ID or start key")
    if starts[0][0] != 0 or any(t[0] <= 0 for t in starts[1:]):
        raise ValueError("origin first with key 0; external keys positive")
    for row in [s["depot"], *cs, *starts]:
        if not all(math.isfinite(x) for x in row):
            raise ValueError("non-finite stage")
    if len(s["depot"]) != 3 or any(len(c) != 7 for c in cs) or any(len(t) != 5 for t in starts):
        raise ValueError("bad stage field count")
    if any(c[0] <= 0 or int(c[0]) != c[0] or c[3] < 0 or c[4] > c[5] or c[6] < 0 for c in cs):
        raise ValueError("invalid customer resources")
    if any(int(t[0]) != t[0] or t[3] < s["tau"] or t[4] < 0 for t in starts):
        raise ValueError("invalid start resources")


def controlled_stage(source, n, k):
    """Solomon resources, CONTROLLED disclosure/dispatch; not the original trajectory.

    k committed vehicles left O at zero; all other selected customers disclose at
    tau before any committed service finishes. External start = completion point.
    """
    rows, cap = [], None
    for line in source.read_text(encoding="utf-8-sig").splitlines():
        a = line.split()
        if len(a) == 2 and a[0].isdigit() and not rows:
            cap = float(a[1])
        if len(a) in (7, 8) and a[0].isdigit():
            rows.append(list(map(float, a[:7])))
    if cap is None or not rows or rows[0][0] != 0 or n+k > len(rows)-1:
        raise ValueError(f"insufficient/invalid source {source}: need {n+k} customers")
    depot = [rows[0][1], rows[0][2], rows[0][5]]
    customers = [[int(c[0]), *c[1:]] for c in rows[1:]]
    eligible = []
    for c in customers:
        arrival = distance10(depot, c[1:3])/10
        finish = max(arrival, c[4]) + c[6]
        if arrival > 0 and max(arrival, c[4]) <= c[5] and c[3] <= cap and finish+arrival <= depot[2]+TOL:
            eligible.append(c)
    if k > len(eligible):
        raise ValueError("not enough feasible committed tasks")
    # Early committed tasks leave useful continuations; late-ready tasks would
    # often leave every external vehicle able only to return, a weak cut test.
    eligible.sort(key=lambda c:(max(distance10(depot,c[1:3])/10,c[4])+c[6],c[0]))
    chosen = eligible[:k]
    finish = [max(distance10(depot, c[1:3])/10, c[4])+c[6] for c in chosen]
    tau = min([1.] + [f/2 for f in finish])
    remaining = [c for c in customers if c[0] not in {x[0] for x in chosen}]
    # Spread selection avoids only testing one geographic/ID cluster.
    selected = [remaining[i*(len(remaining)-1)//max(1, n-1)] for i in range(n)]
    s = dict(tau=tau, fixed=0, depot=depot, customers=selected,
             starts=[[0, *depot[:2], tau, cap]] +
                    [[1001+i, *c[1:3], f, cap-c[3]] for i, (c, f) in enumerate(zip(chosen, finish))],
             provenance="controlled Solomon-resource stage; modified disclosure and prescribed prior dispatch; NOT original DVRP trajectory",
             committed=chosen, source=source.relative_to(ROOT).as_posix())
    # Fixed residual travel is not part of compared route objectives.
    s["fixed"] = sum(max(0, distance10(depot, c[1:3])/10-tau) for c in chosen)
    validate_stage(s)
    return s


def stage_text(s):
    validate_stage(s)
    lines = [f"{len(s['customers'])} {len(s['starts'])-1} {s['tau']} {s.get('fixed', 0)}",
             " ".join(map(str, s["depot"]))]
    anchors=[0]+([c[0] for c in s['committed']] if 'committed' in s else
                 [max([c[0] for c in s['customers']]+[0])+i+1 for i in range(len(s['starts'])-1)])
    lines += [" ".join(map(str, [t[0], anchor, *t[1:]])) for t,anchor in zip(s["starts"],anchors)]
    lines += [" ".join(map(str, c)) for c in s["customers"]]
    return "\n".join(lines)+"\n"


def pool_matrix(stage, columns):
    """Audit every route independently; ng visits count, they are NOT binarized."""
    cs = {c[0]: c for c in stage["customers"]}
    starts = {t[0]: t for t in stage["starts"]}
    ids = list(cs); keys = list(starts)[1:]
    counts = np.zeros((len(ids), len(columns)), dtype=np.int32)
    external = np.zeros((len(keys), len(columns)), dtype=np.int32)
    idrow = {v:i for i,v in enumerate(ids)}; keyrow = {v:i for i,v in enumerate(keys)}
    for j, r in enumerate(columns):
        if r["start"] not in starts or (r["start"] == 0 and not r["seq"]):
            raise ValueError("bad route start/empty origin")
        _, x, y, t, cap = starts[r["start"]]; load=0; cost=0
        for ident in r["seq"]:
            c=cs[ident]; arc=distance10((x,y), c[1:3]);cost+=arc
            t=max(t+arc/10,c[4]);load+=c[3]
            if t>c[5]+TOL or load>cap+TOL:raise ValueError("route resources invalid")
            t+=c[6]; x,y=c[1:3]; counts[idrow[ident],j]+=1
        back=distance10((x,y),stage["depot"]);cost+=back
        if t+back/10>stage["depot"][2]+TOL or abs(cost/10-r["cost"])>TOL:
            raise ValueError("route return/cost invalid")
        if r["start"]:external[keyrow[r["start"]],j]=1
    return counts, external, csc_matrix(np.vstack([counts, external]))


def coefficient(cut, counts, external):
    family, inds, k = cut
    row = counts[list(inds)].sum(axis=0)
    if family=="mixed21":row=row+external[k]
    return row//2


def scan(profile, counts, ext, x, used, limit, deadline):
    """Complete family scan unless explicit time interruption; retain top violations."""
    import heapq
    support=np.flatnonzero(x>0)  # Strictly positive, not a heuristic support threshold.
    a=counts[:,support]; e=ext[:,support]; weight=x[support]
    best=[]; total=0; maximum=0.; checked=0
    def candidates():
        if profile in ("customer3","both"):
            for inds in combinations(range(len(a)),3):yield ("customer3",inds,-1)
        if profile in ("mixed21","both"):
            for inds in combinations(range(len(a)),2):
                for k in range(len(e)):yield ("mixed21",inds,k)
    for cut in candidates():
        checked+=1
        if checked%128==0 and time.perf_counter()>deadline:raise TimeoutError("separation time limit")
        violation=float(coefficient(cut,a,e)@weight)-1
        maximum=max(maximum,violation)
        if violation>TOL:
            total+=1
            if cut not in used:
                item=(violation,cut)
                if len(best)<limit:heapq.heappush(best,item)
                elif item>best[0]:heapq.heapreplace(best,item)
    return [c for _,c in sorted(best,reverse=True)],dict(violated=total,maxViolation=maximum,checked=checked)


def solve_lp(cost,A,rows,seconds):
    if seconds<=0:raise TimeoutError("LP budget exhausted")
    B=csc_matrix(np.asarray(rows).reshape(len(rows),len(cost)))
    with warnings.catch_warnings():
        warnings.filterwarnings("ignore",message=".*[Uu]nrecognized options.*")
        r=linprog(cost,A_eq=A,b_eq=np.ones(A.shape[0]),
                  A_ub=B if len(rows) else None,b_ub=np.ones(len(rows)) if len(rows) else None,
                  bounds=(0,None),method="highs-ds",options={"time_limit":seconds,"threads":1})
    if r.status==1:raise TimeoutError("LP time limit")
    if r.status==2:return None
    if r.status!=0:raise RuntimeError(r.message)
    if not np.all(np.isfinite(r.x)) or min(r.x,default=0)<-TOL:raise ValueError("invalid lambda")
    x=np.maximum(r.x,0)
    if np.max(np.abs(A@x-1),initial=0)>TOL or np.max(B@x-1,initial=0)>TOL:
        raise ValueError("LP residual check failed")
    if abs(cost@x-r.fun)>TOL:raise ValueError("LP objective check failed")
    return r.fun,x


def compare(stage,snapshot,folder,seconds=30,maxcuts=128):
    """Frozen-pool reoptimization, never a full-problem bound after adding cuts."""
    cols=snapshot["columns"];counts,ext,A=pool_matrix(stage,cols)
    cost=np.array([r["cost"] for r in cols]); raw=np.array([r["lambda"] for r in cols])
    if min(raw,default=0)<-TOL or np.max(np.abs(A@raw-1),initial=0)>TOL:
        raise ValueError("exported lambda/row mapping invalid")
    if abs(cost@raw-snapshot["objective"])>TOL:raise ValueError("snapshot objective mismatch")
    base=solve_lp(cost,A,[],seconds)
    if base is None or abs(base[0]-snapshot["objective"])>TOL:
        raise ValueError("independent baseline LP differs from CPLEX snapshot")
    profiles={"none":dict(status="PoolOptimal",poolObjective=float(base[0]),addedCuts=0,closed=True)}
    definitions={}; witnesses={}
    for profile in PROFILES[1:]:
        begin=time.perf_counter();deadline=begin+seconds;rows=[];used=set();selected=[]
        info=dict(status="Incomplete",poolObjective=None,closed=False)
        try:
            # Measure violation on the SAME original snapshot, regardless of LP degeneracy.
            _,info["initialViolation"]=scan(profile,counts,ext,np.maximum(raw,0),set(),1,deadline)
            value,x=base
            while True:
                batch,stats=scan(profile,counts,ext,x,used,16,deadline)
                info.update(poolObjective=float(value),lastViolation=stats)
                if not batch:
                    info.update(status="PoolOptimal",closed=True);break
                if len(rows)>=maxcuts:
                    info["status"]="CutLimit";break
                for cut in batch[:maxcuts-len(rows)]:
                    fast=coefficient(cut,counts,ext)
                    # Independent formula from sequences/start key before adding each cut.
                    ids=[stage['customers'][i][0] for i in cut[1]]
                    key=stage['starts'][cut[2]+1][0] if cut[0]=='mixed21' else None
                    slow=np.array([(sum(Counter(r['seq'])[i] for i in ids)+int(key is not None and r['start']==key))//2 for r in cols])
                    if not np.array_equal(fast,slow):raise ValueError("cut coefficient mismatch")
                    rows.append(fast);used.add(cut);selected.append(dict(family=cut[0],customers=ids,externalKey=key))
                result=solve_lp(cost,A,rows,deadline-time.perf_counter())
                if result is None:
                    info.update(status="PoolInfeasible",poolObjective=None);break
                value,x=result
                if value+TOL<base[0]:raise ValueError("cut worsened minimized LP bound")
            if info['poolObjective'] is not None:
                witnesses[profile]=[dict(column=i,value=float(v)) for i,v in enumerate(x) if v>0]
        except TimeoutError as e:
            info.update(status="TimeLimit",reason=str(e))
        info.update(addedCuts=len(rows),seconds=time.perf_counter()-begin,
                    fullProblemLowerBound=None)  # Deliberate, even when baseline root is closed.
        profiles[profile]=info;definitions[profile]=selected
    dump(folder/'cuts.json',definitions);dump(folder/'pool-solutions.json',witnesses)
    # Do not interpret interrupted profiles or restricted infeasibility as no benefit.
    complete=all(p['status']=='PoolOptimal' for p in profiles.values())
    gain=None
    if complete:
        v={k:p['poolObjective'] for k,p in profiles.items()}
        if v['both']+TOL<max(v['customer3'],v['mixed21']):raise ValueError("nonmonotone full-family comparison")
        gain=v['both']-v['customer3']
    return dict(profiles=profiles,allProfilesClosed=complete,mixedBeyondCustomerPool=gain,
                columns=len(cols),positiveColumns=int(np.count_nonzero(raw>1e-8)),
                repeatedColumns=sum(len(set(r['seq']))!=len(r['seq']) for r in cols),
                baselineFractional=any(abs(v-round(v))>TOL for v in raw),
                interpretation="FIXED POOL ONLY; no mixed-cut pricing, no post-cut global LB, no BP speed claim",
                audit=True)


def integer_check(stage,snapshot,folder,seconds):
    """An optional feasible integer witness, NOT a global optimality claim."""
    cols=snapshot['columns'];counts,ext,A=pool_matrix(stage,cols)
    with warnings.catch_warnings():
        warnings.filterwarnings('ignore',message='.*[Uu]nrecognized options.*')
        r=milp(np.array([c['cost'] for c in cols]),integrality=np.ones(len(cols)),bounds=Bounds(0,1),
               constraints=LinearConstraint(A,np.ones(A.shape[0]),np.ones(A.shape[0])),
               options={'time_limit':seconds,'mip_rel_gap':0.,'threads':1})
    result=dict(status=int(r.status),message=r.message,feasible=False,globalOptimality=False)
    if r.x is not None:
        if np.max(np.abs(r.x-np.round(r.x)),initial=0)>TOL:raise ValueError('noninteger MIP witness')
        indices=np.flatnonzero(r.x>.5).tolist()
        independent=[dict(start=c['start'],seq=c['seq'],cost10=round(c['cost']*10)) for c in cols]
        cost=audit_solution(stage,independent,indices)/10
        if abs(cost-r.fun)>TOL:raise ValueError('MIP witness cost mismatch')
        cuts=json.loads((folder/'cuts.json').read_text(encoding='utf-8'))
        for profile in cuts.values():
            for c in profile:
                lhs=sum((sum(Counter(cols[i]['seq'])[v] for v in c['customers'])+
                         int(c['externalKey'] is not None and cols[i]['start']==c['externalKey']))//2 for i in indices)
                if lhs>1:raise ValueError('mixed/customer cut excludes audited integer witness')
        result.update(feasible=True,cost=cost,selectedColumns=indices,cutAudit=True)
        analysis=json.loads((folder/'analysis.json').read_text(encoding='utf-8'))
        for info in analysis['profiles'].values():
            if info['poolObjective'] is not None and info['poolObjective']>cost+TOL:
                raise ValueError('pool LP above an independently audited pool integer solution')
    return result


def worker(args):
    case=Path(args.worker);stage=json.loads((case/'stage.json').read_text(encoding='utf-8'))
    snap=json.loads((case/'snapshot.json').read_text(encoding='utf-8'))
    result=compare(stage,snap,case,args.lp_seconds,args.max_cuts)
    dump(case/'analysis.json',result)
    if args.mip_seconds>0:
        result['integerWitness']=integer_check(stage,snap,case,args.mip_seconds)
        dump(case/'analysis.json',result)


class Memory(ctypes.Structure):
    _fields_=[('cb',ctypes.c_ulong),('PageFaultCount',ctypes.c_ulong)]+[(x,ctypes.c_size_t) for x in
        ('PeakWorkingSetSize','WorkingSetSize','QuotaPeakPagedPoolUsage','QuotaPagedPoolUsage',
         'QuotaPeakNonPagedPoolUsage','QuotaNonPagedPoolUsage','PagefileUsage','PeakPagefileUsage')]


def run_child(cmd,folder,key,seconds,memory):
    begin=time.perf_counter();peak=0;reason=None
    with (folder/(key+'.log')).open('w',encoding='utf-8') as out,(folder/(key+'.err')).open('w',encoding='utf-8') as err:
        p=subprocess.Popen(list(map(str,cmd)),stdout=out,stderr=err,cwd=ROOT,
                           creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
        try:
            while p.poll() is None:
                if os.name=='nt':
                    m=Memory();m.cb=ctypes.sizeof(m)
                    if ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(p._handle),ctypes.byref(m),m.cb):
                        peak=max(peak,m.PeakWorkingSetSize)
                        if max(m.WorkingSetSize,m.PagefileUsage)>memory*1048576:reason='MemoryLimit'
                if time.perf_counter()-begin>=seconds:reason='ExternalTimeLimit'
                if reason:p.kill();break
                time.sleep(.05)
            p.wait()
        finally:
            if p.poll() is None:p.kill();p.wait()
    return dict(status=reason or ('Complete' if p.returncode==0 else 'ProcessFailure'),
                exit=p.returncode,seconds=time.perf_counter()-begin,peakMiB=peak/1048576)


def summary(out,records):
    good=[r for r in records if r.get('analysis',{}).get('allProfilesClosed')]
    stats=dict(completedCases=len(records),allProfilesClosed=len(good),
               poolImprovedBeyondCustomer=sum(r['analysis']['mixedBeyondCustomerPool']>TOL for r in good),
               certifiedRootCases=sum(r.get('rootStatus')=='LpConverged' for r in records),
               scope='fixed-column diagnostic, not full mixed-cut LP/BP performance',
               results=records)
    dump(out/'summary.json',stats)
    lines=['# 混合SRC较大阶段实验结果','',
           '> 固定列池诊断。加割后目标不是全问题下界；本表不证明BP提速。', '',
           '|实例|客户/外部起点|根CG|分析|无割池LP|客户SRC|混合SRC|两者|额外提升|',
           '|---|---:|---|---|---:|---:|---:|---:|---:|']
    for r in records:
        a=r.get('analysis',{});p=a.get('profiles',{})
        vals=[p.get(k,{}).get('poolObjective') for k in PROFILES]
        fmt=lambda x:'—' if x is None else f'{x:.6f}'
        lines.append('|'+ '|'.join([r['name'],f"{r['n']}/{r['k']}",r.get('rootStatus','—'),r['status'],
                                    *map(fmt,vals),fmt(a.get('mixedBeyondCustomerPool'))])+'|')
    lines+=['',f"全部四组完成：{len(good)}/{len(records)}；其中额外提高固定池目标：{stats['poolImprovedBeyondCustomer']}。",
            '超时、列池不可行、未收敛不能计为混合割无效。默认来源是受控Solomon阶段，不是原始动态轨迹。']
    (out/'summary.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')


def completed_records(out, stages):
    records=[]
    for name in stages:
        case=out/name;case.mkdir(exist_ok=True);path=case/'result.json'
        if path.exists():
            r=json.loads(path.read_text(encoding='utf-8'))
            if r['name']!=name:raise ValueError('case result identity mismatch: '+str(path))
            records.append(r)
    return records


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output',type=Path)
    ap.add_argument('--resume',action='store_true')
    ap.add_argument('--families',default='c101,c201,r101,r201,rc101,rc201')
    ap.add_argument('--sizes',default='20,40,60')
    ap.add_argument('--external',default='3',help='comma-separated external start counts')
    ap.add_argument('--input-dir',type=Path,help='instead: existing stage JSON files in run_strength format')
    ap.add_argument('--seconds',type=float,default=300,help='hard per-case total, excludes build')
    ap.add_argument('--root-seconds',type=float,default=180)
    ap.add_argument('--lp-seconds',type=float,default=30,help='per fixed-pool profile')
    ap.add_argument('--mip-seconds',type=float,default=10,help='optional frozen-pool integer witness; 0 disables')
    ap.add_argument('--memory-mib',type=int,default=6144,help='per subprocess, enforced on Windows')
    ap.add_argument('--max-labels',type=int,default=4000000)
    ap.add_argument('--max-cuts',type=int,default=128,help='per profile; not a proof of family closure at limit')
    ap.add_argument('--backend',choices=['plain','bucket'],default='bucket')
    ap.add_argument('--direction',choices=['forward','bidirectional'],default='forward')
    ap.add_argument('--ng-size',type=int,default=8)
    ap.add_argument('--cplex-root',default='')
    ap.add_argument('--worker',help=argparse.SUPPRESS)
    args=ap.parse_args()
    if args.worker:worker(args);return
    if not (all(math.isfinite(v) for v in (args.seconds,args.root_seconds,args.lp_seconds,args.mip_seconds))
            and 0<args.seconds<=3600 and 0<args.root_seconds<args.seconds and args.lp_seconds>0
            and args.max_labels>0 and args.max_cuts>0 and args.memory_mib>0 and args.ng_size>=0 and args.mip_seconds>=0):
        ap.error('invalid budgets (root-seconds must be smaller than seconds)')
    if args.resume and not args.output:ap.error('--resume requires --output')
    out=(args.output or ROOT/'build'/('mixed-src-large-'+datetime.now().strftime('%Y%m%d-%H%M%S'))).resolve()
    if not out.is_relative_to((ROOT/'build').resolve()):ap.error('output must be under repo build/')
    stages={}; inputs={}
    if args.input_dir:
        for path in sorted(args.input_dir.glob('*.json')):
            s=json.loads(path.read_text(encoding='utf-8'));validate_stage(s)
            stages[path.stem]=s;inputs[str(path.resolve())]=digest(path)
    else:
        for family in args.families.split(','):
            if not family.isalnum():ap.error('invalid family')
            source=ROOT/'packages_dvrp/application/dvrp/instance/legacy_java'/f'{family}_D_25_E_25.txt'
            inputs[source.relative_to(ROOT).as_posix()]=digest(source)
            for n in map(int,args.sizes.split(',')):
                for k in map(int,args.external.split(',')):
                    if n<1 or k<0 or n+k>100:ap.error('require 1<=n, 0<=k, n+k<=100')
                    stages[f'{family}-n{n}-k{k}']=controlled_stage(source,n,k)
    if not stages:ap.error('no input stages')
    signature=dict(version=1,options={k:v for k,v in vars(args).items() if k not in ('output','resume','worker','input_dir')},
                   sources=source_hashes(),inputs=inputs,python=sys.version,numpy=np.__version__,scipy=scipy.__version__)
    exe=out/'bridge/Release/mixed_src_snapshot.exe' if os.name=='nt' else out/'bridge/mixed_src_snapshot'
    if args.resume:
        old=json.loads((out/'manifest.json').read_text(encoding='utf-8'))
        if old['signature']!=signature or digest(exe)!=old['executable']:
            ap.error('source/configuration/input/executable changed; use a NEW output directory')
    else:
        if out.exists():ap.error('use a NEW output directory or --resume')
        out.mkdir(parents=True)
        configure=['cmake','-S',str(HERE),'-B',str(out/'bridge'),'-DMIXED_SRC_BUILD_SNAPSHOT=ON','-DCMAKE_BUILD_TYPE=Release']
        if args.cplex_root:configure+=['-DCPLEX_ROOT='+args.cplex_root]
        for key,cmd in [('configure',configure),('build',['cmake','--build',out/'bridge','--config','Release','--target','mixed_src_snapshot','--parallel','2'])]:
            print(f'{key}: {out/(key+".log")}',flush=True)
            with (out/(key+'.log')).open('w',encoding='utf-8') as log:
                subprocess.run(list(map(str,cmd)),stdout=log,stderr=subprocess.STDOUT,cwd=ROOT,check=True)
        dump(out/'manifest.json',dict(signature=signature,executable=digest(exe),
             head=subprocess.check_output(['git','-c',f'safe.directory={ROOT.as_posix()}','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),
             scope='mixed21 full-memory fixed-pool diagnostic; production mixed pricing NOT implemented'))
    records=completed_records(out,stages)
    done={r['name'] for r in records}
    print(f'Output: {out}\nPending: {len(stages)-len(done)}; at most {(len(stages)-len(done))*args.seconds/3600:.2f} solve hours. Ctrl+C is resumable.',flush=True)
    try:
        for name,s in stages.items():
            if name in done:continue
            if source_hashes()!=signature['sources']:
                raise RuntimeError('source changed during batch; stop rather than mix versions; use a NEW directory')
            case=out/name;begin=time.perf_counter();print(name+' ...',flush=True)
            dump(case/'stage.json',s);(case/'stage.txt').write_text(stage_text(s),encoding='utf-8')
            rec=dict(name=name,n=len(s['customers']),k=len(s['starts'])-1,status='Incomplete')
            # Remove only stale generated outputs of THIS unfinished case on resume.
            for file in ('snapshot.json','analysis.json'):
                (case/file).unlink(missing_ok=True)
            root=run_child([exe,case/'stage.txt',case/'snapshot.json',args.root_seconds,args.max_labels,args.backend,args.direction,args.ng_size],
                           case,'root',min(args.seconds,args.root_seconds+2),args.memory_mib)
            rec['rootProcess']=root;rec['status']=root['status']
            if root['status']=='Complete' and (case/'snapshot.json').exists():
                snap=json.loads((case/'snapshot.json').read_text(encoding='utf-8'))
                rec.update(rootStatus=snap['status'],certifiedBaselineLowerBound=snap['certifiedBaselineLowerBound'])
                if snap['costSnapshot'] and snap['columns']:
                    remaining=args.seconds-(time.perf_counter()-begin)
                    if remaining>1:
                        proc=run_child([sys.executable,HERE/'run_large.py','--worker',case,'--lp-seconds',args.lp_seconds,'--max-cuts',args.max_cuts,'--mip-seconds',args.mip_seconds],
                                       case,'analysis',remaining,args.memory_mib)
                        rec['analysisProcess']=proc;rec['status']=proc['status']
                        if proc['status'] in ('Complete','ExternalTimeLimit','MemoryLimit') and (case/'analysis.json').exists():
                            rec['analysis']=json.loads((case/'analysis.json').read_text(encoding='utf-8'))
                            rec['status']=('Compared' if rec['analysis']['allProfilesClosed'] else 'PartialComparison') if proc['status']=='Complete' else proc['status']
                    else:rec['status']='ExternalTimeLimit'
                else:rec['status']='NoCostSnapshot'
            rec['wallSeconds']=time.perf_counter()-begin
            dump(case/'result.json',rec);records.append(rec);summary(out,records)
            print(f"  {rec['status']} root={rec.get('rootStatus')} extra_pool={rec.get('analysis',{}).get('mixedBeyondCustomerPool')} {rec['wallSeconds']:.2f}s",flush=True)
    except KeyboardInterrupt:
        print('\nStopped. Rerun the SAME options with --output above --resume.',flush=True)
    finally:
        summary(out,records)
    print(f'Send back: {out/"summary.json"} and {out/"summary.md"}',flush=True)


if __name__=='__main__':
    main()
