"""Train a set-attention policy over feasible modifications of real old columns."""
import os
os.environ.setdefault('OMP_NUM_THREADS','2')
os.environ.setdefault('MKL_NUM_THREADS','2')
os.environ.setdefault('OPENBLAS_NUM_THREADS','2')
os.environ.setdefault('CUBLAS_WORKSPACE_CONFIG',':4096:8')
import argparse,collections,math,random,sys,time
from pathlib import Path
import numpy as np
from build25 import guard,HERE,OUT,BASE,EXE,f,pr
import test25
import train as prior

req=pr.req
F,H=36,16
INNER={'c105','r105','rc105','c205','r205','rc205'}
def export(data,twin,release,event=False):
    tag=f.digest((f.sha(EXE)+prior.PIN+str(twin)+str(release)+('event' if event else '')).encode())[:16]
    home=OUT/'actions'/tag
    home.mkdir(exist_ok=True,parents=True)
    examples=[[a,b,f.sha(p),x,teacher]for a,b,p,t,x,teacher in data]
    f.publish(home/'examples.json',f.encoded(examples))
    record=home/'dump.json'
    if not record.exists():
        pr.available()
        src=home/'states.dat'
        f.publish(src,b''.join(p.read_bytes().rstrip()+b'\n' for a,b,p,*_ in data))
        import uuid
        dest=home/uuid.uuid4().hex[:8]
        pr.child(EXE,src,dict(HP_ARM10='A',HP_METHOD='record',HP_EDIT25='export',HP_TWIN25=str(int(twin)),HP_RELEASE25=str(int(release)),HP_EVENT25=str(int(event))),dest)
        f.publish(record,f.encoded(dict(binary=f.sha(EXE),where=dest.name,inputs=f.sha(home/'examples.json'),
                               features=f.sha(dest/'features.bin'),edits=f.sha(dest/'edits.txt'))))
    manifest=f.read(record)
    dest=home/manifest['where']
    req(manifest['binary']==f.sha(EXE) and manifest['inputs']==f.sha(home/'examples.json')
        and f.sha(dest/'features.bin')==manifest['features'] and f.sha(dest/'edits.txt')==manifest['edits'],'dump')
    return dest,manifest

def actual_prices(key,complete=False):
    d=prior.LAB/'teach'/key
    where=d/f.read(d/'record.json')['folder']
    def values(s):
        return {int(k):float(v) for k,v in (item.split('=')for item in s.split('|')if item)}
    raw=[]
    for r in f.rows(where/'prices.csv'):
        if r['valid']=='1' and r['soft']=='0' and (not complete or r['exact']=='1' and r['late']=='1'):
            raw.append((values(r['y']),values(r['u'])))
        if not complete and r['exact']=='1':break
    return raw

def labels(data,dest,target,graph,balanced,family=False,restricted=None,missed=None):
    req((target in ('bank','miss','face','uptake','choice'))==(restricted is not None),'repair teacher mismatch')
    req((target in ('miss','face'))==(missed is not None),'residual supervision mismatch')
    x=np.memmap(dest/'features.bin',np.float32,mode='r').reshape(-1,F)
    req(np.isfinite(x).all(),'bad feature')
    print(len(x),'complete edits',flush=True)
    offset=0;groups=[];counts=collections.Counter()
    import itertools
    with (dest/'edits.txt').open('rt',encoding='ascii') as meta:
        for i,rows in itertools.groupby(meta,key=lambda t:int(t.split(' ',1)[0])):
            parent,key,_,(dy,du),fresh,hashes=data[i]
            routes=[]
            for line in rows:
                _,k,q=line.split()
                routes.append((int(k),tuple(map(int,q.split('.')))))
            m=len(routes)
            features=x[offset:offset+m];offset+=m
            if m<2:continue
            c=np.round(features[:,10].astype('float64')*200,1)
            def rc(y,u):
                return c-np.array([u.get(k,0.)+sum(y[j]for j in q)for k,q in routes])
            if restricted is None:
                gap=rc(dy,du)
                req(gap.min()>=-2.e-4,'a training terminal dual is not closed '+key)
            else:
                req(len(restricted)==len(x),'wrong number of bank labels')
                solution=restricted[offset-m:offset].astype(np.float64)
                positive,gap=solution.T
                req(positive.min()>=-1.e-6 and gap.min()>=-1.e-5 and
                    np.max(np.abs(positive*gap))<2.e-4,'invalid restricted primal/dual labels')
            def mass(r):
                return r/r.sum()
            # A route is useful when many of its unchanged stops can still
            # travel together at nearly the current relaxed marginal cost.
            y=mass(np.exp(-(gap-gap.min())/2.))
            if target in ('bank','miss','face') and positive.sum()>0:
                # One term rewards a sparse feasible support. The other
                # keeps alternative tight edits around the same optimum.
                y=(y+mass(positive))/2
            if missed is not None:
                # 'miss' probes objective loss. 'face' probes only the
                # violations that remain after all required primal support
                # is present. Both are offline teachers.
                req(len(missed)==len(x),'misaligned omission weights')
                hard=missed[offset-m:offset].astype(np.float64)
                if hard.sum()>0:
                    counts['hard_states']+=1
                    req(hard.sum()<=1.00001 and hard.min()>=0.,'omission distribution')
                    y=(1.-.5*hard.sum())*y+.5*hard
            if target=='persist':
                from survival25 import persistence,weights
                still=persistence(key,hashes,routes,c)
                if still.any():
                    y=weights(still)
                    counts['with_persistent']+=1
                    counts['pairs']+=int(still.any(0).sum())
                else:
                    # Keep the same observation set. The terminal tightness
                    # label is already available when no useful pair exists.
                    counts['fallback']+=1
            if target in ('path','residual'):
                useful=[]
                # The residual variant only learns from unrestricted
                # unperturbed pricing calls at an uncut root. Training only.
                for dy2,du2 in actual_prices(key,complete=target=='residual'):
                    g=rc(dy2,du2)
                    neg=g<-1.e-5
                    if np.any(neg):
                        quality=np.zeros(len(g))
                        quality[neg]=np.exp(-(g[neg]-g.min())/max(1.,abs(g.min())*.15))
                        useful.append(mass(quality))
                if useful:y=(y+np.mean(useful,axis=0))/2
            if target in ('support','delta','pairs'):
                d=prior.LAB/'teach'/key
                weights={}
                for line in (d/f.read(d/'record.json')['folder']/'target17.txt').read_text('ascii').splitlines()[1:]:
                    w,k,*q=line.split()
                    weights[int(k),tuple(map(int,q))]=float(w)
                positive=np.asarray([weights.get(q,0)for q in routes])
                if target in ('delta','pairs'):
                    # Compare current optimal columns with true surviving
                    # plan / fractional support. This is an offline target.
                    from delta25 import inherited
                    stable=inherited(data[i][2])
                    positive*=np.asarray([q not in stable for q in routes])
                    covered=features[:,7]>.5
                    counts['new_support']+=int(((positive>1.e-6)&covered).sum())
                    counts['complement']+=int(((positive>1.e-6)&~covered).sum())
                    counts['updated_states']+=int(positive.sum()>0)
                    if target=='pairs' and positive[covered].sum()>0 and positive[~covered].sum()>0:
                        positive[covered]=.5*mass(positive[covered])
                        positive[~covered]=.5*mass(positive[~covered])
                if positive.sum()>0:y=(y+mass(positive))/2
            if target=='transfer':
                # Teach edits containing the new disclosure and other edits separately.
                isnew=features[:,7]>.5
                if isnew.any() and not isnew.all():
                    def select(mask):
                        v=np.zeros(m)
                        v[mask]=mass(np.exp(-(gap[mask]-gap[mask].min())/2.))
                        return v
                    y=(select(isnew)+select(~isnew))/2
            if target in ('aligned','exactuse'):
                from alignment25 import usage,solution
                # The label is known only while training. Each nonempty old
                # order sees the solution projected onto its stops and x.
                positive=usage(routes,fresh,solution(key,hashes),exact=target=='exactuse')
                req(positive.min()>=0 and positive.max()<=1.+1.e-5,'invalid aligned weight')
            if target=='oneextra':
                from alignment25 import solution
                from transfercheck25 import one_transfer_usage
                positive=one_transfer_usage(routes,fresh,solution(key,hashes))
                req(positive.min()>=0 and positive.max()<=1.+1.e-5,'invalid transfer target')
            if target in ('uptake','choice','aligned','exactuse','oneextra'):
                # The global and grouped controls see the same LP usage.
                # The global control has no distribution if there is no
                # positive repair. A zero target contributes zero loss.
                y=positive.clip(0.,1.)
                if target=='uptake' and y.sum()>0:y=mass(y)
                counts['positive']+=int((positive>1.e-6).sum())
            counts['states']+=1
            counts['actions']+=m
            counts['close']+=int((gap<1.e-4).sum())
            counts['new']+=int((features[:,7]>.5).sum())
            assignment=None
            if graph or balanced:
                cols={v for k,q in routes for v in q}|{-k for k,q in routes if k}
                ids={v:j for j,v in enumerate(sorted(cols))}
                assignment=np.zeros((m,len(ids)),np.bool_)
                for j,(k,q) in enumerate(routes):
                    if k:assignment[j,ids[-k]]=True
                    for v in q:assignment[j,ids[v]]=True
                if balanced:
                    # A unit of teacher mass per customer or external-vehicle row.
                    local=y[:,None]*assignment
                    coverage=local.sum(axis=0)
                    fallback=assignment/assignment.sum(axis=0)
                    posterior=np.divide(local,coverage,out=fallback,where=coverage>0)
                    y=mass(posterior.sum(axis=1))
                if not graph:assignment=None
            # An event gives each surviving ordered set of old stops a small
            # family of possible continuations. Compare these directly too.
            siblings=None
            if family or target in ('choice','aligned','exactuse','oneextra'):
                by_order=collections.defaultdict(list)
                for j,(k,q)in enumerate(routes):
                    core=tuple(v for v in q if v!=fresh)
                    req(core,'empty preceding order')
                    by_order[core].append(j)
                if target in ('choice','aligned','exactuse','oneextra'):
                    # Families share an old stop, so sum(lambda) <= 1 even
                    # at a fractional optimum. The leftover is a valid
                    # abstention label. Keep single-option families, too.
                    siblings=list(by_order.values())
                    usage=np.asarray([y[row].sum() for row in siblings])
                    req(usage.min()>=0. and usage.max()<=1.+1.e-5,'violated family mass')
                    counts['unused']+=int((usage<=1.e-6).sum())
                    counts['split']+=sum(int((y[row]>1.e-6).sum()>1) for row in siblings)
                else:siblings=[seq for seq in by_order.values() if len(seq)>1]
                counts['families']+=len(siblings)
            groups.append((parent,key,features,y.astype(np.float32),assignment,siblings))
    req(offset==len(x)and counts['states']>100,'shape')
    print(dict(counts),flush=True)
    return groups,dict(counts)

def choice_loss(scores,y,sib):
    """Cross entropy for use/repair with a logit of zero for no repair."""
    import torch
    # Padding and the zero-score abstention give a padded family loss 0.
    members=scores.gather(1,sib.flatten(1).clamp_min(0)).view_as(sib)
    members=members.masked_fill(sib<0,-1.e8)
    logz=torch.logsumexp(torch.cat((torch.zeros_like(members[:,:,:1]),members),2),2)
    return (logz.sum(1)-(y*scores).sum(1))/y.sum(1).clamp_min(1.)

def fit(groups,seed,device,home,epochs,graph,conditional,family=False,choice=False):
    import torch,torch.nn as nn
    torch.use_deterministic_algorithms(True)
    torch.set_num_threads(2)
    random.seed(seed);np.random.seed(seed);torch.manual_seed(seed)
    class Policy(nn.Module):
        def __init__(self):
            super().__init__()
            self.local=nn.Linear(F,H)
            self.attention=nn.Linear(H,1,bias=False)
            self.joint=nn.Linear(H*2,H)
            self.rank=nn.Linear(H,1,bias=False)
        def forward(self,x,ok,inc):
            h=self.local(x).relu()
            scores=self.attention(h).squeeze(-1).masked_fill(~ok,-1.e8)
            if graph:
                weights=(scores-scores.amax(1,keepdim=True)).clamp_min(-30.).exp()
                a=inc.float()
                b=a.transpose(1,2)*weights.unsqueeze(1)
                b=b/b.sum(2,keepdim=True).clamp_min(1.e-18)
                row=torch.bmm(b,h)
                context=torch.bmm(a,row)/a.sum(2,keepdim=True).clamp_min(1.)
            else:
                context=(scores.softmax(1).unsqueeze(-1)*h).sum(1,keepdim=True).expand_as(h)
            z=self.joint(torch.cat((h,context),dim=-1)).relu()
            return self.rank(z).squeeze(-1).masked_fill(~ok,-1.e8)
    model=Policy().to(device)
    opt=torch.optim.AdamW(model.parameters(),lr=.006,weight_decay=.001)
    def batches(validation):
        rows=sorted([g for g in groups if (g[0]in INNER)==validation],key=lambda g:len(g[2]))
        out=[]
        for i in range(0,len(rows),16):
            current=rows[i:i+16]
            m=max(len(g[2])for g in current)
            x=np.zeros((len(current),m,F),np.float32);y=np.zeros((len(current),m),np.float32)
            ok=np.zeros_like(y,dtype=np.bool_)
            size=max(len(g[4][0])for g in current) if graph else 0
            inc=np.zeros((len(current),m,size),dtype=np.bool_)
            nf=max((len(g[5])for g in current),default=0) if family or choice else 0
            nw=max((len(r)for g in current for r in g[5]),default=0) if family or choice else 0
            sib=np.full((len(current),nf,nw),-1,np.int64)
            for j,(_,_,v,q,a,kin)in enumerate(current):
                if family or choice:
                    for row,index in enumerate(kin):sib[j,row,:len(index)]=index
                if graph:inc[j,:len(v),:a.shape[1]]=a
                x[j,:len(v)]=v;y[j,:len(v)]=q;ok[j,:len(v)]=True
            out.append(tuple(torch.from_numpy(z).to(device)for z in (x,ok,y,inc,sib)))
        return out
    train=batches(False);valid=batches(True)
    def objective(x,ok,y,inc,sib):
        scores=model(x,ok,inc)
        if choice:return choice_loss(scores,y,sib)
        if not conditional:
            loss=-(scores.log_softmax(1)*y).sum(1)
            if family and sib.shape[1]:
                # Conditional CE, weighted by each family's actual target mass.
                # Omit singleton families. Uninformative parents get no bonus.
                idx=sib.flatten(1).clamp_min(0)
                value=scores.gather(1,idx).view_as(sib).masked_fill(sib<0,-1.e8)
                target=y.gather(1,idx).view_as(sib).masked_fill(sib<0,0.)
                loss=loss-(target*value.log_softmax(2)).sum((1,2))
            return loss
        # Compare only alternatives that compete in at least one common row.
        # y already contains the average of the row-conditional targets.
        score=scores-scores.amax(1,keepdim=True)
        a=inc.float()
        present=a.amax(1)
        den=torch.bmm(score.clamp_min(-60.).exp().unsqueeze(1),a).squeeze(1)
        normalizer=(den.clamp_min(1.e-30).log()*present).sum(1)/present.sum(1)
        return normalizer-(y*score).sum(1)
    best=None
    for epoch in range(1,epochs+1):
        random.shuffle(train)
        for x,ok,y,inc,sib in train:
            opt.zero_grad(set_to_none=True)
            loss=objective(x,ok,y,inc,sib).mean()
            loss.backward();torch.nn.utils.clip_grad_norm_(model.parameters(),2.)
            opt.step()
        with torch.no_grad():
            loss=float(torch.cat([objective(x,ok,y,inc,sib)for x,ok,y,inc,sib in valid]).mean())
        if not best or loss<best[0]-1.e-5:
            params=[p.detach().cpu().numpy().copy().ravel()for p in model.parameters()]
            best=loss,epoch,params
        if epoch-best[1]>=12:break
    req(math.isfinite(best[0]),'bad loss')
    label='CHOICE25' if choice else ('INCIDENCE25' if graph else 'COLUMN25')
    text=f'{label} {F} {H}\n'+''.join(' '.join(format(float(a),'.9g')for a in row)+'\n'for row in best[2])
    f.publish(home/'policy.txt',text.encode('ascii'))
    return dict(loss=best[0],epoch=best[1],device=device,torch=str(torch.__version__),seed=seed,
                inner=sorted(INNER),train_n=sum(len(x) for x,*_ in train),valid_n=sum(len(x)for x,*_ in valid))

def main():
    a=argparse.ArgumentParser()
    a.add_argument('name')
    a.add_argument('--target',default='tight',choices=['tight','path','transfer','support','residual','bank','miss','delta','pairs','face','uptake','choice','aligned','exactuse','oneextra','persist'])
    a.add_argument('--device',default='cuda',choices=['cuda','cpu'])
    a.add_argument('--seed',type=int,default=2517)
    a.add_argument('--epochs',type=int,default=70)
    a.add_argument('--twin',action='store_true')
    a.add_argument('--event',action='store_true')
    a.add_argument('--release',action='store_true')
    a.add_argument('--graph',action='store_true')
    a.add_argument('--balanced',action='store_true')
    a.add_argument('--conditional',action='store_true')
    a.add_argument('--family',action='store_true')
    opt=a.parse_args()
    if opt.target in ('uptake','choice','aligned','exactuse','oneextra'):
        req(opt.twin and opt.graph and not any([opt.balanced,opt.conditional,opt.family,opt.release]),
            'fractional-use labels require an unweighted ordered repair graph')
    if opt.family:
        req(not opt.conditional and not opt.release and opt.twin,'compare edits of the same projected order')
        opt.graph=opt.balanced=True
    if opt.conditional:opt.graph=opt.balanced=True
    guard()
    start=time.time()
    name=pr.checked(opt.name);home=OUT/'training'/name
    req(not home.exists() and home.resolve()==home,'use a fresh model name')
    with f.exclusive(OUT):
        data=prior.sources(dual=True)
        dest,manifest=export(data,opt.twin,opt.release,opt.event)
        reference=manifest
        if opt.event:
            req(opt.twin and not opt.release and opt.graph,'incompatible event policy')
            _,reference=export(data,opt.twin,opt.release)
            req(all(reference[k]==manifest[k] for k in ('inputs','edits','binary')),
                'event features must not change the action space')
        restricted=None
        missed=None
        extra={}
        if opt.target in ('bank','miss','face','uptake','choice'):
            from bankteach25 import read_targets
            restricted=read_targets(reference)
            extra['repair_teacher']=f.read(OUT/'supervision/bank1/record.json')
        if opt.target=='miss':
            from bankmiss25 import read_misses
            missed=read_misses(reference)
            extra['omission_teacher']=f.read(OUT/'supervision/miss1/record.json')
        if opt.target=='face':
            from face25 import read_faces
            missed=read_faces(reference)
            extra['face_teacher']=f.read(OUT/'supervision/face1/record.json')
        if opt.target in ('aligned','exactuse','oneextra'):extra['alignment']=f.sha(HERE/'alignment25.py')
        if opt.target=='oneextra':extra['extra_stop_teacher']=f.sha(HERE/'transfercheck25.py')
        if opt.target=='persist':
            req(opt.twin and opt.graph and not opt.release and not opt.event,'requires equivalent repairs')
            extra['survival_teacher']=f.sha(HERE/'survival25.py')
        if opt.target in ('delta','pairs'):
            req(not opt.release and opt.twin and opt.balanced and opt.graph,'ordered change model')
            extra['prior_support']=f.sha(HERE/'delta25.py')
        groups,counts=labels(data,dest,opt.target,opt.graph,opt.balanced,opt.family,restricted,missed)
        home.mkdir(parents=True)
        fitinfo=fit(groups,opt.seed,opt.device,home,opt.epochs,opt.graph,opt.conditional,opt.family,opt.target in ('choice','aligned','exactuse','oneextra'))
        print(name,opt.target,fitinfo,'seconds',round(time.time()-start,2),flush=True)
        fitinfo.update(**extra,model=f.sha(home/'policy.txt'),name=name,target=opt.target,manifest=manifest,
                       max_epochs=opt.epochs,event=opt.event,family=opt.family,conditional=opt.conditional,graph=opt.graph,balanced=opt.balanced,twin=opt.twin,release=opt.release,stats=counts,source=f.sha(Path(__file__)),teacher_index=prior.PIN)
        f.publish(home/'fit.json',f.encoded(fitinfo))
if __name__=='__main__':main()
