"""Independent CPU round trip for a current network and a logged trace state."""
import os
os.environ['OPENBLAS_NUM_THREADS']='1'
os.environ['MKL_NUM_THREADS']='1'
from build25 import EXE,OUT,guard,pr,f
from run25 import flags
import numpy as np
import argparse
from pathlib import Path

def event_check(source,edits,x):
    """Rebuild prior-price features without the native route generator."""
    from test25 import projected
    from teachreview25 import seeded
    prior,fresh,starts,cust,depot=projected(source)
    repaired,other=seeded(source)
    pr.req(fresh==other,'new customer changed')
    lines=source.read_text('ascii').splitlines()
    n,m,p,c,num=map(int,lines[0].split()[6:11])
    first=2+n+m+p+c
    prices={int(k):float(v) for k,v in (t.split() for t in lines[first:first+num])}
    pr.req(fresh not in prices,'future customer in history')
    cost=lambda k,q:f.visit(starts[k],q,cust,depot)[0]
    total=sum(cost(k,q) for k,q in repaired)
    delta=total-sum(cost(k,q) for k,q in prior)
    prices[fresh]=delta
    scale=max(1.,total/n)
    residual=lambda k,q:cost(k,q)-sum(prices.get(j,0.)for j in q)
    vehicle={k:residual(k,q)for k,q in repaired if k}
    raw=[vehicle.get(k,0.)-residual(k,q)for k,q in edits]
    peak=max(0.,max(raw))
    best={i:-float('inf')for i in cust}
    for (k,q),v in zip(edits,raw,strict=True):
        for i in q:best[i]=max(best[i],v)
    expected=[]
    for (k,q),v in zip(edits,raw,strict=True):
        diff=[best[i]-v for i in q]
        factors=np.clip(np.array([delta,peak,v,sum(diff)/len(q),max(diff)])/scale,-12.,12.)
        expected.append([*factors,sum(t<=1.e-5 for t in diff)/len(q),1.])
    err=abs(x[:,[14,19,22,23,30,29,32]]-np.asarray(expected))
    pr.req(np.isfinite(err).all() and err.max()<1.e-5,'event features differ from physical replay')
    print('Independently verified event features',len(edits),float(err.max()))

def posterior(scores,keys,event):
    from collections import defaultdict
    families=defaultdict(list)
    for j,(_,seq) in enumerate(keys):
        old=tuple(i for i in seq if i!=event)
        pr.req(old,'no surviving customer')
        families[old].append(j)
    y=np.asarray(scores,dtype=np.float64).copy()
    for ix in families.values():
        y[ix]-=np.logaddexp.reduce(y[ix],initial=0.)
    pr.req(np.isfinite(y).all() and y.max()<=1.e-8,'invalid edit probabilities')
    return y.astype(np.float32)

def evaluate(path,feature,keys,event=None):
    text=path.read_text('ascii').splitlines()
    name,d,h=text[0].split()
    d,h=int(d),int(h)
    pr.req(name in ['COLUMN25','INCIDENCE25','CHOICE25'] and feature.shape==(len(keys),d),'network')
    a,b,q,c,e,g=[np.fromstring(row,dtype='float32',sep=' ')for row in text[1:]]
    z=np.maximum(0.,feature@a.reshape(h,d).T+b)
    score=z@q
    if name!='COLUMN25':
        groups=[set(seq)|({-k} if k else set())for k,seq in keys]
        members=sorted(set.union(*groups))
        incidence=np.array([[k in ids for k in members]for ids in groups],np.float32)
        v=np.exp(np.maximum(-30.,score-score.max()))
        weighted=incidence.T*v
        context=(weighted/weighted.sum(1,keepdims=True))@z
        context=incidence@context/incidence.sum(1,keepdims=True)
    else:
        v=np.exp(score-score.max())
        context=np.broadcast_to((v@z)/v.sum(),z.shape)
    logits=np.maximum(0.,np.concatenate((z,context),axis=1)@c.reshape(h,2*h).T+e)@g
    if name!='CHOICE25':return logits
    inserted={seq[round(float(x[28])*len(seq))]for (_,seq),x in zip(keys,feature,strict=True)if x[7]>.5}
    pr.req(len(inserted)<=1 and (event is None or not inserted or inserted=={event}),'inconsistent event')
    return posterior(logits,keys,event if event is not None else next(iter(inserted),0))

def main():
    cli=argparse.ArgumentParser()
    cli.add_argument('trace')
    cli.add_argument('candidate')
    cli.add_argument('--sample',type=int,default=4)
    a=cli.parse_args()
    guard()
    home=OUT/'runs'/pr.checked(a.trace)
    spec=f.read(home/'plan.json')
    env=spec['arms'][a.candidate]
    model=env['HP_MODEL25']
    pr.req(spec['kind']=='trace' and f.sha(EXE)==spec['hashes'][str(EXE)] and f.sha(Path(model))==
           spec['hashes'][model] and flags(a.candidate,True)==env,'use current binary, policy and trace')
    p,keys,_=spec['schedule'][a.sample]
    k,=keys
    file,s=pr.snapshot(k,spec['states'][k])
    folder=home/f'p{p}'/f'b{a.sample}'/a.candidate
    rec=f.read(folder/'receipt.json')
    log=folder/rec['folder']/'variants25.csv'
    pr.req(f.sha(log)==rec['raw'][log.name],'trace changed')
    out=OUT/'checks'/a.trace/a.candidate/str(a.sample)
    with f.exclusive(OUT):
        if not out.exists():
            pr.available()
            pr.child(EXE,file,dict(env,HP_EDIT25='export',HP_SCORE_CHECK25='1'),out)
        x=np.fromfile(out/'features.bin',np.float32).reshape(-1,36)
        rows=[]
        for line in (out/'edits.txt').read_text('ascii').splitlines():
            i,start,q=line.split();pr.req(i=='0','multiple states')
            rows.append((int(start),tuple(map(int,q.split('.')))))
        if env.get('HP_EVENT25'):event_check(file,rows,x)
        from test25 import projected
        prediction=evaluate(Path(model),x,rows,projected(file)[1])
        scores=dict(zip(rows,prediction,strict=True))
        pr.req(len(scores)==len(rows),'nonunique edit')
        if env.get('HP_PICK25')=='2':
            event=projected(file)[1]
            best={}
            for (_,seq),value in scores.items():
                order=tuple(i for i in seq if i!=event)
                best[order]=max(float(value),best.get(order,-np.inf))
            selected={}
            for t in f.rows(log):
                order=tuple(i for i in map(int,t['seq'].split('.')) if i!=event)
                pr.req(order not in selected and abs(best[order]-float(t['value']))<.001,'lower-ranked representative')
                selected[order]=True
            pr.req(best.keys()==selected.keys(),'missing representative')
        errors=[]
        for t in f.rows(log):
            pair=int(t['start']),tuple(map(int,t['seq'].split('.')))
            errors.append(abs(float(t['value'])-float(scores[pair])))
        pr.req(errors and np.isfinite(errors).all()and max(errors)<.001,'native / Python score disagreement')
        print(a.candidate,k,len(errors),'kept of',len(rows),'max score difference',max(errors))
if __name__=='__main__':main()
