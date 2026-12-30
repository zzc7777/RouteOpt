"""Make an independent 100-customer panel from CVRPLib static input files.
Research only. No solutions, LB or UB are requested. No solver is called.
The outputs use RouteOpt's event_v1 policy and objective, not XTW's original metric.
"""
from pathlib import Path
import argparse, csv, hashlib, io, importlib.util, json, random, re, time, urllib.request, urllib.error
BASE = "https://galgos.inf.puc-rio.br/cvrplib/en/download/instance/"
HERE = Path(__file__).resolve().parent
SEED = 181229
OFFICIAL = tuple(range(736,758))
def check(x,why):
    if not x:raise ValueError(why)
def sha(b):return hashlib.sha256(b).hexdigest()
def render_json(obj):return (json.dumps(obj,indent=2,ensure_ascii=False)+'\n').encode()
def keep(p,raw):
    if p.exists():check(p.read_bytes()==raw,"Previous file differs: "+str(p))
    else:
        p.parent.mkdir(parents=True,exist_ok=True)
        with p.open('xb') as w:w.write(raw)
def acquire(idx,cache):
    check(idx in OFFICIAL,"unexpected source")
    p=cache/(str(idx)+'.vrptw')
    if p.is_file():return p.read_bytes()
    for attempt in range(3):
        try:
            with urllib.request.urlopen(BASE+str(idx),timeout=25) as f:
                check(f.geturl().startswith('https://galgos.inf.puc-rio.br/cvrplib/'),"unexpected redirect")
                b=f.read(262145)
                check(len(b)<=262144 and b'NODE_COORD_SECTION' in b and b'TIME_WINDOW_SECTION' in b,"not a static data file")
            parse(b)
            keep(p,b)
            time.sleep(.3)
            return b
        except (urllib.error.URLError,TimeoutError,ConnectionError):
            if attempt==2:raise
            time.sleep(1+attempt)
def parse(raw):
    hdr={};sections={};s=None
    for line in raw.decode('ascii').splitlines():
        line=line.strip()
        if not line:continue
        if line=='EOF':break
        if line.endswith('_SECTION'):
            s=line
            check(s not in sections,'duplicate section')
            sections[s]={};continue
        if s is None:
            k,v=line.split(':',1);hdr[k.strip()]=v.strip()
        else:
            key,*v=map(int,line.split())
            check(key not in sections[s],'duplicate node')
            sections[s][key]=v
    n=int(hdr['DIMENSION'])
    check(hdr['NAME']==f'XTW-n{n}' and hdr['TYPE']=='VRPTW' and hdr['EDGE_WEIGHT_TYPE']=='EUC_2D' and 101<=n<=200,'unexpected XTW header')
    check(set(sections['DEPOT_SECTION'])=={1,-1},'unexpected depot')
    fields=['NODE_COORD_SECTION','DEMAND_SECTION','TIME_WINDOW_SECTION','SERVICE_TIME_SECTION']
    for k,width in zip(fields,(2,1,2,1)):
        check(set(sections[k])==set(range(1,n+1)) and all(len(t)==width for t in sections[k].values()),'corrupt '+k)
    data={i:sum((sections[k][i] for k in fields),[]) for i in range(1,n+1)}
    return hdr['NAME'],int(hdr['CAPACITY']),data
def event(project):
    f=project/'packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py'
    spec=importlib.util.spec_from_file_location('rebuild18_event',f)
    mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
    check(mod.VERSION=='chen_xu_2006_event_v1','wrong disclosure generator')
    return mod,sha(f.read_bytes())
def transform(idx,b,ev):
    orig,cap,data=parse(b)
    # The seed and ordering depend only on source identity. Never resample a difficult case.
    priority=lambda i:sha(f"XTW100:{SEED}:{orig}:{i}".encode('ascii'))
    selected=sorted(sorted(range(2,len(data)+1),key=priority)[:100])
    source=[1]+selected
    xy=[(new,*data[old]) for new,old in enumerate(source)]
    bounds=ev.bounds(xy,cap)
    parent=orig.lower().replace('-','_')
    name=parent+'_d100_r01'
    seed=sha(f"{ev.VERSION}:42:{parent}:1".encode('ascii'))
    h=[name,'VEHICLE','NUMBER CAPACITY',f'100 {cap}','CUSTOMER',ev.HEADER]
    txt,events=ev.render(h+[' '.join(map(str,row)) for row in xy],bounds,name,int(seed,16))
    initial=bounds[1:].count(0)
    check(1<=events-1==100-initial,"simultaneous positive disclosure")
    meta=dict(parent=parent,source=BASE+str(idx),file='inputs/'+name+'.txt',static=orig,
              n_original=len(data)-1,initial=initial,dynamic=100-initial,
              selection=source,stream_sha=seed,input_sha=sha(b),output_sha=sha(txt))
    return txt,meta
def generate(args):
    ev,h=event(args.project)
    root=args.out.resolve();records=[]
    frozen=HERE/'xtw18.json'
    expected=json.loads(frozen.read_bytes()) if frozen.is_file() else {}
    for idx in OFFICIAL:
        b=acquire(idx,root/'static')
        if expected:check(expected.get(str(idx))==sha(b),f"source changed: {idx}")
        txt,m=transform(idx,b,ev);keep(root/m['file'],txt);records.append(m)
        print(idx,m['static'],m['initial'],m['dynamic'],flush=True)
    check(len(set(r['parent'] for r in records))==len(records),'duplicate parents')
    keep(root/'sources.json',render_json(dict(event_v1_sha=h,seed=SEED,records=records)))
    keep(root/'xtw18.json',render_json({str(i):m['input_sha'] for i,m in zip(OFFICIAL,records)}))
    # Hold out 18 entire source parents. The four-day pilot includes the native
    # 100-customer instance and one random member in each smaller initial-size band.
    rng=random.Random(SEED)
    bands=[[r for r in records if r['initial']==0],
           [r for r in records if 0<r['initial']<=25],
           [r for r in records if 25<r['initial']<=40]]
    pilot=[rng.choice(g) for g in bands]+[records[0]]
    check([r['parent'] for r in pilot]==['xtw_n172','xtw_n120','xtw_n134','xtw_n101'],'pilot split changed')
    for fn,part in [('pilot',pilot),('reserve',[r for r in records if r not in pilot])]:
        buf=io.StringIO()
        w=csv.DictWriter(buf,fieldnames=['parent','file','source'],extrasaction='ignore',lineterminator='\n')
        w.writeheader();w.writerows(part)
        keep(root/(fn+'.csv'),buf.getvalue().encode())
    print("Prepared static-to-dynamic inputs only:",root/'reserve.csv')
if __name__=='__main__':
    pa=argparse.ArgumentParser(description=__doc__)
    pa.add_argument('--project',type=Path,default=HERE.parents[3])
    pa.add_argument('--out',type=Path,required=True)
    generate(pa.parse_args())

