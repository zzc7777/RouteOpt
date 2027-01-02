"""A single action policy, trained before and after current LP prices exist.

Unpriced and priced training batches alternate in roughly equal numbers.
Empty per-price targets are skipped. The current customer-value signal enters
the last hidden layer only, so the historical graph can be cached exactly.
"""
from common27 import *
import argparse
import time
import numpy as np
import torch
from torch import nn
import live_policy27 as lp
import live_labels27
import learn27 as base
import label27,policy27
from credit26 import locate


class Actor(base.Editor):
    def __init__(self):
        super().__init__()
        self.feedback=nn.Linear(lp.K,H,bias=False)

    def forward(self,z,p,u,m,n):
        x=z[:,:F]
        h=self.local(x).relu()
        q=self.query(h)
        def message(t,g,k):
            a=base.centered(t,g,k).clamp(min=-30.).exp()
            return (base.add(a*h,g,k)/base.add(a,g,k))[g]
        v=torch.cat([h,message(q[:,:1],p,m),message(q[:,1:],u,n)],1)
        return self.head((self.joint(v)+self.feedback(z[:,F:])).relu())


def load_batches(args):
    meta,y0=label27.read(args.initial)
    req(meta['kind']=='advantage','initial supervision')
    rows=[[],[],[],[]]
    mothers=[set(),set()]
    chosen=None
    off=0
    for (key,m,t),(case,items,z,frames)in zip(meta['sizes'],live_labels27.load(args.dataset),strict=True):
        parent,k,sig,x,sha=case
        req(key==k and m==len(items)and pr.SPLIT[parent]=='train','inconsistent library')
        idx=int(parent in INNER)
        mothers[idx].add(parent)
        scale=lp.volume(locate(case)[0])
        lens,order,_=policy27.groups(items)
        # Paired masks. The retrospective fourth quote is diagnostic only.
        obs=[(None,y0[off:off+t]),*((price,y)for j,price,y in frames if j<3)]
        off+=t
        req(len(obs)==4 and [i for i,_,_ in frames[:3]]==[0,1,2],'price sequence')
        for j,(y,target)in enumerate(obs):
            if not len(target):continue
            dyn=lp.context(items,z,x,y,lens,order,scale)
            sample=np.hstack((z,dyn))
            batch=base.pack(items,sample,target)
            rows[2*idx+int(j>0)].append(batch)
            if idx and j and chosen is None and len(z)>2000:chosen=(items,sample)
    req(off==len(y0) and chosen and mothers[1]==INNER and not mothers[0]&INNER,'missing masks')
    packs=[[]for _ in rows]
    for i,group in enumerate(rows):
        np.random.default_rng(2700+i).shuffle(group)
        chunk=[];count=0
        for row in group:
            chunk.append(row)
            count+=len(row[0])
            if count>58000 or len(chunk)>=10:
                packs[i].append(base.combine(chunk,args.device))
                chunk=[];count=0
        if chunk:packs[i].append(base.combine(chunk,args.device))
        group.clear()
    return packs,mothers,chosen


def encoded(data,title):
    flat=np.concatenate([t.detach().cpu().numpy().reshape(-1)for t in data])
    return (title+'\n'+' '.join(format(x,'.9g')for x in flat)+'\n').encode('ascii')


@torch.no_grad()
def export(actor,sample,device):
    arrays=list(actor.parameters())
    raw=encoded(arrays[:-1],HEADER)
    adj=encoded(arrays[-1:],lp.DYN)
    spec=policy27.params(raw)
    pressure=lp.read_matrix(adj)
    items,z=sample
    lens,p,u=policy27.groups(items)
    fixed=lp.cached(spec,items,z[:,:F])
    delta=0.
    for zero in [False,True]:
        x=z.copy()
        if zero:x[:,F:]=0.
        v=actor(*(torch.as_tensor(a,device=device)for a in (x,p,u)),len(lens),int(u.max())+1)
        v=v.cpu().numpy()
        ref=lp.outputs(spec,pressure,fixed,x[:,F:])
        req(np.isfinite(v).all()and np.allclose(ref,v,rtol=2.e-4,atol=2.e-4),'actor mismatch')
        delta=max(delta,float(np.abs(v-ref).max()))
    return raw,adj,delta


def fit(args):
    torch.set_num_threads(2)
    torch.manual_seed(args.seed)
    torch.use_deterministic_algorithms(True)
    torch.backends.cuda.matmul.allow_tf32=False
    np.random.seed(args.seed)
    path=storage('actors',args.name)
    path.mkdir(parents=True,exist_ok=True)
    req(not list(path.iterdir()),'actor already created')
    source=lp.source(args.dataset,args.initial)
    start=time.perf_counter()
    (initial,live,vi,vl),mothers,sample=load_batches(args)
    print('Batches initial, quoted, initial val, quoted val',
          *(sum(b[-1]for b in group)for group in (initial,live,vi,vl)),
          'data seconds',time.perf_counter()-start,flush=True)
    actor=Actor().to(args.device)
    opt=torch.optim.AdamW(actor.parameters(),lr=.003)
    def evaluate(values,update=False):
        total=torch.zeros(2,device=args.device)
        n=0
        with torch.set_grad_enabled(update):
            for batch in values:
                if update:opt.zero_grad(set_to_none=True)
                v,count=base.losses(actor,batch)
                if update:
                    (v[:2].sum()/count).backward()
                    torch.nn.utils.clip_grad_norm_(actor.parameters(),2.,error_if_nonfinite=True)
                    opt.step()
                total+=v[:2].detach()
                n+=count
        return (total/n).cpu().tolist()
    history=[]
    best=None
    # Alternating thirds present all priced stages in three epochs.
    # Each epoch sees the unpriced stage once.
    for epoch in range(1,args.epochs+1):
        if epoch%3==1:np.random.shuffle(live)
        train=initial+live[(epoch-1)%3::3]
        np.random.shuffle(train)
        tr=evaluate(train,True)
        val0,val1=evaluate(vi),evaluate(vl)
        loss=.5*(sum(val0)+sum(val1))
        history.append(dict(epoch=epoch,train=tr,initial=val0,quoted=val1))
        if best is None or loss<best[0]-1.e-5:
            best=loss,epoch,{k:v.detach().clone()for k,v in actor.state_dict().items()}
        if epoch==1 or epoch%5==0:
            print(epoch,'fit, eval prior, eval live',round(sum(tr),4),round(sum(val0),4),
                round(sum(val1),4),'best',best[1],round(time.perf_counter()-start,1),'s',flush=True)
        if epoch>=best[1]+10:break
    actor.load_state_dict(best[2])
    raw,dyn,delta=export(actor,sample,args.device)
    req(source==lp.source(args.dataset,args.initial),'teacher changed')
    info=dict(**vars(args),source=source,parents=sorted(mothers[0]),inner=sorted(mothers[1]),
        optimal=best[1],value=best[0],network=f.digest(raw),pressure=f.digest(dyn),trace=history,
        delta=delta,device_name=torch.cuda.get_device_name()if args.device=='cuda'else 'cpu',
        torch_version=str(torch.__version__),seconds=time.perf_counter()-start)
    a,b=lp.files(args.name,False)
    f.publish(a,raw)
    f.publish(b,dyn)
    f.publish(path/'fit.json',f.encoded(info))
    lp.files(args.name)
    print('Chosen',best[:2],'check',delta,info['network'],info['pressure'],info['seconds'])


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name')
    p.add_argument('--dataset',default='clock1')
    p.add_argument('--initial',default='gap1')
    p.add_argument('--seed',type=int,default=27)
    p.add_argument('--epochs',type=int,default=55)
    p.add_argument('--device',choices=['cuda','cpu'],default='cuda')
    a=p.parse_args()
    setup()
    with f.exclusive(OUT):fit(a)
