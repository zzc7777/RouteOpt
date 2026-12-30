"""Fit the small stopping head on paired training-only measurements.
The score is a probability estimate for a faster *whole* paired run.  It
carries no feasibility or pricing implication.  V remains fixed throughout.
"""
import os
os.environ['OMP_NUM_THREADS']=os.environ['MKL_NUM_THREADS']=os.environ['OPENBLAS_NUM_THREADS']='1'
from run19 import *
import math, csv, numpy as np
from sklearn.neural_network import MLPClassifier
cols=['n','ext','pool','bases','actions','actions_per_row','density','reduction','avg_window','avg_load']
def features(st,r):
    n=len(st.cust);e=len(st.start)-1;h=max(st.depot[2],1.0)
    gap=float(r['improvement']);obj=float(r['head'])
    c=len(st.pool);z=int(r['projected']);q=int(r['actions'])
    return [math.log1p(n),math.log1p(e),math.log1p(c),math.log1p(z),math.log1p(q),
        math.log1p(q/(n+e)),math.log1p(q/max(z,1)),gap/max(1.,obj+gap),
        sum(max(0.,s[4]-max(s[3],st.t)) for s in st.cust.values())/(h*n),
        sum(s[2] for s in st.cust.values())/(n*max(1.,st.start[0][3]))]
def inputs():
    ds=p.states()
    table=[]
    for panel,sample,reps in [('target','sample19.json',2),('contrast','contrast19.json',1)]:
        d=p.lab/'runs'/panel
        raw=p.rows(d/'score.csv')
        assert set(r['arm'] for r in raw)=={'P3','V'}
        assert set(r['block'] for r in raw)==set(p.read(here/sample))
        for k in sorted(set(q['block'] for q in raw)):
            v=ds[k]
            assert v['group']=='train' and v['parent'] in p.valid.groups['train']
            inp,st=p.snapshot(k,v)
            z=[q for q in raw if q['block']==k]
            assert len(z)==reps*2 and all(q['status']=='Optimal' and q['witness']=='1' for q in z)
            a=p.rows(d/k/'P3/shift19.csv')[0]
            assert int(a['decided']) and int(a['early'])>0
            if reps==2:
                b=p.rows(d/k/'P3-2/shift19.csv')[0]
                assert all(a[x]==b[x] for x in ['projected','actions','head','improvement'])
            def cost(method):return sum(float(q['score45']) for q in z if q['arm']==method)/reps
            table.append(dict(block=k,parent=v['parent'],reps=reps,snapshot=p.digest(inp),
                        base=cost('V'),early=cost('P3'),k=int(a['actions']),**dict(zip(cols,features(st,a)))))
    return table
def fit(X,y):
    mu=X.mean(axis=0);sd=X.std(axis=0).clip(min=1e-4)
    net=MLPClassifier(hidden_layer_sizes=(6,),activation='tanh',solver='lbfgs',alpha=2.,random_state=191229,max_iter=500)
    net.fit((X-mu)/sd,y)
    return (mu,sd,net.coefs_[0],net.intercepts_[0],net.coefs_[1].flatten(),net.intercepts_[1])
def score(params,x):
    m,s,w,b,v,c=params
    return np.tanh((x-m)/s@w+b)@v+c[0]
def rule(K,A,B):
    # Fixed budgets, ties resolve in favor of less speculation.
    return min((sum(np.where(K<=h,B,A)),h) for h in [0,160,320,480,800,1280,1600])[1]
def build(tab,dest):
    assert len(tab)==162 and len({r['block'] for r in tab})==len(tab)
    assert all(r['parent'] in p.valid.groups['train'] for r in tab)
    X=np.array([[float(r[c]) for c in cols] for r in tab])
    groups=np.array([r['parent'] for r in tab])
    K,A,B=(np.array([float(r[c]) for r in tab]) for c in ['k','base','early'])
    y=(B<A)
    # Use a conservative 4:1 predicted odds; default to V outside the screened range.
    take=np.zeros(len(tab),bool);cut=np.zeros_like(take)
    for g in sorted(set(groups)):
        tr=groups!=g;te=~tr
        take[te]=(score(fit(X[tr],y[tr]),X[te])>=math.log(4.))&(K[te]<=1600)
        cut[te]=K[te]<=rule(K[tr],A[tr],B[tr])
    model=fit(X,y)
    best=rule(K,A,B)
    assert all(np.isfinite(v).all() for v in model)
    vals=np.concatenate([w.flatten() for w in model])
    assert vals.size==93
    (dest/'policy19.txt').write_bytes(('19 10 6\n'+' '.join('%.17g'%v for v in vals)+'\n').encode('ascii'))
    def stats(mask):
        return dict(shifted=int(mask.sum()),wins=int((mask&y).sum()),seconds=float(np.where(mask,B,A).sum()))
    res=dict(note='Training diagnostics only. Leave one parent out for stopping head. GAT saw all training parents.',
        pairs=len(tab),parents=len(set(groups)),all_V=float(A.sum()),always_early=float(B.sum()),
        oof_head=stats(take),oof_rule=stats(cut),threshold=best,weights=p.digest(dest/'policy19.txt'))
    p.dump(dest/'fit19.json',res)
    print(res)
    return model
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--collect',action='store_true')
    ap.add_argument('--out',type=Path,required=True)
    arg=ap.parse_args()
    arg.out.mkdir(parents=True,exist_ok=True)
    if arg.collect:
        table=inputs()
        p.table(arg.out/'pairs19.csv',table)
    else:table=p.rows(here/'pairs19.csv')
    build(table,arg.out)
