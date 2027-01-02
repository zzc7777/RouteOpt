"""Train a shared neural edit policy on training parents only. No online teacher."""
import os, math, collections, argparse, random, sys, shutil, json, time
from pathlib import Path
os.environ.setdefault('OMP_NUM_THREADS','2')
os.environ.setdefault('MKL_NUM_THREADS','2')
os.environ.setdefault('CUBLAS_WORKSPACE_CONFIG',':4096:8')
import numpy as np
from build24 import HERE, OUT, EXE, f, pr, guard
from test_repair import projected

LAB=pr.ROOT/'build/hp22'
req=pr.req
PIN='322924334a30279a7fecd7a8eb6b3d3df4700a1dceef132163aaf8e3e4e8d467'
CARRIER=dict(HP_ARM10='A',HP_METHOD='record',HP_REPAIR24='dump')
WIDTH=24

def end_prices(d,targets,starts,cust,depot):
    # Pick the last hard, raw exact-pricing vector at the recorded uncut
    # root value. An earlier vector at the same value can still have negatives.
    bound=float((d/'target17.txt').read_text('ascii').splitlines()[0].split()[1])
    def parse(t):
        return {int(k):float(v)for k,v in (z.split('=') for z in t.split('|')if z)}
    for r in reversed(f.rows(d/'prices.csv')):
        if not (r['valid']=='1' and r['late']=='1' and r['exact']=='1' and r['soft']=='0'):continue
        dy,du=parse(r['y']),parse(r['u'])
        if set(dy)!=set(cust) or set(du)!=set(starts)-{0}:continue
        if abs(sum(dy.values())+sum(du.values())-bound)>1e-4:continue
        if not all(abs(f.visit(starts[s],p,cust,depot)[0]-sum(dy[v]for v in p)-du.get(s,0.))<2e-4
                   for s,p in targets):continue
        return dy,du
    raise ValueError('no matching training dual '+str(d))

def sources(dual=False):
    index=LAB/'active/manifest.json'
    req(f.sha(index)==PIN,'training manifest')
    allowed={k for k,v in pr.SPLIT.items() if v=='train'}
    accepted=[]
    for m in f.read(index):
        key=m['block']
        req(m['parent'] in allowed and key.split('_')[0]==m['parent'],'training split')
        where=LAB/'teach'/key
        row=f.read(where/'record.json')
        p=LAB/'inputs'/(key+'.dat')
        req(row['block']==key and row['split']=='train' and row['parent']==m['parent'] and
            row['sha']==m['input']==f.sha(p),'snapshot')
        if row['status']!='Optimal' or not row['target']:continue
        d=where/row['folder']
        for name in ('stages.csv','target17.txt','prices.csv'):
            req(row['files'][name]==f.sha(d/name),'teacher hash')
        plan,x,starts,cust,depot=projected(p)
        z,=f.rows(d/'stages.csv')
        h=p.open('rt',encoding='ascii')
        header=h.readline().split();h.close()
        req(z['status']=='Optimal' and z['fresh']=='1','teacher status')
        f.inspect(z,(int(header[0]),float(header[1]),float(header[2]),cust,starts,depot),'cold',{})
        targets={r:1. for r in f.routes(z)}
        active=[]
        for line in (d/'target17.txt').read_text('ascii').splitlines()[1:]:
            weight,start,*path=line.split()
            seq=tuple(map(int,path))
            if len(seq)!=len(set(seq)):continue
            key2=(int(start),seq)
            targets[key2]=targets.get(key2,0.)+float(weight)
            active.append(key2)
        if dual:targets=end_prices(d,active,starts,cust,depot)
        accepted.append((m['parent'],key,p,targets,x,row['files']))
    req(len(accepted)==505 and len({x[1] for x in accepted})==505,'teacher coverage')
    return accepted

def export(home,data,paired):
    # Only disclosed snapshots go into the native edit generator. Labels
    # stay here and are joined with candidate sequences after the process exits.
    pack=home/'states.dat'
    with pack.open('xb') as g:
        for _,_,p,*_ in data:g.write(p.read_bytes().rstrip()+b'\n')
    f.publish(home/'examples.json',f.encoded([[a,b,f.sha(p),x,labels]for a,b,p,t,x,labels in data]))
    pr.available()
    pr.child(EXE,pack,dict(CARRIER,HP_PAIR24=str(int(paired))),home/'export')
    req((home/'export/actions.txt').stat().st_size>0,'no feasible edits')

def potential_admissions(item):
    """Training labels only. Mirror the first raw cost LP and projected plan."""
    _,key,path,_,_,_=item
    plan,_,starts,cust,_=projected(path)
    where=LAB/'teach'/key
    meta=f.read(where/'record.json')
    log=where/meta['folder']/'prices.csv'
    req(f.sha(log)==meta['files']['prices.csv'],'training log changed')
    first=next(r for r in f.rows(log) if (r['valid'],r['late'],r['exact'],r['soft'])==('1','0','0','0'))
    def parse(t):
        return {int(k):float(v)for k,v in (z.split('=') for z in t.split('|')if z)}
    y,u=parse(first['y']),parse(first['u'])
    req(set(y)==set(cust) and set(u)==set(starts)-{0},'initial dual layout')
    return set(plan),y,u

def samples(home,data,dual=False,useful=False):
    groups=collections.defaultdict(list)
    for line in (home/'export/actions.txt').read_text('ascii').splitlines():
        n,g,s,y,path,c,*vector=line.split()
        i=int(n);key=int(s),(() if path=='-' else tuple(map(int,path.split('.'))))
        req(len(vector)==32 and 0<=i<len(data),'group shape')
        groups[i,int(g)].append((int(y),key,float(c),list(map(float,vector))))
    gaps={};other={}
    initial=[potential_admissions(row) for row in data] if useful else None
    if dual:
        for (i,g),group in groups.items():
            dy,du=data[i][3]
            for y,key,c,v in group:
                k,p=key
                # x[10] is native travel divided by 200. Solomon distances use one decimal.
                value=round(v[10]*200,1)-sum(dy[j] for j in p)-du.get(k,0.)
                req(value>=-2.e-4,'inconsistent dual on an available candidate')
                gaps[i,key]=max(0.,value)
                if useful:
                    base,y,u=initial[i]
                    rc0=round(v[10]*200,1)-sum(y[j] for j in p)-u.get(k,0.)
                    # Empty returns and every feasible singleton are already in the initial master.
                    if len(p)<2 or key in base or rc0>=-1.e-5:gaps[i,key]=float('inf')
            if g:other[i,g]=min(gaps[i,a[1]]for a in group)
    stats=collections.Counter()
    result=[]
    for (i,g),group in groups.items():
        parent,block,_,weights,x,_=data[i]
        if len(group)<2:continue
        stats['receiver' if g else 'starter']+=1
        reward=[]
        for y,key,c,v in group:
            # Supervise the specific new route / receiving route. A matching
            # companion breaks ties between different ways of making room.
            if dual:continue
            value=weights.get(key,0.)
            if y and value:
                value+=.5*max((weights.get(r[1],0.)for r in groups[i,y]),default=0.)
            reward.append(value)
        if useful:
            # The RMP may use just one changed route of a feasible repair.
            cost=np.asarray([min(gaps[i,key],other[i,y] if y else float('inf'))
                             for y,key,c,v in group],dtype=np.float32)
            if not np.isfinite(cost).any():continue
            scores=np.exp(-(cost-cost.min())/2.)
        elif dual:
            # The two routes are individual prospective columns. Prefer a proposal
            # in which even the less useful of the two is close to LP support.
            cost=np.asarray([max(gaps[i,key],other[i,y] if y else 0.)
                             for y,key,c,v in group],dtype=np.float32)
            scores=np.exp(-(cost-cost.min())/2.)
        else:
            scores=np.asarray(reward,dtype=np.float32)
        if scores.max()==0.:continue  # no teacher evidence, no pseudo negatives
        stats['receiver_labeled' if g else 'starter_labeled']+=1
        mass=scores/scores.sum()
        features=np.asarray([a[3]for a in group],dtype=np.float32)
        req(np.isfinite(features).all(),'bad inputs')
        result.append((parent,block,g,features,mass))
    print('Training-only candidate groups',dict(stats),flush=True)
    return result,dict(stats)

def fit(home,groups,seed,device,paired):
    import torch
    from torch import nn
    random.seed(seed);np.random.seed(seed);torch.manual_seed(seed)
    torch.set_num_threads(2);torch.use_deterministic_algorithms(True)
    torch.backends.cuda.matmul.allow_tf32=False
    if device=='auto':device='cuda' if torch.cuda.is_available() else 'cpu'
    class Policy(nn.Module):
        def __init__(self):
            super().__init__()
            self.local=nn.Linear(32,WIDTH)
            self.attn=nn.Linear(WIDTH,1,bias=False)
            self.joint=nn.Linear(2*WIDTH,WIDTH)
            self.score=nn.Linear(WIDTH,1,bias=False)
        def forward(self,x,ok):
            h=self.local(x).relu()
            attention=self.attn(h).squeeze(-1).masked_fill(~ok,-1.e8).softmax(1)
            context=(attention.unsqueeze(2)*h).sum(1,keepdim=True)
            combined=torch.cat((h,context.expand_as(h)),dim=2)
            return self.score(self.joint(combined).relu()).squeeze(-1).masked_fill(~ok,-1.e8)
    net=Policy().to(device)
    opt=torch.optim.AdamW(net.parameters(),lr=.004,weight_decay=.001)
    # Stop by held-out training parents, never by the timing panel or a sibling disclosure.
    inner={'c105','r105','rc105','c205','r205','rc205'}
    def batches(validation):
        out=[]
        for g in (True,False):
            examples=sorted([r for r in groups if (r[0] in inner)==validation and bool(r[2])==g],key=lambda z:len(z[4]))
            for i in range(0,len(examples),64):
                rows=examples[i:i+64]
                m=max(len(z[4]) for z in rows)
                x=np.zeros((len(rows),m,32),np.float32)
                ok=np.zeros((len(rows),m),np.bool_)
                y=np.zeros((len(rows),m),np.float32)
                for j,(_,_,_,v,w) in enumerate(rows):
                    x[j,:len(w)]=v;ok[j,:len(w)]=True;y[j,:len(w)]=w
                out.append((*[torch.from_numpy(z).to(device) for z in (x,ok,y)],g))
        return out
    train=batches(False);valid=batches(True)
    @torch.no_grad()
    def assess():
        metrics=[]
        for second in (False,True):
            n=hit=rule=loss=0
            for x,ok,y,g in valid:
                if second!=g:continue
                z=net(x,ok)
                loss+=float(-(z.log_softmax(1)*y).sum())
                n+=len(x)
                hit+=int((y.gather(1,z.argmax(1,keepdim=True))>=y.amax(1,keepdim=True)-1.e-6).sum())
                rule+=int((y.gather(1,x[:,:,9].masked_fill(~ok,1.e8).argmin(1,keepdim=True))>=y.amax(1,keepdim=True)-1.e-6).sum())
            if paired and second:continue
            req(n>0,'empty holdout')
            metrics.append(dict(groups=n,loss=loss/n,learn=hit/n,rule=rule/n))
        return metrics
    best=None
    for epoch in range(1,101):
        random.shuffle(train)
        for x,ok,y,g in train:
            opt.zero_grad(set_to_none=True)
            loss=-(net(x,ok).log_softmax(1)*y).sum(1).mean()
            loss.backward();torch.nn.utils.clip_grad_norm_(net.parameters(),2.)
            opt.step()
        result=assess()
        loss=sum(v['loss'] for v in result)
        if not best or loss<best[0]-1.e-5:
            params=[p.detach().cpu().numpy().copy().ravel() for p in net.parameters()]
            best=loss,epoch,params,result
        if epoch-best[1]>=15:break
    v=('PAIR24' if paired else 'EDIT24')+' 32 24\n'+''.join(' '.join(format(float(a),'.9g')for a in row)+'\n' for row in best[2])
    f.publish(home/'policy.txt',v.encode('ascii'))
    print('Inner evaluation',best[1],best[3],flush=True)
    return dict(inner=sorted(inner),epoch=best[1],held=best[3],device=device,torch=str(torch.__version__),seed=seed)

def run():
    cli=argparse.ArgumentParser()
    cli.add_argument('--name',default='edit1')
    cli.add_argument('--target',choices=['support','dual','useful'],default='support')
    cli.add_argument('--device',default='auto',choices=['auto','cuda','cpu'])
    cli.add_argument('--paired',action='store_true')
    cli.add_argument('--seed',type=int,default=2412)
    args=cli.parse_args()
    guard()
    req(args.target!='useful' or args.paired,'utility labels apply to complete paired edits only')
    data=sources(args.target!='support')
    home=OUT/'training'/pr.checked(args.name)
    home.mkdir(parents=True,exist_ok=False)
    print('Eligible transitions',len(data),'parents',len(set(a[0]for a in data)),flush=True)
    export(home,data,args.paired)
    groups,statistics=samples(home,data,args.target!='support',args.target=='useful')
    info=fit(home,groups,args.seed,args.device,args.paired)
    info.update(paired=args.paired,target=args.target,teacher_manifest=PIN,features=f.sha(home/'export/actions.txt'),model=f.sha(home/'policy.txt'),
                native=f.sha(EXE),source=f.sha(HERE/'repair.inc'),training=f.sha(Path(__file__)),
                examples=f.sha(home/'examples.json'),counts=statistics)
    f.publish(home/'fit.json',f.encoded(info))
    print('Frozen',info['model'],flush=True)
if __name__=='__main__':run()
