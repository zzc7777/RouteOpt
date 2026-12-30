"""Research comparison. Fresh runs use development only. Separate archived r03 replay."""
import argparse, collections, hashlib, json, math, os, random, re
import shutil, subprocess, sys, time, uuid, zipfile
from collections import defaultdict
from pathlib import Path
from statistics import mean,median
import psutil
from builder import ROOT,HERE,BASE as BUILD,up,render

WORK=ROOT/'build/hp22-results'
BENCH=HERE.parents[1]
V1=BENCH/'dvrp-history-v1'
V3=BENCH/'dvrp-history-v3/src'
V4=BENCH/'dvrp-history-v4/src'
ARCH=ROOT/'output/history-memory-17/study.zip'
EXE=BUILD/'x/b/Release/dvrp_solve.exe'
DLL=EXE.with_name('cplex2210.dll')
sys.path.insert(0,str(V4))
import run20
f=run20.f
req=f.require
SPLIT={row['parent']:row['split'] for row in f.rows(V1/'parents.csv')}
PARAMS=['--profile','aligned','--resource-mode','full','--stage-seconds','45']
WEIGHTS={'activity':'ffdf6ce93a50a565cee157d14359e9337f68d3e3e7476cf402c2adb422ee9579',
         'staticactive':'6d94ed35903e53329edbd6148eb60b1644a2c6512eb7fc976af3802a14faa1d1',
         'reachfull':'7a68b6b9594b8b2ae62b5a4413850b08726f00ddb903f1be4e7d9bc00105c963',
         'reachcurrent':'efc83287447766c7aea1776c18dc109f2b2980bc2b5d5c19bc3e9a02e288291b'}
DEFAULT=['A','FG','QF8R','F12R','F12R2','F12X','F12N']

def arms():
    cold=dict(HP_METHOD='cold',HP_ARM10='A')
    classic=dict(HP_ARM10='B',HP_POLICY11='legacy18',HP_METHOD='cut.hL3',HP_TREE11='0',
                 HP_RETAIN11='0',HP_RAW11='0',HP_PROMOTE11='0',HP_AFTER19='feedback')
    flags={'A':cold,'AH':dict(cold,HP_AFTER19='feedback'),'FG':classic}
    for method in ('R','N','X'):
        g=dict(classic,HP_METHOD='cut',HP_LINK22='rule' if method=='R' else 'net',
               HP_DECODE22='generate',HP_WIDTH22='3',HP_NOOLD22=str(int(method=='X')),
               HP_PACK22='prob',HP_PACKWHEN22='full')
        if method!='R':
            name='activity' if method=='N' else 'staticactive'
            g['HP_MODEL22']=str(HERE/'models'/(name+'.txt'))
        flags['F7'+method]=g
        flags['QF8'+method]=dict(g,HP_GATE22='all',HP_POST22='rows')
        flags['F12'+method]=dict(g,HP_SAMPLE22='once')
        flags['D12'+method]=dict(g,HP_AFTER19='',HP_SAMPLE22='once')
        # Matched extensions: apply the same GAT to verified post-cut batches,
        # then optionally to heuristic boundary arcs as in the beam comparator.
        flags['J17'+method]=dict(flags['F12'+method],HP_POST22='rows')
        flags['Q12'+method]=dict(flags['J17'+method],HP_GATE22='all')
    for family in ('F12','J17','Q12'):
        flags[family+'R2']=dict(flags[family+'R'],HP_DRAWPOWER22='2')
    # D removes prior scores from the rule. Only current distance remains.
    # L22 uses the same online decisions as Q12. Only training changes.
    for kind in ('Q12','QF8'):
        flags[kind+'D']=dict(flags[kind+'R'],HP_NOOLD22='1')
    for key,model in [('N','reachfull'),('X','reachcurrent')]:
        flags['L22'+key]=dict(flags['Q12'+key],HP_MODEL22=str(HERE/'models'/(model+'.txt')))
    return flags

def guard():
    req(WORK.resolve()==WORK and WORK.parent==ROOT/'build','work directory')
    WORK.mkdir(exist_ok=True)
    base=f.read(V1/'protocol.json')
    req(f.digest((V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==base['sha256_lf']['parents.csv'],'split changed')
    req(collections.Counter(SPLIT.values())=={'train':24,'val':8,'test':24},'parent count')
    actual=f.read(BUILD/'digests.json')
    req(actual=={'binary':f.sha(EXE),**{k:f.digest(v) for k,v in render().items()}},
        'compact source changed or build incomplete, run Build')
    for k,h in WEIGHTS.items():
        path=HERE/'models'/(k+'.txt')
        req(f.sha(path)==h,'weight changed')
    if os.name=='nt':psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)

def identify(methods):
    req(len(methods)==len(set(methods))>=2 and methods[0]=='A','start with A and list distinct methods')
    lib=arms()
    modes={k:lib[k] for k in methods}
    return dict(arms=modes,hashes={str(p):f.sha(p) for p in [EXE,DLL,BUILD/'digests.json',
            HERE/'builder.py',HERE/'protocol.py',Path(f.__file__),Path(run20.__file__),
            *[HERE/'models'/(k+'.txt') for k in WEIGHTS]]},args=PARAMS)

def checked(k):
    req(re.fullmatch('[a-z0-9][a-z0-9_-]*',k),'bad run name')
    return k
def write(p,data):
    tmp=p.with_name(p.name+'.writing')
    tmp.write_bytes(data)
    os.replace(tmp,p)
def interrupted():
    if (WORK/'STOP').exists():raise RuntimeError('paused before starting another solve')
def available():
    for _ in range(90):
        interrupted()
        jobs=[p.info['name'] for p in psutil.process_iter(['name'])
              if re.fullmatch(r'(?:dvrp.*|cvrp.*|vrptw.*|cplex.*|gurobi_cl)(?:\.exe)?',p.info['name'] or '',re.I)]
        ac=psutil.sensors_battery()
        if (not jobs and (ac is None or ac.power_plugged) and psutil.virtual_memory().available>1.05*2**30
            and psutil.cpu_percent(.1)<=78 and shutil.disk_usage(WORK).free>5*2**30):return
        if _%6==0:print('Waiting for host capacity',jobs,flush=True)
        time.sleep(10)
    raise RuntimeError('Host busy. Resume this run once other tasks finish.')

def snapshot(k,meta):
    p=WORK/'inputs'/(checked(k)+'.dat')
    raw=p.read_bytes()
    req(f.digest(raw)==meta['sha'],'state changed')
    lines=iter(raw.decode('ascii').splitlines())
    h=next(lines).split()
    req(len(h)==14 and h[-1]=='-1' and int(h[0])==meta['stage'],'status')
    n,m,a,b,q,nold=map(int,h[6:12])
    def data(t):return [next(lines).split() for _ in range(t)]
    customers={int(j):tuple(map(float,v)) for j,*v in data(n)}
    starts={int(j):tuple(map(float,v)) for j,loc,*v in data(m+1)}
    plans=data(a);pool=data(b);duals=data(q);old=set(map(int,next(lines).split()))
    req(len(customers)==n and len(starts)==m+1 and len(old)==nold and not list(lines),'truncated state')
    req(all(int(s)==len(u) and set(map(int,u))<=old for j,s,*u in plans)
        and all(int(s)==len(u) and set(map(int,u))<=old for a,b,j,s,*u in pool)
        and all(int(j) in old for j,v in duals),'unrevealed history')
    req(len(set(customers)-old)==1,'expected one new customer')
    return p,(int(h[0]),float(h[1]),float(h[2]),customers,starts,tuple(map(float,h[3:6])))
def child(exe,path,flags,temp,kind='replay',limit=45):
    env={k:v for k,v in os.environ.items() if not k.upper().startswith(('D6_','HP_','HG_'))}
    env.update(flags,HP_CSV=str(temp/'stages.csv'))
    if kind=='replay':env['HP_REPLAY']=str(path)
    if kind=='record':env['HP_CAPTURE']=str(temp/'states.dat')
    temp.mkdir(parents=True,exist_ok=False)
    cmd=[str(exe),str(path),'--profile','aligned','--resource-mode','full','--stage-seconds',str(limit)]
    with (temp/'log.txt').open('wb') as handle:
        start=time.perf_counter()
        run=subprocess.run(cmd,env=env,cwd=temp,stdout=handle,stderr=subprocess.STDOUT,
            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0)|getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0))
        cost=time.perf_counter()-start
    if run.returncode not in ((0,) if kind=='replay' else (0,3,4,5)):
        print((temp/'log.txt').read_text(encoding='utf8',errors='replace')[-900:])
        raise ValueError((cmd,run.returncode))
    return cost,run.returncode

def actions(folder,flags,rows):
    path=folder/'actions.csv'
    if 'HP_LINK22' not in flags:
        req(not path.exists(),'unexpected graph');return []
    results=f.rows(path)
    req(len(rows)==len(results),'one action record per stage')
    for r,z in zip(rows,results,strict=True):
        req(z['stage']==r['stage'] and z['masked']==flags['HP_NOOLD22'],'wrong arm or stage')
        graph=int(z['graphs'])
        calls=int(z['net_calls'])
        req(graph in (0,1) and calls==graph*int(flags['HP_LINK22']=='net'),'graph invocation')
        if int(r['stage'])==0:req(graph==0,'prediction at t=0')
        if int(r['stage'])>0 and int(r['init_cols'])>0:req(graph==1,'missing graph')
        req(int(r['addH'])==int(z['accepted']) and
            0<=int(z['accepted'])<=int(z['sent'])<=int(z['generated']),'supply')
        req(int(z['light_applied'])+int(z['heavy_applied'])==int(r['touched']),'mask counter')
        f.close(float(z['infer']),float(r['network20']),1.e-8)
        req(calls or float(z['infer'])==0.,'inference with zero calls')
        req(0<=int(z['packets'])<=int(z['witnesses'])<=int(z['submitted'])<=int(z['priced']),'exact witness')
        if flags.get('HP_SAMPLE22'):
            req(graph<=int(z['draws'])<=int(r['n'])+1 and int(z['sent'])<=min(160,4*int(r['n'])+4),'draw budget')
        else:req(int(z['draws'])==0,'beam generation')
        if not flags.get('HP_GATE22'):req(int(z['source_use'])==0,'unintended gate')
        if not flags.get('HP_POST22'):req(int(z['extra_eligible'])==0,'unintended post-cut selection')
    return results
def trial(home,key,signature,source,flags,kind,verify):
    tomb=home/'receipt.json'
    if not tomb.is_file():
        req(not verify,'no receipt '+str(home))
        interrupted()
        tmp=home/uuid.uuid4().hex[:8]
        elapsed,code=child(EXE,source,flags,tmp,kind)
        files={n.name:f.sha(n) for n in tmp.iterdir() if n.is_file()}
        f.publish(tomb,f.encoded(dict(folder=tmp.name,key=key,hash=signature,outer=elapsed,code=code,raw=files)))
    r=f.read(tomb)
    req(r['key']==key and r['hash']==signature and re.fullmatch('[0-9a-f]{8}',r['folder']),'receipt')
    folder=home/r['folder']
    req({'stages.csv','log.txt'}<=set(r['raw']) and folder.resolve()==folder and
        all(Path(k).name==k and f.sha(folder/k)==v for k,v in r['raw'].items()),'stage records altered')
    rows=f.rows(folder/'stages.csv')
    work=actions(folder,flags,rows)
    req(math.isfinite(r['outer']) and r['outer']>=0 and
        r['outer']+1.e-5>=math.fsum(float(q['bp'])+float(q['copy']) for q in rows),'process clock')
    for i,row in enumerate(rows):
        row.update(graph_count=int(work[i]['graphs']) if work else 0,
                   inference_count=int(work[i]['net_calls']) if work else 0)
    return folder,rows,r
MAIN=('c107','r109','rc107','c207','r209','rc207')
EXT=('r107','r207')
def case_list(names,rep):
    path=ROOT/f.EVENT/'manifest.csv'
    protocol=f.read(V1/'protocol.json')
    req(f.digest(path.read_bytes().replace(b'\r\n',b'\n'))==protocol['reference_only']['manifest_sha256_lf'],'manifest')
    req(f.digest((V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==protocol['sha256_lf']['parents.csv'],'map')
    req(set(names)<=set(MAIN+EXT) and len(set(names))==len(names)>0 and all(SPLIT[k]=='val' for k in names),'only development parents')
    req(1<=rep<=20,'replication')
    candidates={(r['base'],int(r['replicate'])):r for r in f.rows(path)}
    cases={}
    for k in names:
        r=candidates[k,rep]
        p=(path.parent/r['file']).resolve()
        req(p.parent==path.parent and p.name==f'{k}_r{rep:02d}.txt' and f.sha(p)==r['file_sha256'],'input')
        sig,layout,n=f.identity(p)
        q=candidates[k,1]
        ref=path.parent/q['file']
        req(f.sha(ref)==q['file_sha256'] and f.identity(ref)[:2]==(sig,layout),'different static mother')
        cap,data,times=f.instance(p)
        req(len(data)==101 and n==int(r['dynamic'])==sum(v[-1]>0 for v in data.values()),'one dynamic request per stage')
        cases[k]=dict(parent=k,replicate=rep,file=str(p),sha=r['file_sha256'],static_id=sig,planned=n)
    req(len(set(q['static_id'] for q in cases.values()))==len(names),'repeated static parent')
    return cases
def cycle(data,methods,seed,partition='val'):
    req(partition in ('val','train','test'),'unknown partition')
    rng=random.Random(seed)
    items=collections.defaultdict(list)
    for k,v in data.items():
        req(SPLIT[v['parent']]==v['split']==partition and v['stage']>=1,'mixed partition')
        items[v['parent']].append(k)
    members=sorted(items)
    lanes={}
    for i,p in enumerate(members):
        ordered=sorted(items[p],key=lambda k:data[k]['stage'])
        # Every five appearances of a parent include its early, middle
        # and late trajectory. Never infer unavailable states.
        buckets=[ordered[(j*len(ordered))//5:((j+1)*len(ordered))//5] for j in range(5)]
        for b in buckets:rng.shuffle(b)
        out=[]
        while any(buckets):
            for offs in range(5):
                b=buckets[(i+offs)%5]
                if b:out.append(b.pop())
        lanes[p]=out
    chosen=[];sweep=0;orders={}
    while any(lanes.values()):
        queue=[m for m in members if lanes[m]]
        rng.shuffle(queue)
        for m in queue:
            block=lanes[m].pop(0)
            if sweep%len(methods)==0:
                orders[m]=list(methods);rng.shuffle(orders[m])
            a=orders[m];j=sweep%len(methods)
            chosen.extend((block,t) for t in a[j:]+a[:j])
        sweep+=1
    req(len(chosen)==len(set(chosen))==len(data)*len(methods),'schedule duplication')
    return chosen
