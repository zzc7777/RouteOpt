"""Imitate actual pricing decisions as edits to old ordered lists.

Graphs and targets are disjoint by mother. A stage carries one unit of
label mass across the parent/action alternatives; a deletion additionally
supervises two pointers on its own order. No future label goes into z.
"""
from common27 import *
import argparse
import time
import numpy as np
import torch
from torch import nn
import policy27,label27


def add(x,group,count):
    return x.new_zeros((count,x.shape[1])).index_add_(0,group,x)


def centered(x,group,count):
    top=x.new_full((count,x.shape[1]),-torch.inf)
    top.scatter_reduce_(0,group[:,None].expand_as(x),x.detach(),'amax')
    return x-top[group]


def logprob(x,group,count):
    z=centered(x,group,count)
    return z-add(z.exp(),group,count).log()[group]


class Editor(nn.Module):
    def __init__(self):
        super().__init__()
        self.local=nn.Linear(F,H)
        self.query=nn.Linear(H,2,bias=False)
        self.joint=nn.Linear(3*H,H)
        self.head=nn.Linear(H,D)

    def forward(self,z,p,u,m,n):
        h=self.local(z).relu()
        q=self.query(h)
        def message(t,g,k):
            a=centered(t,g,k).clamp(min=-30.).exp()
            return (add(a*h,g,k)/add(a,g,k))[g]
        v=torch.cat([h,message(q[:,:1],p,m),message(q[:,1:],u,n)],1)
        return self.head(self.joint(v).relu())


def pack(items,z,y):
    lens,p,u=policy27.groups(items)
    m=len(lens)
    row,op,l,r=y[:,:4].astype(np.int64).T
    w=y[:,4]
    targets=np.zeros((m,4),np.float32)
    np.add.at(targets,(row,op),w)
    mask=op>=2
    req((l[~mask]==-1).all() and (r[~mask]==-1).all()and
        (l[mask]>=0).all() and (l[mask]<=r[mask]).all() and
        (r[mask]<lens[row[mask]]).all()and
        (lens[row]-np.where(mask,r-l+1,0)+op%2>=2).all(),'invalid target range')
    points=np.zeros((len(z),4),np.float32)
    start=np.cumsum(lens)-lens
    for b,where in enumerate([l,r]):
        np.add.at(points,(start[row[mask]]+where[mask],(op[mask]-2)*2+b),w[mask])
    return z,p,u,lens,targets,points


def combine(rows,device):
    fields=[[]for _ in range(7)]
    m=n=0
    for i,(z,p,u,lens,t,b) in enumerate(rows):
        for a,v in zip(fields,(z,p+m,u+n,lens,t,b,np.full(len(lens),i,dtype=np.int64))):
            a.append(v)
        m+=len(lens)
        n+=int(u.max())+1
    z,p,u,lens,t,b,i=(torch.as_tensor(np.concatenate(vals),device=device) for vals in fields)
    illegal=lens[:,None]<torch.tensor([2,1,3,2],device=device)
    return (z,p,u,m,n),lens,t,b,i,illegal,len(rows)


def losses(net,batch):
    inputs,lens,t,b,i,illegal,count=batch
    v=net(*inputs)
    _,p,u,m,n=inputs
    action=add(v[:,:4],p,m)/lens[:,None]
    action=action.masked_fill(illegal,-1e15)
    al=logprob(action.reshape(-1,1),i.repeat_interleave(4),count).reshape_as(action)
    ptr=logprob(v[:,4:],p,m)
    return torch.stack((-(al*t).sum(),-(ptr*b).sum(),(al.exp()[:,2:]).sum(),
                        ((action.argmax(1)>=2)*1.).sum())),count


def data(labels,device):
    mothers=[set(),set()]
    blocks=[[],[]]
    sample=None
    for parent,key,x,items,z,y in label27.cases(labels):
        k=int(parent in INNER)
        req(pr.SPLIT[parent]=='train','training partition')
        mothers[k].add(parent)
        blocks[k].append(pack(items,z,y))
        if k and (not sample or len(sample[1])<min(10000,len(z))):sample=(items,z)
    req(mothers[1] and mothers[1]<=INNER and mothers[0] and
        not mothers[0]&INNER and sample is not None,'mother leak')
    batches=[[],[]]
    for k,rows in enumerate(blocks):
        np.random.default_rng(27+k).shuffle(rows)
        bucket=[]
        total=0
        for row in rows:
            bucket.append(row)
            total+=len(row[0])
            if len(bucket)>=10 or total>=60000:
                batches[k].append(combine(bucket,device))
                bucket=[];total=0
        if bucket:batches[k].append(combine(bucket,device))
    return batches,mothers,sample


def serialize(net):
    w=np.concatenate([w.detach().cpu().numpy().reshape(-1)for w in net.parameters()])
    return (HEADER+'\n'+' '.join(format(t,'.9g')for t in w)+'\n').encode('ascii')


@torch.no_grad()
def check(net,sample,device):
    raw=serialize(net)
    items,z=sample
    shape,p,u=policy27.groups(items)
    y=net(*(torch.as_tensor(a,device=device)for a in (z,p,u)),len(shape),int(u.max())+1)
    a=y.cpu().numpy()
    ref=policy27.predict(policy27.params(raw),items,z)
    req(np.isfinite(a).all() and np.allclose(a,ref,rtol=2e-4,atol=2e-4),'export mismatch')
    return raw,float(np.abs(a-ref).max())


def run(args):
    setup()
    torch.set_num_threads(2)
    torch.manual_seed(args.seed)
    torch.use_deterministic_algorithms(True)
    torch.backends.cuda.matmul.allow_tf32=False
    np.random.seed(args.seed)
    p=storage('models',args.name)
    p.mkdir(exist_ok=True,parents=True)
    req(not (p/'fit.json').exists()and not (p/'policy.txt').exists(),'existing model')
    src=policy27.source(args.labels)
    device=args.device
    start=time.perf_counter()
    (train,val),mothers,sample=data(args.labels,device)
    net=Editor().to(device)
    opt=torch.optim.AdamW(net.parameters(),lr=0.003)
    print('Graphs',sum(t[-1]for t in train),sum(t[-1]for t in val),
          'parents',list(map(len,mothers)),'batches',len(train),len(val),flush=True)
    def epoch(batches,update):
        net.train(update)
        sums=torch.zeros(4,device=device)
        count=actions=0
        with torch.set_grad_enabled(update):
            for batch in batches:
                if update:opt.zero_grad(set_to_none=True)
                part,k=losses(net,batch)
                if update:
                    (part[:2].sum()/k).backward()
                    torch.nn.utils.clip_grad_norm_(net.parameters(),2.,error_if_nonfinite=True)
                    opt.step()
                sums+=part.detach()
                count+=k
                actions+=batch[0][3]
        row=(sums/count).cpu().tolist()
        row[3]*=count/actions
        return row
    best=None
    history=[]
    for k in range(1,args.epochs+1):
        np.random.shuffle(train)
        a=epoch(train,True)
        b=epoch(val,False)
        value=sum(b[:2])
        if best is None or value<best[0]-1e-5:
            best=value,k,{n:t.detach().clone()for n,t in net.state_dict().items()}
        history.append(dict(epoch=k,fit=a,inner=b))
        if k==1 or k%5==0:
            print(k,round(sum(a[:2]),5),round(value,5),'inner',np.round(b,4),
                  'best',best[1],round(time.perf_counter()-start,1),'s',flush=True)
        if k-best[1]>=10:break
    net.load_state_dict(best[2])
    raw,delta=check(net,sample,device)
    req(src==policy27.source(args.labels),'inputs changed')
    info=dict(**vars(args),source=src,fit=sorted(mothers[0]),inner=sorted(mothers[1]),
              optimal=best[1],value=best[0],file=f.digest(raw),trace=history,check=delta,
              device_type=torch.cuda.get_device_name()if device=='cuda'else 'cpu',
              torch_version=str(torch.__version__),seconds=time.perf_counter()-start)
    f.publish(p/'policy.txt',raw)
    f.publish(p/'fit.json',f.encoded(info))
    policy27.check(args.name)
    print('Best',info['optimal'],info['value'],'export',delta,info['file'],'seconds',info['seconds'])


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('name')
    ap.add_argument('--labels',default='demo1')
    ap.add_argument('--epochs',type=int,default=55)
    ap.add_argument('--seed',type=int,default=27)
    ap.add_argument('--device',choices=['cuda','cpu'],default='cuda')
    args=ap.parse_args()
    setup()
    with f.exclusive(OUT):run(args)
