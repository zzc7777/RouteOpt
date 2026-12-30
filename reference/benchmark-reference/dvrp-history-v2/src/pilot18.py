"""Small, serial training and development panels only. No test split."""
from pathlib import Path
import argparse,subprocess,os,sys,json,csv,hashlib,random,time,statistics,math,io
import psutil,restore18
home=Path(__file__).resolve().parent
repo=Path(os.environ.get('R18_PROJECT',home.parents[3])).resolve()
lab=repo/'build/hp18-pilot'
old=repo/'build/hp17'
exe=repo/'build/hp18r/x/b/Release/dvrp_solve.exe'
os.environ['HG_PREV']=str(old/'prior')
sys.path.append(str(old))
import validation11 as valid
def digest(p):
    with p.open("rb") as f:return hashlib.file_digest(f,'sha256').hexdigest()
def read(p):return json.loads(p.read_bytes())
def rows(p):
    with p.open(encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))
def table(p,r):
    with p.open('w',encoding='utf8',newline='') as f:
        w=csv.DictWriter(f,fieldnames=list(r[0]));w.writeheader();w.writerows(r)
def dump(p,d):p.write_text(json.dumps(d,indent=1,ensure_ascii=False,allow_nan=False),encoding='utf8')
class ReadOnly:
    def __init__(self,k,src):self.name=k;self.src=src
    def __truediv__(self,x):assert x=='states.dat';return self.src
def flags(a,model=None):
    if a in ['A','P','P0','G','B','L','G0']:return restore18.flags(a)
    if a in ['H','T','D']:
        par=dict(HP_METHOD='blank.hZ0',HP_ARM10=a,HP_RETAIN11='0',HP_PLAN11='0',HP_AT11='1',HP_ALLOC11='union',HP_FLOOR11='0',HP_WIDTH11='5',HP_WEIGHT11='0',HP_TREE11='0',HP_PROMOTE11='0',HP_POLICY11='ordered17',HP_KIND17=a)
        if a=='T':par['HP_MODEL17']=str(repo/'build/hp18r/model17/T.bin')
        if a=='D':
            par.pop('HP_KIND17');par.update(HP_POLICY11='strength',HP_PRIORITY16='D',HP_RETAIN11='1',HP_PLAN11='1')
        return par
    p=restore18.flags('P')
    if a in ['M','R','F','O','E']:
        p.update(HP_MODE18=dict(M='net',R='cover',F='rank',O='teacher',E='export')[a])
        if a=='M':p.update(HP_MODEL18=str(Path(model).resolve(strict=True)))
        return p
    raise ValueError(a)
def states():
    dd={}
    for name in ['train','combined','shift','future']:
        for k,v in read(old/(name+'.json'))['cases'].items():
            assert v['group'] in ('train','val') and v['parent'] in valid.groups[v['group']] and k not in dd
            dd[k]=v
    return dd
def snapshot(k,v):
    f=old/'inputs'/k/'input.dat'
    assert v['input']==digest(f) and k==v['k']+'_'+str(v['i'])
    st,=valid.read_states(ReadOnly(k,f),False)
    assert st.st==v['i'] and len(st.cust)==v['n']
    return f,st
def other():
    return [p.pid for p in psutil.process_iter(['name']) if (p.info.get('name') or '').lower() in {'dvrp_solve.exe','vrptw.exe','cvrp.exe','gurobi_cl.exe','cplex.exe'}]
def run(k,v,inp,st,a,opt,d,limit,ref):
    assert v['group']=='train' or opt.get('HP_MODE18') not in ['teacher','export']
    env={k:v for k,v in os.environ.items() if not k.startswith(('HP_','D6_','HG_'))}
    env.update(opt,HP_CSV=str(d/'stages.csv'),HP_REPLAY=str(inp))
    if opt.get('HP_MODE18')=='teacher':
        env['HP_TARGET18']=str((old/'labels17'/k/'A'/'target17.txt').resolve(strict=True))
    cmd=[str(exe),str(inp),'--profile','aligned','--resource-mode','full','--stage-seconds',str(limit)]
    d.mkdir(parents=True,exist_ok=False)
    concurrent=other()
    if concurrent:raise RuntimeError(('solver contention',concurrent))
    t=time.perf_counter()
    with (d/'log.txt').open('wb') as f:
        p=subprocess.run(cmd,cwd=d,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=limit+40,creationflags=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0)|getattr(subprocess,'CREATE_NO_WINDOW',0))
    outer=time.perf_counter()-t
    if p.returncode:raise RuntimeError((k,a,p.returncode,(d/'log.txt').read_text(encoding='utf8',errors='replace')[-1200:]))
    host=psutil.cpu_percent(interval=None)
    result=dict(block=k,parent=v['parent'],arm=a,split=v['group'],outer=round(outer,6),busy=host)
    if opt.get('HP_MODE18')=='export':
        f=d/'features.txt';assert f.is_file(),k
        return dict(result,file=f.relative_to(d.parent.parent).as_posix(),nrows=sum(1 for _ in f.open()))
    r,=rows(d/'stages.csv')
    assert r['method']==env['HP_METHOD'] and r['status'] in ('Optimal','TimeLimit','ResourceLimit','IterationLimit','NodeLimit')
    valid.verify([r],{st.st:st},ref,[st.st])
    ok=valid.witness(st,r)
    t=float(r['seconds'])
    assert t>=0 and abs(t-float(r['bp'])-float(r['copy']))<1e-6
    score=min(limit,t) if r['status']=='Optimal' else limit
    return dict(result,score45=score,witness=int(ok),**r)
def stats(rr):
    a={};tot={}
    for r in rr:a.setdefault(r['arm'],[]).append(r)
    if 'A' not in a:return
    for m,v in sorted(a.items()):
        tot[m]=sum(float(r['score45']) for r in v)
    for m,v in sorted(a.items()):
        def s(k):return sum(float(r[k]) for r in v)
        print(m,len(v),sum(r['status']=='Optimal' for r in v),'seconds/saving%, root, LP, exact, heur, build, nodes, old, new, simplex',*[round(q,4) for q in [tot[m],100*(1-tot[m]/tot['A']),s('root'),s('lp'),s('exact_s'),s('light_s')+s('heavy_s'),s('build'),s('nodes'),s('addH'),s('addD'),s('simplex')]],flush=True)
def launch(label,keys,arms,rep=1,seed=18829,limit=45):
    assert __debug__ and keys and len(keys)==len(set(keys)) and rep in (1,2) and limit==45
    dataset=states();folder=lab/'runs'/label
    if not folder.resolve().is_relative_to(lab.resolve()) or Path(label).name!=label:raise ValueError(label)
    folder.mkdir(parents=True,exist_ok=False)
    marks={k:dataset[k]['input'] for k in keys}
    rng=random.Random(seed)
    order=keys.copy();rng.shuffle(order);items=[]
    for j,k in enumerate(order):
        if j%len(arms)==0:seq=list(arms);rng.shuffle(seq)
        i=j%len(arms);items.append([k,seq[i:]+seq[:i]])
    if rep==2:items.extend([[k,seq[::-1]] for k,seq in items[::-1]])
    meta=dict(arms=arms,sources=marks,order=items,limit=limit,exe=digest(exe),seed=seed,rep=rep,models={str(f):digest(Path(f)) for o in arms.values() for e,f in o.items() if e in ('HP_MODEL18','HP_MODEL17')},runner=digest(Path(__file__)))
    dump(folder/'plan.json',meta)
    refs={};results=[];psutil.cpu_percent(None)
    for j,(k,seq) in enumerate(items):
        v=dataset[k];inp,st=snapshot(k,v)
        for a in seq:
            part=j//len(keys)+1
            d=folder/k/(a if part==1 else a+'-2')
            r=run(k,v,inp,st,a,arms[a],d,limit,refs.setdefault(k,{}))
            r.update(repeat=part,position=seq.index(a)+1)
            results.append(r)
            with (folder/'progress.jsonl').open('a',encoding='utf8') as f:f.write(json.dumps(r)+'\n')
        if j%max(1,len(items)//10)==0:print(label,j+1,'/',len(items),k,flush=True)
    assert meta['exe']==digest(exe)
    table(folder/'score.csv',results);stats(results)
if __name__=='__main__':
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
    parser=argparse.ArgumentParser()
    parser.add_argument('label');parser.add_argument('keys');parser.add_argument('arms')
    parser.add_argument('--repeat',type=int,default=1);parser.add_argument('--seed',type=int,default=18829);parser.add_argument('--model')
    a=parser.parse_args();keys=read(Path(a.keys)) if a.keys.endswith('.json') else a.keys.split(',')
    arms=read(Path(a.arms)) if a.arms.endswith('.json') else {s:flags(s,a.model) for s in a.arms.split(',')}
    launch(a.label,keys,arms,a.repeat,a.seed)
