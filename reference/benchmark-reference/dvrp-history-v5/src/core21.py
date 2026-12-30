"""Protocol for the time-boxed, non-blind 100-customer benchmark. No reserved instances."""
import os,re,sys,random,time,datetime as dt,json,uuid,hashlib,shutil,subprocess,math
from pathlib import Path
from types import SimpleNamespace
import psutil,design21
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]
BASE=ROOT/'build/hp21'
V4=ROOT/'reference/benchmark-reference/dvrp-history-v4/src'
if os.environ.get('R18_PROJECT') and Path(os.environ['R18_PROJECT']).resolve()!=ROOT:raise ValueError('wrong project')
sys.path.insert(0,str(V4))
import run20 as d
import audit20
f=d.f
v3=d.v3
require=f.require
ARMS=('A','FH','FU','FG')
DISC=tuple(range(11,21))
SEED=211229
ARGS=['--profile','aligned','--resource-mode','full','--stage-seconds','45']
CLOCK_MARGIN=0
H19='45da972a879606f99aee1e3c3085ab829cbf9aeab8b3eb53014f1c091b60a187'
def pretty(ts=None):
    return dt.datetime.fromtimestamp(ts if ts is not None else time.time()).astimezone().isoformat(timespec='seconds')
def write(path,content):
    raw=content if isinstance(content,bytes) else content.encode('utf-8')
    path.parent.mkdir(parents=True,exist_ok=True)
    tmp=path.with_name(path.name+'.tmp-'+uuid.uuid4().hex[:10])
    tmp.write_bytes(raw)
    for i in range(6):
        try:os.replace(tmp,path);return
        except PermissionError:
            if i==5:raise
            time.sleep(.08)
def dump(path,x):write(path,f.encoded(x))
def event(out,kind,**kw):
    line=json.dumps(dict(time=pretty(),event=kind,**kw),ensure_ascii=False,allow_nan=False,separators=(',',':'))
    with (out/'progress.jsonl').open('a',encoding='utf8') as fp:fp.write(line+'\n')
    print(line,flush=True)
def directory(tag):
    require(re.fullmatch('[a-zA-Z0-9][a-zA-Z0-9_-]{0,45}',tag),'invalid batch')
    p=BASE/tag
    require(p.resolve()==p and ROOT in p.parents,'unexpected output path')
    return p
def order(cases,rep):
    labels=sorted(z['parent'] for z in cases)
    gen=random.Random(SEED+len(labels))
    gen.shuffle(labels)
    ranked=[]
    for i,k in enumerate(labels):
        if i%len(ARMS)==0:
            arms=list(ARMS)
            gen.shuffle(arms)
        n=i%len(ARMS)
        ranked.extend((k,m) for m in arms[n:]+arms[:n])
    require(rep in (1,2),'pass')
    return ranked if rep==1 else ranked[::-1]
def awake(yes):
    if os.name=='nt':
        import ctypes
        # This process only. No power-plan edit, no display request.
        flag=0x80000000 | int(bool(yes))
        return bool(ctypes.windll.kernel32.SetThreadExecutionState(ctypes.c_uint(flag)))
    return False
def power():
    b=psutil.sensors_battery()
    if os.name!='nt':return 'other'
    p=subprocess.run(['powercfg.exe','/getactivescheme'],capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW)
    g=re.search(rb'[a-fA-F0-9-]{36}',p.stdout)
    return {'plugged':None if b is None else b.power_plugged,'power':g.group().decode() if g else None}
def may_launch(now,end,kind):
    return now<end
def make_plan():
    require(ROOT==d.root and f.LIMIT==45,'environment')
    old=f.read(V4.parent/'evidence/meta20.json')
    release=d.EXE
    exe19=Path(d.c.methods()['exe'])
    require(f.sha(release)==old['release_sha256'] and f.sha(exe19)==H19,'wrong kernel')
    require(f.sha(release.with_name('cplex2210.dll'))==old['dependency_sha256']==f.sha(exe19.with_name('cplex2210.dll')),'CPLEX')
    for i,h in enumerate(old['prior_locks_sha256'],18):
        require(f.sha(ROOT/f'build/hp{i}-evaluation/gh/lock.json')==h,'reserved lock changed')
    opts=d.flags()
    day={k:opts[k] for k in ARMS}
    replay={k:{t:a for t,a in cfg.items() if t!='HP_DAY20'} for k,cfg in day.items()}
    replay['FX']=dict(replay['FU'],HP_MODEL18=str(v3/'without19.txt'))
    files=[release,exe19,release.with_name('cplex2210.dll'),exe19.with_name('cplex2210.dll'),
           V4/'run20.py',V4/'audit20.py',V4/'build20.py',V4.parent/'evidence/meta20.json',
           v3/'arms19.json',v3/'confirm19.py',v3/'build19.py',d.c.v2/'full18.py',
           ROOT/f.BENCH/'parents.csv',ROOT/f.BENCH/'protocol.json',ROOT/f.EVENT/'manifest.csv',HERE/'core21.py',
           HERE/'worker21.py',HERE/'report21.py',HERE/'design21.py']
    train=sorted(x['parent'] for x in f.rows(ROOT/f.BENCH/'parents.csv') if x['split']=='train')
    require(len(train)==24,'split')
    for m,col in [('FU',[]),('FX',list(range(9))+[34,35,36])]:
        path=Path(replay[m]['HP_MODEL18'])
        meta=path.with_name(path.name+'.json')
        cfg=f.read(meta)
        require(f.sha(path)==cfg['sha256'] and cfg['mask_columns']==col and
                (set(cfg['fit_parents'])|set(cfg['internal_parents']))<=set(train),'model or leakage')
        files.extend([path,meta])
    require(old['model_sha256']==f.sha(replay['FU']['HP_MODEL18']),'changed FU')
    panels={}
    for r in DISC:
        for slug,mode,n in [('prior','reexposed',24),('dev','dev',8)]:
            z=f.panel(SimpleNamespace(project=ROOT,manifest=None,mode=mode,replicate=r))[0]
            require(len(z)==n and all(x['parent'] not in train and x['planned']>0 for x in z),'training overlap')
            panels[slug+str(r)]=z
        require(len({z['static_id'] for name in ('prior','dev') for z in panels[name+str(r)]})==32,'duplicate or overlap')
    stages=design21.schedule(panels,DISC,ARMS,SEED)
    return dict(protocol=21,seed=SEED,executable=str(release),exe19=str(exe19),args=ARGS,train=train,panels=panels,
        day=day,replay=replay,stages=stages,files={str(p):f.sha(p) for p in files},reserved_locks=old['prior_locks_sha256'])
def locked(out,create=False):
    tag=out/'plan.sha256'
    lock=out/'plan.json'
    if create and not tag.exists():
        plan=make_plan()
        raw=f.encoded(plan)
        f.publish(lock,raw)
        f.publish(tag,(f.digest(raw)+'\n').encode())
    require(tag.is_file() and tag.read_text().strip()==f.sha(lock),'plan changed')
    plan=f.read(lock)
    require(plan['protocol']==21 and plan['args']==ARGS and plan['seed']==SEED,'unknown plan')
    for path,sha in plan['files'].items():require(f.sha(path)==sha,'file changed '+path)
    for i,h in enumerate(plan['reserved_locks'],18):
        require(f.sha(ROOT/f'build/hp{i}-evaluation/gh/lock.json')==h,'reserved lock changed')
    f.publish(out/'queue.csv',f.table(design21.export(plan)),not create)
    return plan,tag.read_text().strip()
def index(plan,panel):
    return {z['parent']:z for z in plan['panels'][panel]}
def daypath(out,panel,n,k,m):return out/panel/('p'+str(n))/k/m
def receipt(target,key,digest,src,full=True):
    rec=f.read(target/'receipt.json')
    require(rec['key']==key and rec['plan']==digest and re.fullmatch('[a-f0-9]{12}',rec['dir']),'wrong receipt')
    folder=target/rec['dir']
    require(rec['sha']==src and {'stages.csv','log.txt'}<=set(rec['files']),'incorrect input or missing file')
    if full:require(all(Path(k).name==k and f.sha(folder/k)==v for k,v in rec['files'].items()),'raw file changed')
    require(rec['exit'] in (0,3,4,5) and rec['outer']>=0 and math.isfinite(rec['outer']),'unusable return')
    return rec,folder
def casesummary(z):
    return {'stage':int(z['stage']),'status':z['status'],'seconds':float(z['seconds']),'n':int(z['n']),
            'nodes':int(z['nodes']),'it':int(z['it']),'ub':float(z['ub']),'lp':float(z['lp']),
            'light':float(z['light_s']),'heavy':float(z['heavy_s']),'exact':float(z['exact_s'])}
