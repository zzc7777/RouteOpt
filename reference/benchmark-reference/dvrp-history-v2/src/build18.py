"""Reproduce the isolated experiment from the archived graph-17 kernel."""
from pathlib import Path
import hashlib,os,zipfile,json,subprocess,sys,argparse
import restore18
HERE=Path(__file__).resolve().parent
ZIP_SHA='4f87ecbd20ffa31da4d8c041a752bb8615706331131716cd519467fcd290edda'
def sha(x): return hashlib.sha256(x).hexdigest()
def put(p,v,allowed=False):
    p.parent.mkdir(parents=True,exist_ok=True)
    if p.exists():
        if p.read_bytes()==v:return
        if not allowed or p.resolve()!=p:raise RuntimeError('unexpected file '+str(p))
    p.write_bytes(v)
def update_logic(raw,enabled):
    if not enabled:return raw
    s=raw.decode().replace('\r\n','\n')
    def sub(a,b):
        nonlocal s
        if s.count(a)!=1:raise ValueError(a)
        s=s.replace(a,b)
    sub('void init(){\n    D6::init();', '#include "../routes18.inc"\nvoid init(){\n    D6::init();')
    sub('    configurePolicy();','    configurePolicy();\n    Rebuild18::init();')
    decl='void closedTarget17(const DVRP_RmpController& rmp,const RmpLpResult& lp,int iter){'
    sub(decl,'namespace Rebuild18 { void unmask(); }\n'+decl+'\n    Rebuild18::unmask();')
    sub('        auto r=DVRP_BpController{}.solve(s,opt);','''        BpResult r;
        try {r=DVRP_BpController{}.solve(s,opt);} catch(const Rebuild18::Exported&){
            ensure(Rebuild18::mode=="export"&&w.replay,"only offline export can stop");
            return 0;
        }
        if(Rebuild18::mode=="export"){std::ofstream blank("features.txt");return 0;}''')
    sub('    Early9::reset();D6::reset();','    Rebuild18::reset();\n    Early9::reset();D6::reset();')
    sub('    if(z.done)return Alternative::propose', '    if(Rebuild18::enabled())return Rebuild18::supply(d,rmp,lp,late,exact);\n    if(z.done)return Alternative::propose')
    sub('    if(w.replay)Early9::finish(s);','    if(w.replay)Early9::finish(s);\n    Rebuild18::report(s);')
    return s.encode()
def install(project,dst,baseline=False):
    src=project/'output/history-memory-17/study.zip'
    if sha(src.read_bytes())!=ZIP_SHA:raise ValueError('DP17 archive digest')
    if dst.parent!=project/'build' or not dst.name.startswith('hp18'):raise ValueError('choose project/build/hp18*')
    idf=dst/'study18.base'
    if dst.exists() and (not idf.is_file() or idf.read_text()!=ZIP_SHA):raise ValueError('unrelated build folder')
    put(idf,ZIP_SHA.encode())
    with zipfile.ZipFile(src) as z:
        idx=json.loads(z.read('manifest17.json'))
        for f,h in idx.items():
            if not (f.startswith('x/') or ('/' not in f and f.endswith(('.hpp','.inc'))) or f in ['model17/T.bin','LICENSE']):continue
            v=z.read(f)
            if sha(v)!=h or dst not in (dst/f).resolve().parents:raise ValueError(f)
            if f=='adaptive11.hpp':v=restore18.render(v.decode().replace('\r\n','\n')).encode()
            if f=='x/logic.hpp':v=update_logic(v,not baseline)
            put(dst/f,v,f in ['x/logic.hpp','adaptive11.hpp'])
    for f in ['scope18.md']+([] if baseline else ['routes18.inc','net18.inc']):
        put(dst/f,(HERE/f).read_bytes(),True)
def build(dst,cplex,jobs):
    steps=[['cmake','-S','x/frozen/application/dvrp','-B','x/b','-G','Visual Studio 17 2022','-A','x64','-DDVRP_BUILD_SOLVER=ON','-DROUTEOPT_SOLVER=CPLEX','-DCPLEX_ROOT='+str(cplex)],
           ['cmake','--build','x/b','--config','Release','--target','dvrp_solve','-j',str(jobs),'--','/nodeReuse:false','/p:CL_MPCount='+str(jobs)]]
    for i,cmd in enumerate(steps):
        log=dst/f'build{i}.log'
        with log.open('wb') as fp:
            r=subprocess.run(cmd,cwd=dst,stdout=fp,stderr=subprocess.STDOUT,creationflags=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0)|getattr(subprocess,'CREATE_NO_WINDOW',0))
        if r.returncode:
            print(log.read_bytes().decode('utf8','replace')[-2500:]);r.check_returncode()
        print('Finished',i,flush=True)
    print('Release SHA256',sha((dst/'x/b/Release/dvrp_solve.exe').read_bytes()))
if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--project',type=Path,default=Path.cwd())
    p.add_argument('--dir',default='hp18')
    p.add_argument('--cplex',default=os.environ.get('CPLEX_ROOT','D:/Applications/Development Tools/CPLEX_Studio221/cplex'))
    p.add_argument('--jobs',type=int,default=3)
    p.add_argument('--baseline',action='store_true')
    p.add_argument('--no-compile',action='store_true')
    a=p.parse_args()
    project=a.project.resolve(strict=True)
    dst=(project/'build'/a.dir).resolve()
    if not (project/'AGENTS.md').exists() or not (project/'reference/benchmark-reference/dvrp-history-v1/parents.csv').exists():raise ValueError('repository root')
    install(project,dst,a.baseline)
    if not a.no_compile:build(dst,a.cplex,a.jobs)
