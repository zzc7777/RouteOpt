"""Verify the C++ lazy, rank-based joint decoder by a dense Python reference."""
import os
for k in ('MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','OMP_NUM_THREADS'):
    os.environ[k]='1'
import numpy as np
import argparse
from build25 import OUT,pr,f

def greedy(base, ranked, cap):
    # Columns use physical identifiers. A negative id means an external row.
    ids={v for k,q in base for v in q}|{-k for k,_ in base if k}
    rows={v:i for i,v in enumerate(sorted(ids))}
    def array(cols):
        a=np.zeros((len(cols),len(ids)))
        for j,(k,q)in enumerate(cols):
            if k:a[j,rows[-k]]=1
            for v in q:a[j,rows[v]]=1
        return a
    pre=array(base)
    assert (pre.sum(axis=0)==1).all()
    seen=set(base)
    candidates=[r for r in ranked if r not in seen][:6*cap]
    if len(candidates)<=cap:return candidates
    matrix=np.eye(len(ids))+pre.T@pre
    rows_a=array(candidates)
    used=np.zeros(len(candidates),bool)
    picked=[]
    for j in range(cap):
        left=rows_a@np.linalg.inv(matrix)
        gain=1.+np.sum(rows_a*left,axis=1)
        score=np.floor(1.e9*gain**2/np.arange(1,len(gain)+1)+.5)
        score[used]=-np.inf
        best=int(np.argmax(score))
        assert score[best]>0
        used[best]=True
        picked.append(candidates[best])
        matrix+=np.outer(rows_a[best],rows_a[best])
    return picked

def audit(name):
    pr.WORK=OUT
    home=OUT/'runs'/pr.checked(name)
    plan=f.read(home/'plan.json')
    pr.req(plan['kind']=='trace','only trace input')
    checked=nontrivial=changed=0
    for j,(p,keys,order) in enumerate(plan['schedule']):
        key,=keys
        for m in order:
            cfg=plan['arms'][m]
            if not (cfg.get('HP_SPAN25') or cfg.get('HP_DROP25')):continue
            d=home/f'p{p}'/f'b{j}'/m
            receipt=f.read(d/'receipt.json')
            raw=d/receipt['folder']
            req=pr.req
            for file in ['edits25.csv','variants25.csv']:
                req(receipt['raw'][file]==f.sha(raw/file),'trace changed')
            info,=f.rows(raw/'edits25.csv')
            b=int(info['seed_base'])
            if not b:continue
            req(receipt['raw']['initial25.txt']==f.sha(raw/'initial25.txt'),'plan changed')
            rows=[tuple(map(int,t.split()))for t in (raw/'initial25.txt').read_text('ascii').splitlines()]
            starter=[(r[0],r[1:])for r in rows]
            base=starter[:b]
            q=starter[b:b+int(info['seed_extra'])]
            ranked=[(int(t['start']),tuple(map(int,t['seq'].split('.')))) for t in f.rows(raw/'variants25.csv')]
            cap=min(160,int(info['batch'])*sum(len(z)for _,z in base)+4)
            numplan=int(info.get('plan_size',0))
            cap-=numplan
            previous=set(starter[len(starter)-numplan:])
            ranked=[r for r in ranked if r not in previous]
            if cfg.get('HP_SPAN25')=='2':
                from teachreview25 import incidence,independent
                available=[r for r in ranked if r not in set(base)][:4*cap]
                ids=sorted({v for k,t in base for v in t}|{-k for k,_ in base if k})
                cols={v:i for i,v in enumerate(ids)}
                picks=independent(incidence(available,cols),cap,incidence(base,cols))
                expected=[available[i]for i in picks]
            else:expected=greedy(base,ranked,cap) if cfg.get('HP_SPAN25') else [
                t for t in ranked if t not in set(base)][:cap]
            req(len(expected)==len(starter)-b-numplan and q==expected[:len(q)],'joint selection mismatch '+key+' '+m)
            if cfg.get('HP_DROP25'):
                import test25
                source,_=pr.snapshot(key,plan['states'][key])
                _,x,starts,cust,depot=test25.projected(source)
                reserve=min(len(expected)//2,len(cust)-1)
                deleted=set()
                full=set(base+expected)
                extra=[]
                for k,seq in expected[:len(expected)-reserve]:
                    if len(seq)<3:continue
                    for i,old in enumerate(seq):
                        if old==x or old in deleted or len(extra)==reserve:continue
                        child=seq[:i]+seq[i+1:]
                        if (k,child) in full:continue
                        try:f.visit(starts[k],child,cust,depot)
                        except ValueError:continue
                        deleted.add(old)
                        full.add((k,child))
                        extra.append((k,child))
                req(extra==starter[b+len(q):],'wrong deletion order '+key+' '+m)
            nontrivial+=len(set(ranked)-set(base))>cap
            changed+=set(q)!=set([t for t in ranked if t not in set(base)][:cap])
            checked+=1
    print('Joint selections verified',checked,'congested',nontrivial,'different from score alone',changed)
    pr.req(nontrivial>0 and changed>0,'no congested and changed selections')

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('name')
    audit(cli.parse_args().name)
