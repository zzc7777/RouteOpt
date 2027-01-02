"""A single dynamic graph-attention model for the old-plan adjustment.

Input graph = retained old orders, dispatch and the one disclosed event.
Row outputs modify construction values. They are never used in a proof.
No client coordinates or static route labels beyond the observed stage.
"""
import os
for var in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS'):
    os.environ[var]='1'
os.environ['CUBLAS_WORKSPACE_CONFIG']=':4096:8'
import argparse
import random
import time
from collections import Counter
from exporter26 import read,home,F,E
from credit26 import HERE,OUT,f,pr,np,req,INNER,data_dir

H,DEPTH=16,2
HEADER=f'REPAIR26 {F} {E} {H} {DEPTH}'
SHAPES=[(H,F),(H,)]+[(H,H),(H,H),(E,),(H,H*2),(H,)]*DEPTH+[(H,),(1,)]


def root(name):
    req(name.isalnum()and name.isascii(),'bad model name')
    p=OUT/'models'/name
    req(p.resolve()==p,'unexpected redirection')
    return p


def net_numpy(path):
    header,*rows=path.read_text('ascii').splitlines()
    req(header==HEADER and len(rows)==len(SHAPES),'invalid architecture')
    params=[np.fromstring(a,dtype=np.float32,sep=' ').reshape(d) for a,d in zip(rows,SHAPES,strict=True)]
    req(all(np.isfinite(v).all()for v in params),'nonfinite parameters')
    def predict(x,e,mask):
        w,b=params[:2]
        h=np.maximum(0,x@w.T+b)
        for j in range(DEPTH):
            t=2+j*5
            q,k,edge,joint,bias=params[t:t+5]
            scores=(h@q.T)@(h@k.T).T/np.sqrt(np.float32(H))+e@edge
            scores=np.where(mask,scores,-1.e8)
            weights=np.exp(scores-scores.max(axis=1,keepdims=True))
            weights/=weights.sum(axis=1,keepdims=True)
            seen=weights@h
            h=np.maximum(0,np.concatenate((h,seen),1)@joint.T+bias)
        out=h@params[-2]+params[-1][0]
        req(np.isfinite(out).all(),'nonfinite output')
        return out
    return predict


def graph_data(name,target):
    raw,labels,graph=read(name)
    x,e,mask,u,sizes=(graph[t]for t in ('x','e','mask','unit','sizes'))
    ok=np.arange(x.shape[1])[None,:]<sizes[:,None]
    y=np.zeros(x.shape[:2],np.float32)
    for i,r in enumerate(labels):
        y[i,:sizes[i]]=(np.array(r[target])-r['reference'])/u[i]
    req(np.isfinite(y).all()and np.isfinite(u).all(),'invalid training signal')
    inner=np.asarray([r['inner'] for r in labels])
    mother=np.asarray([r['parent'] for r in labels])
    req(set(mother[inner])==INNER and set(mother[inner]).isdisjoint(set(mother[~inner])) and
        all(pr.SPLIT[p]=='train'for p in mother),'parent leakage')
    w=np.zeros(len(y),np.float32)
    for part in (inner,~inner):
        count=Counter(mother[part])
        w[part]=[part.sum()/len(count)/count[p] for p in mother[part]]
    return labels,dict(x=x,e=e,mask=mask.astype(bool),ok=ok,y=y,weight=w),inner,u,sizes


def fit(name,dataset,target,seed,epochs,device):
    import torch
    from torch import nn
    torch.use_deterministic_algorithms(True)
    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32=False
    if device=='cuda':req(torch.cuda.is_available(),'no training device')
    start=time.perf_counter()
    random.seed(seed);np.random.seed(seed);torch.manual_seed(seed)
    labels,arr,inner,u,sizes=graph_data(dataset,target)
    out=root(name)
    req(not out.exists(),'model already exists')
    class Layer(nn.Module):
        def __init__(self):
            super().__init__()
            self.query=nn.Linear(H,H,bias=False)
            self.key=nn.Linear(H,H,bias=False)
            self.edge=nn.Linear(E,1,bias=False)
            self.mix=nn.Linear(2*H,H)
        def forward(self,h,e,a):
            w=torch.bmm(self.query(h),self.key(h).transpose(1,2))*(H**-.5)+self.edge(e).squeeze(-1)
            # Empty padding rows never contribute to messages or loss.
            alpha=w.masked_fill(~a,-1.e8).softmax(-1)
            return self.mix(torch.cat([h,torch.bmm(alpha,h)],2)).relu()
    class Policy(nn.Module):
        def __init__(self):
            super().__init__()
            self.h=nn.Linear(F,H)
            self.layers=nn.ModuleList(Layer()for _ in range(DEPTH))
            self.out=nn.Linear(H,1)
        def forward(self,x,e,a):
            h=self.h(x).relu()
            for g in self.layers:h=g(h,e,a)
            return self.out(h).squeeze(-1)
    model=Policy().to(device)
    opt=torch.optim.AdamW(model.parameters(),lr=.003,weight_decay=.001)
    def chunks(which):
        ids=sorted(np.flatnonzero(which).tolist(),key=lambda j:sizes[j])
        result=[]
        for i in range(0,len(ids),16):
            sel=ids[i:i+16];m=max(sizes[sel])
            data=[]
            for k in ('x','e','mask','ok','y','weight'):
                a=arr[k][sel]
                if k in ('e','mask'):a=a[:,:m,:m]
                elif k!='weight':a=a[:,:m]
                data.append(torch.from_numpy(a).to(device))
            result.append((sel,data))
        return result
    train=chunks(~inner);valid=chunks(inner)
    def loss(row,base=False):
        x,e,a,ok,y,w=row
        err=y if base else y-model(x,e,a)
        return w*(err.square()*ok).sum(1)/ok.sum(1)
    def metric(rows,base=False):
        with torch.no_grad():return float(torch.cat([loss(data,base)for _,data in rows]).mean())
    zero=metric(valid,True)
    best=info=None
    for epoch in range(1,epochs+1):
        random.shuffle(train)
        model.train()
        for _,data in train:
            opt.zero_grad(set_to_none=True)
            loss(data).mean().backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(),2.)
            opt.step()
        model.eval()
        score=metric(valid)
        if best is None or score<best-1.e-8:
            best=score
            info=(epoch,{k:v.detach().clone()for k,v in model.state_dict().items()})
        if epoch-info[0]>=20:break
    req(np.isfinite(best)and zero>0,'nonfinite training')
    at,state=info
    model.load_state_dict(state);model.eval()
    params=[p.detach().cpu().numpy().ravel()for p in model.parameters()]
    req(len(params)==len(SHAPES)and all(v.size==np.prod(shape)for v,shape in zip(params,SHAPES)),
        'parameter export layout')
    out.mkdir(parents=True)
    weights=out/'value26.txt'
    text=HEADER+'\n'+''.join(' '.join(format(float(v),'.9g')for v in p)+'\n'for p in params)
    weights.write_bytes(text.encode('ascii'))
    # Check deployed NumPy equivalent on every graph, including held-out
    # training parents. No validation case participates in a gradient.
    net=net_numpy(weights)
    largest=0.;ref=Counter();dev=Counter()
    with torch.no_grad():
        for ids,(x,e,a,ok,y,w) in train+valid:
            pred=model(x,e,a).cpu().numpy()
            for j,i in enumerate(ids):
                n=sizes[i]
                live=net(arr['x'][i,:n],arr['e'][i,:n,:n],arr['mask'][i,:n,:n])
                largest=max(largest,float(abs(pred[j,:n]-live).max()))
                if inner[i]:
                    r=labels[i]['parent']
                    ref[r]+=float((arr['y'][i,:n]**2).mean())
                    dev[r]+=float(((arr['y'][i,:n]-live)**2).mean())
    req(largest<5.e-5,'export mismatch')
    improvement={m:(1-dev[m]/v if v>0 else None)for m,v in ref.items()}
    meta=dict(name=name,dataset=dataset,target=target,seed=seed,max_epochs=epochs,epoch=at,
              loss=best,reference=zero,loss_gain=1.-best/zero,by_parent=improvement,
              export_error=largest,n_train=int((~inner).sum()),n_valid=int(inner.sum()),inner=sorted(INNER),
              fit_parents=sorted({x['parent']for x in labels if not x['inner']}),
              labels=f.sha(data_dir(dataset)/'done.json'),graph=f.sha(home(dataset)/'done.json'),
              source=f.sha(HERE/'learn26.py'),model=f.sha(weights),device=device,torch=torch.__version__)
    (out/'fit.json').write_bytes(f.encoded(meta))
    print('Training only',meta,'seconds',round(time.perf_counter()-start,2))
    return meta

def audit(name):
    import bank26
    p=root(name)
    m=f.read(p/'fit.json')
    raw,y,d=read(m['dataset'])
    req(m['name']==name and m['model']==f.sha(p/'value26.txt') and
        m['labels']==f.sha(data_dir(m['dataset'])/'done.json') and
        m['graph']==f.sha(home(m['dataset'])/'done.json') and m['source']==f.sha(HERE/'learn26.py'),
        'model provenance')
    pred=net_numpy(p/'value26.txt')
    by={r['key']:i for i,r in enumerate(y)if r['inner']}
    def policies(b,v):
        i=by[b['key']];n=d['sizes'][i]
        req(y[i]==b,'different sample')
        delta=d['unit'][i]*pred(d['x'][i,:n],d['e'][i,:n,:n],d['mask'][i,:n,:n])
        return dict(net=v+delta,guide=v+.9*delta)
    return bank26.run(m['dataset'],policies)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('fit','audit'))
    cli.add_argument('name')
    cli.add_argument('--dataset',default='start')
    cli.add_argument('--target',choices=('projected','closed'),default='projected')
    cli.add_argument('--seed',type=int,default=2601)
    cli.add_argument('--epochs',type=int,default=120)
    cli.add_argument('--device',choices=('cpu','cuda'),default='cuda')
    a=cli.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    if a.action=='fit':fit(a.name,a.dataset,a.target,a.seed,a.epochs,a.device)
    else:audit(a.name)
