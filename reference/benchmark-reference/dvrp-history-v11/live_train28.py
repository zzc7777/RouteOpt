"""Causal node classification, with one graph for each observed root price."""
from common28 import *
import numpy as np
import argparse
import time
import policy27


def identity(data):
    return dict(src=source(['live_train28.py','common28.py','../dvrp-history-v10/learn27.py',
                           '../dvrp-history-v10/policy27.py']),
                labels=f.sha(storage('graphs',data)/'done.json'))


def check(name):
    dest = storage('mask',name)
    info = f.read(dest/'fit.json')
    req(info['name']==name and info['file']==f.sha(dest/'policy.txt') and
        info['identity']==identity(info['data']) and set(info['inner'])==INNER and
        len(info['fit'])==17 and not set(info['fit'])&INNER and
        all(pr.SPLIT[t]=='train'for t in info['fit']+info['inner']),'mask identity')
    return dest/'policy.txt'


def combine(batch,device):
    m = n = 0
    fields = [[]for i in range(5)]
    for z,order,node,y,weight in batch:
        for target,x in zip(fields,(z,order+m,node+n,y,weight)):
            target.append(x)
        m += int(order[-1])+1
        n += int(node.max())+1
    z,order,node,y,w = [torch.as_tensor(np.concatenate(field),device=device)for field in fields]
    return ((z,order,node,m,n),y,w,len(batch))


def load(args):
    root = storage('graphs',args.data)
    info = f.read(root/'done.json')
    req(info['cases']==f.sha(root/'cases.json') and
        info['source']['scripts']==source(info['source']['scripts']),'graph source')
    families = [set(),set()]
    splits = [[],[]]
    sample = None
    for parent,key,sig,x,_ in f.read(root/'cases.json'):
        req(pr.SPLIT[parent]=='train','wrong parents')
        if key not in info['files']:
            continue
        file = root/(pr.checked(key)+'.npz')
        req(f.sha(file)==info['files'][key],'changed masks')
        with np.load(file,allow_pickle=False) as a:
            seq,off = a['seq'],a['off']
            items = [(0,p,0,tuple(seq[s:t])) for p,(s,t) in enumerate(zip(off,off[1:]))]
            lens,order,node = policy27.groups(items)
            weight = (1./(len(items)*lens[order])).astype(np.float32)
            k = int(parent in INNER)
            families[k].add(parent)
            for z,y in zip(a['z'],a[args.target],strict=True):
                req(z.shape==(len(y),36) and np.isfinite(z).all() and np.max(y)<=1,
                    'not a decision mask')
                splits[k].append((z,order,node,y.astype(np.float32),weight))
                if k and (sample is None or len(sample[1])<len(z)):
                    sample = items,z
    req(len(families[0])==17 and families[1]==INNER and
        sum(map(len,splits))==info['graphs'],'wrong split')
    groups = [[],[]]
    for k,rows in enumerate(splits):
        np.random.default_rng(281+k).shuffle(rows)
        for i in range(0,len(rows),48):
            groups[k].append(combine(rows[i:i+48],args.device))
        print('graphs',k,len(rows),'visits',sum(len(r[0]) for r in rows))
    return groups,families,sample


def run(args):
    start = time.perf_counter()
    torch.manual_seed(args.seed)
    torch.set_num_threads(2)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.use_deterministic_algorithms(True)
    np.random.seed(args.seed)
    dest = storage('mask',args.name)
    req(not (dest/'fit.json').exists(),'already fitted')
    inputs = identity(args.data)
    (train,valid),families,sample = load(args)
    net = learn27.Editor().to(args.device)
    opt = torch.optim.AdamW(net.parameters(),lr=.004)
    def epoch(batches,fit):
        net.train(fit)
        acc = torch.zeros(4,device=args.device)
        count = 0
        with torch.set_grad_enabled(fit):
            for graph,y,w,n in batches:
                if fit:opt.zero_grad(set_to_none=True)
                logits = net(*graph)[:,0]
                loss = (binary_cross_entropy_with_logits(logits,y,reduction='none')*w).sum()
                if fit:
                    (loss/n).backward()
                    torch.nn.utils.clip_grad_norm_(net.parameters(),2.,error_if_nonfinite=True)
                    opt.step()
                with torch.no_grad():
                    mask = logits>=0.
                    mismatch = learn27.add((mask!=y)[:,None].float(),graph[1],graph[3])[:,0]
                    exact = (mismatch[graph[1]]==0)
                    acc += torch.stack((loss.detach(),(w*(mask==y)).sum(),(w*exact).sum(),
                                        (w*y).sum()))
                count += n
        return (acc/count).tolist()
    best = None
    curve = []
    for i in range(1,args.epochs+1):
        np.random.shuffle(train)
        fit,inner = epoch(train,True),epoch(valid,False)
        curve.append(dict(epoch=i,fit=fit,inner=inner))
        if best is None or inner[0]<best[0]-1.e-5:
            best = inner[0],i,{k:v.detach().clone() for k,v in net.state_dict().items()}
        if i==1 or i%10==0:print(i,'inner',np.round(inner,5),'chosen',best[1],flush=True)
        if i-best[1]>=8:break
    net.load_state_dict(best[2])
    raw,delta = learn27.check(net,sample,args.device)
    req(inputs==identity(args.data),'training dependencies changed')
    info = dict(**vars(args),file=f.digest(raw),identity=inputs,fit=sorted(families[0]),
              inner=sorted(families[1]),curve=curve,chosen=best[1],error=delta,torch=str(torch.__version__),
              device_type=torch.cuda.get_device_name() if args.device=='cuda' else 'cpu',
              seconds=time.perf_counter()-start)
    dest.mkdir(parents=True,exist_ok=True)
    f.publish(dest/'policy.txt',raw)
    f.publish(dest/'fit.json',f.encoded(info))
    check(args.name)
    print('selected',best[1],curve[best[1]-1]['inner'],'forward difference',delta,info['seconds'])


if __name__=='__main__':
    import torch,learn27
    from torch.nn.functional import binary_cross_entropy_with_logits
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('name')
    ap.add_argument('--data',default='full1')
    ap.add_argument('--target',choices=['smooth','pure'],default='smooth')
    ap.add_argument('--seed',type=int,default=282)
    ap.add_argument('--epochs',type=int,default=50)
    ap.add_argument('--device',choices=['cpu','cuda'],default='cuda')
    a = ap.parse_args()
    setup()
    with f.exclusive(OUT):
        run(a)
