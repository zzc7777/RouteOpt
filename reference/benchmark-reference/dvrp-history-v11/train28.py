"""Train an incidence GNN to incur little regret on valid, competing masks.

All supervision refers to the SAME historical order with the admission bit
fixed. The cost of missing a similarly useful edit is correspondingly small.
No rankings of constructed columns are learned or required in the solver.
"""
from common28 import *
import argparse
import time
import numpy as np
import torch
import learn27, policy27, export27
from learn27 import add, logprob


def choices(items, z, arrays, task):
    lengths,order,cust = policy27.groups(items)
    e,prior,u = (arrays[k] for k in ('edits','prior','u'))
    # Group trainable choices by the original order and admission bit.
    utility = u[:,1] if task=='gain' else u[:,2]
    p,b,i,j = e.astype(np.int64).T
    req((i<=j).all() and (j<lengths[p]).all() and
        (lengths[p]-j+i-1+b>=2).all() and (u[:,1]>=0).all(),'illegal interval')
    keys = p*2+b
    top = np.zeros(2*len(lengths),np.float32)
    low = np.full_like(top,np.inf)
    np.maximum.at(top,keys,utility)
    np.minimum.at(low,keys,utility)
    useful = (top-low>1.e-5)[keys]
    if not useful.any():
        return
    gkeys,groups = np.unique(keys[useful],return_inverse=True)
    idx = p[useful]
    start = (lengths.cumsum()-lengths)[idx]
    left,right = start+i[useful],start+j[useful]
    # Each informative stage has unit mass. Within a stage larger gains
    # matter more, without treating one anomalous dual as an exact teacher.
    weight = np.sqrt(top[gkeys])
    weight /= weight.sum()
    gain = utility[useful]/top[keys[useful]]
    return (z,order,cust,b[useful],left,right,groups.reshape(-1),
            (prior[useful]/float(arrays['scale'])).astype(np.float32),gain,weight)


def combine(rows, device):
    fields = [[]for _ in range(10)]
    m = n = groups = count = 0
    for z,p,c,b,l,r,g,prior,gain,w in rows:
        for f0,t in zip(fields,(z,p+m,c+n,b,l+count,r+count,g+groups,prior,gain,w)):
            f0.append(t)
        m += int(p[-1])+1
        n += int(c.max())+1
        groups += len(w)
        count += len(z)
    z,p,c,b,l,r,g,prior,u,w = [np.concatenate(v) for v in fields]
    size = r-l+1
    seg = np.repeat(np.arange(len(size),dtype=np.int64),size)
    visit = np.arange(len(seg),dtype=np.int64)+(l-(size.cumsum()-size))[seg]
    def T(z0):return torch.as_tensor(z0,device=device)
    return ((T(z),T(p),T(c),m,n),T(b),T(l),T(r),T(g),T(prior),T(u),T(w),
            T(seg),T(visit),len(rows))


def load(name, task, device):
    path = storage('targets',name)
    meta = f.read(path/'done.json')
    req(meta['source']['code']==source(meta['source']['code']) and
        meta['source']['cases']==f.sha(legacy.OUT/'graph/visits1/done.json'),'graph provenance')
    families = [set(),set()]
    splits = [[],[]]
    sample = None
    for case,items,z in export27.load('visits1'):
        parent,key = case[:2]
        file = path/(key+'.npz')
        req(pr.SPLIT[parent]=='train' and meta['files'][key]==f.sha(file),'bad target file')
        with np.load(file,allow_pickle=False)as a:
            result = choices(items,z,a,task)
        if not result:
            continue
        k = int(parent in INNER)
        splits[k].append(result)
        families[k].add(parent)
        if k and (sample is None or len(sample[1])<min(10000,len(z))):
            sample = items,z
    req(families[1]==INNER and len(families[0])==17 and not families[0]&INNER,'mother leak')
    batches = [[],[]]
    for k,rows in enumerate(splits):
        np.random.default_rng(28+k).shuffle(rows)
        group = []
        visits = 0
        for row in rows:
            group.append(row)
            visits += len(row[0])
            if len(group)>=18 or visits>=95000:
                batches[k].append(combine(group,device))
                visits = 0
                group = []
        if group:
            batches[k].append(combine(group,device))
        print('inner' if k else 'fit',len(rows),'stages',len(families[k]),'families',
              sum(len(t[-1])for t in rows),'instruction groups')
    return batches,families,sample


def maxima(s,g,ng):
    hi = s.new_full((ng,),-torch.inf)
    hi.scatter_reduce_(0,g,s,'amax')
    idx = torch.arange(len(g),device=g.device)
    ix = g.new_full((ng,),len(g))
    ix.scatter_reduce_(0,g,torch.where(s==hi[g],idx,len(g)),'amin')
    return ix


def loss(net,batch,kl):
    inputs,b,l,r,g,prior,u,w,seg,visit,count = batch
    y = net(*inputs).view(-1,2,4)
    # Old visits message both through their route and through shared
    # customers. The pair term cannot be folded into separate endpoints.
    joint = y[l,b,1]+y[r,b,2]+y[l,b,3]*y[r,b,3]
    effect = add(y[visit,b[seg],0,None],seg,len(g))[:,0]+joint
    score = prior+effect
    log = logprob(score[:,None],g,len(w))[:,0]
    anchor = logprob(prior[:,None],g,len(w))[:,0]
    mass = log.exp()*w[g]
    regret = (mass*(1.-u)).sum()
    divergence = (mass*(log-anchor)).sum()
    with torch.no_grad():
        pick = maxima(score.detach(),g,len(w))
        ref = maxima(prior,g,len(w))
        stats = torch.stack((regret.detach(),divergence.detach(),(u[pick]*w).sum(),
                             (u[ref]*w).sum(),((pick!=ref)*w).sum()))
    return (regret+kl*divergence)/count,stats,count


def run(a):
    torch.manual_seed(a.seed)
    np.random.seed(a.seed)
    torch.set_num_threads(2)
    torch.use_deterministic_algorithms(True)
    torch.backends.cuda.matmul.allow_tf32 = False
    dest = storage('models',a.name)
    req(not (dest/'fit.json').exists(),'refuse to overwrite a fitted model')
    start = time.perf_counter()
    src = source(['train28.py','targets28.py','common28.py',
                  '../dvrp-history-v10/learn27.py','../dvrp-history-v10/policy27.py'])
    sha = f.sha(storage('targets',a.data)/'done.json')
    (train,valid),families,sample = load(a.data,a.task,a.device)
    net = learn27.Editor().to(a.device)
    opt = torch.optim.AdamW(net.parameters(),lr=.003)
    def loop(batches,update):
        net.train(update)
        acc = torch.zeros(5,device=a.device)
        n = 0
        with torch.set_grad_enabled(update):
            for batch in batches:
                if update:
                    opt.zero_grad(set_to_none=True)
                value,stats,k = loss(net,batch,a.penalty)
                if update:
                    value.backward()
                    torch.nn.utils.clip_grad_norm_(net.parameters(),2.,error_if_nonfinite=True)
                    opt.step()
                acc += stats
                n += k
        return (acc/n).tolist()
    history = []
    best = None
    for epoch in range(1,a.epochs+1):
        np.random.shuffle(train)
        fit = loop(train,True)
        row = loop(valid,False)
        history.append(dict(epoch=epoch,fit=fit,inner=row))
        # Inner set only. The realized decision is evaluated at the argmax.
        if best is None or row[2]>best[0]+1.e-5:
            best = row[2],epoch,{k:w.detach().clone() for k,w in net.state_dict().items()}
        if epoch==1 or epoch%5==0:
            print('epoch',epoch,'conditional inner',np.round(row,5),'best',best[1],
                  round(time.perf_counter()-start,1),'s',flush=True)
        if epoch-best[1]>=10:
            break
    net.load_state_dict(best[2])
    raw,diff = learn27.check(net,sample,a.device)
    req(src==source(src) and sha==f.sha(storage('targets',a.data)/'done.json'),'training identity changed')
    info = dict(**vars(a),fit=sorted(families[0]),inner=sorted(families[1]),source=src,targets=sha,
                file=f.digest(raw),trace=history,chosen=best[1],best=best[0],forward=diff,
                device_type=torch.cuda.get_device_name() if a.device=='cuda' else 'cpu',
                torch=str(torch.__version__),seconds=time.perf_counter()-start)
    dest.mkdir(parents=True,exist_ok=True)
    f.publish(dest/'policy.txt',raw)
    f.publish(dest/'fit.json',f.encoded(info))
    check_model(a.name)
    print('chosen',best[1],history[best[1]-1]['inner'],'maximum error',diff,'seconds',info['seconds'])


if __name__=='__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('name')
    ap.add_argument('--task',choices=['gain','hit'],default='gain')
    ap.add_argument('--data',default='joint1')
    ap.add_argument('--device',choices=['cpu','cuda'],default='cuda')
    ap.add_argument('--epochs',type=int,default=45)
    ap.add_argument('--penalty',type=float,default=.1)
    ap.add_argument('--seed',type=int,default=28)
    args = ap.parse_args()
    setup()
    with f.exclusive(OUT):
        run(args)
