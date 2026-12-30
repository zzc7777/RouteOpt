"""Reconstruct a training-only pack or fit its two scoring models.

The compact solver needs only the exported weights. The large local traces
remain outside Git. Repacking validates graphs, weight hashes and parent IDs.
The training loop never opens validation or external solver outcomes.
"""
import os
os.environ.setdefault('CUBLAS_WORKSPACE_CONFIG',':4096:8')
os.environ.setdefault('MKL_NUM_THREADS','2')
os.environ.setdefault('OMP_NUM_THREADS','2')
import argparse, csv, hashlib, io, json, math, random, re, sys, time, zipfile
from pathlib import Path
from types import SimpleNamespace
import numpy as np

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]
BENCH=HERE.parents[1]
LAB=ROOT/'build/hp22'
STORE=ROOT/'output/history-memory-22'
DEFAULT=STORE/'process.zip'
SPLITS=BENCH/'dvrp-history-v1'
sys.path.insert(0,str(BENCH/'dvrp-history-v2/src'))

def sha(b):return hashlib.sha256(b).hexdigest()
def check(ok,why):
    if not ok:raise ValueError(why)
def read(p):return json.loads(p.read_bytes())
def save(p,content):
    p.parent.mkdir(parents=True,exist_ok=True)
    if p.is_file() and p.read_bytes()==content:return
    with p.open('xb') as h:h.write(content)
def parents():
    path=SPLITS/'parents.csv'
    digest=read(SPLITS/'protocol.json')['sha256_lf']['parents.csv']
    check(sha(path.read_bytes().replace(b'\r\n',b'\n'))==digest,'parent split')
    with path.open(encoding='utf8',newline='') as h:
        return {r['parent'] for r in csv.DictReader(h) if r['split']=='train'}
def packed(path=DEFAULT):
    manifest=LAB/'active/manifest.json'
    check(sha(manifest.read_bytes())=='322924334a30279a7fecd7a8eb6b3d3df4700a1dceef132163aaf8e3e4e8d467',
          'previous training labels')
    data={r['block']:r for r in read(manifest)}
    allowed=parents()
    targets=read(LAB/'arcs/manifest.json')
    kept=[]
    if path.exists():raise FileExistsError(path)
    path.parent.mkdir(parents=True,exist_ok=True)
    scratch=path.with_suffix('.tmp')
    def write(out,name,b):
        entry=zipfile.ZipInfo(name,date_time=(2026,12,30,0,0,0))
        entry.compress_type=zipfile.ZIP_DEFLATED
        out.writestr(entry,b)
    with zipfile.ZipFile(scratch,'x') as out:
        for info in targets:
            key=info['block'];p=info['parent'];a=data[key]
            check(re.fullmatch('[a-z0-9_]+',key) and p in allowed and info['split']=='train'
                  and key.split('_')[0]==p==a['parent'] and a['input']==info['input'],'split')
            features=(LAB/'arcs'/key/info['folder']/'edges22.txt').read_bytes()
            label=(LAB/'active'/key/a['folder']/'weight.txt').read_bytes()
            check(sha(features)==info['features']==a['features'] and sha(label)==a['weight'],'training hashes')
            write(out,key+'/edges',features);write(out,key+'/target',label)
            kept.append({k:a[k] for k in ['block','parent','input','weight','features','fallback']})
        check(len(set(r['block'] for r in kept))==len(kept)==512,'training length')
        write(out,'index.json',json.dumps(kept,sort_keys=True).encode())
    scratch.rename(path)
    print(path,sha(path.read_bytes()))

def load(path):
    import fit18
    allowed=parents()
    hold=set(fit18.DEFAULT_HOLDOUT.split(','))
    train=[];internal=[]
    check(sha(path.read_bytes())==PACK_SHA,'use the published training file')
    with zipfile.ZipFile(path) as data:
        for r in json.loads(data.read('index.json')):
            key,p=r['block'],r['parent']
            check(p in allowed and p==key.split('_')[0],'train parents only')
            x=data.read(key+'/edges');z=data.read(key+'/target')
            check(sha(x)==r['features'] and sha(z)==r['weight'],'stage altered')
            a=np.loadtxt(io.BytesIO(x),dtype=np.float32,ndmin=2)
            y=np.loadtxt(io.BytesIO(z),dtype=np.float64,ndmin=1)
            check(a.shape==(len(y),46) and y.sum()>0 and np.isfinite(a).all() and np.min(y)>=0,'bad graphs')
            g=fit18.Group.make(key,p,np.ascontiguousarray(a[:,4:]),y/y.sum(),y,1.,a[:,2:4].astype(np.int64))
            # Keep directed local arc endpoints for the optional path objective.
            g.local_ids=np.stack((a[:,2]-1,-a[:,3]),axis=1).astype(np.int64)
            (internal if p in hold else train).append(g)
    check((len(train),len(internal))==(326,186),'training contract')
    return train,internal

def fit(path,masked,seed,device,route=False):
    import torch
    import fit18
    if device=='auto':device='cuda' if torch.cuda.is_available() else 'cpu'
    torch.set_num_threads(2)
    random.seed(seed);np.random.seed(seed);torch.manual_seed(seed)
    torch.backends.cuda.matmul.allow_tf32=False
    torch.backends.cudnn.allow_tf32=False
    torch.use_deterministic_algorithms(True)
    train,valid=load(path)
    args=SimpleNamespace(device=device,batch_size=24,row_share=.85)
    net=fit18.RouteAttention(42)
    net.normalize(train)
    if masked:
        net.mu[:12]=0.
        net.scale[:12]=0.
    net.to(device)
    parts=fit18.batches(train,args);test=fit18.batches(valid,args)
    if route:
        import pathloss
        pathloss.attach(parts,test,path,STORE/'routes.zip',device)
    opt=torch.optim.AdamW(net.parameters(),lr=.006,weight_decay=.002)
    @torch.no_grad()
    def metric(model):
        model.eval()
        ce=penalty=0.
        for z in test:
            s=model(z)
            ce+=float(fit18.loss(s,z,args.row_share))*z['nstates']
            if route:penalty+=float(pathloss.surrogate(s,z['path'])[0])*z['nstates']
        return ce/len(valid)+penalty/len(valid)
    best=(math.inf,-1,None)
    for epoch in range(55):
        net.train()
        opt.param_groups[0]['lr']=.006*(.15+.425*(1+math.cos(math.pi*epoch/55)))
        random.shuffle(parts)
        for b in parts:
            opt.zero_grad(set_to_none=True)
            s=net(b)
            if route:
                # Preserve the original autograd construction order. The two
                # losses share scores and reduction order matters at ties.
                term,_=pathloss.surrogate(s,b['path'])
                loss=fit18.loss(s,b,args.row_share)+term
            else:
                loss=fit18.loss(s,b,args.row_share)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(net.parameters(),2.)
            opt.step()
        score=metric(net)
        if score<best[0]:best=score,epoch+1,net.encode()
    check(abs(metric(fit18.RouteAttention.decode(best[2]).to(device))-best[0])<1e-5,'export')
    key='staticactive' if masked else 'activity'
    if route:key='reachcurrent' if masked else 'reachfull'
    dest=ROOT/'build/hp22-retrained'/str(seed)/device/(key+'.txt')
    save(dest,best[2])
    original=HERE/'models'/(key+'.txt')
    print(key,'model',sha(best[2]),'internal',best[0],'epoch',best[1],
          'matches delivered weights',original.read_bytes()==best[2] if original.is_file() else None)
    record=dict(device=device,seed=seed,masked=masked,epoch=best[1],
            torch=torch.__version__,model=sha(best[2]),pack=PACK_SHA,loss=best[0])
    if route:record['routes']=pathloss.PACK_SHA
    save(dest.with_suffix('.json'),json.dumps(record,sort_keys=True).encode())

PACK_SHA='7701c373d486c766b2af60c82dfbc5b974b0003ca50b40a1f5c4be1f9f4f0bfa'
if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('task',choices=('pack','current','history','both','pack-routes','routes'))
    cli.add_argument('--data',type=Path,default=DEFAULT)
    cli.add_argument('--device',choices=['cpu','cuda','auto'],default='auto')
    cli.add_argument('--seed',type=int,default=1222)
    a=cli.parse_args()
    if a.task=='pack':packed(a.data)
    elif a.task=='pack-routes':
        import pathloss
        check(sha(a.data.read_bytes())==PACK_SHA,'wrong training pack')
        pathloss.pack(LAB/'gated20',STORE/'routes.zip',a.data)
    else:
        for masked in ((False,True) if a.task in ('both','routes') else [a.task=='current']):
            fit(a.data,masked,a.seed,a.device,a.task=='routes')
