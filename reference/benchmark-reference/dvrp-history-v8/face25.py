"""Offline supervision for historical edits that cut off degenerate prices.

Use only the training parents. Start from the one-stop and empty columns plus
the exact support of a complete feasible edit LP. Every restricted LP along
the path has the SAME objective. A violated omitted column can therefore
change the selected dual, but cannot improve this restricted optimum.
These prices never enter online pricing, and say nothing about full closure.
"""
from pathlib import Path
from collections import Counter
import os,sys,argparse

if __name__=='__main__':
    for var in ('OMP_NUM_THREADS','MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','NUMEXPR_NUM_THREADS'):
        os.environ[var]='1'

import numpy as np
import bankteach25 as bank
from bankteach25 import PINS,N,OUT,pr,req,f

HERE=Path(__file__).resolve()
HOME=OUT/'supervision/face1'
ROUNDS=8

def provenance():
    record=bank.HOME/'record.json'
    info=f.read(record)
    bank._check_manifest(info)
    req(info['source']==f.sha(bank.SOURCE) and info['targets']==f.sha(bank.HOME/'targets.bin'),
        'wrong edit LP teacher')
    return dict(**PINS,source=f.sha(HERE),teacher=info['source'],labels=info['targets'],
                lp=f.sha(record),rounds=ROUNDS,threshold=bank.NEG)

def read_faces(manifest):
    bank._check_manifest(manifest)
    req(HOME.resolve()==HOME,'redirected face target')
    header=f.read(HOME/'record.json')
    req(all(header[k]==v for k,v in provenance().items()),'teacher source mismatch')
    raw=(HOME/'weights.bin').read_bytes()
    req(header['sha']==f.digest(raw) and len(raw)==4*N and header['dtype']=='<f4','changed price probes')
    v=np.frombuffer(raw,dtype='<f4')
    req(np.isfinite(v).all() and v.min()>=0 and v.max()<=1.,'shape or weights')
    offset=0
    for info,part in zip(f.read(bank.HOME/'record.json')['cases'],header['cases'],strict=True):
        req(info['offset']==offset and info['key']==part['key'],'wrong alignment')
        end=offset+info['actions']
        req(abs(v[offset:end].sum(dtype=float)-float(bool(part['cuts'])))<1.e-6,'wrong face mass')
        offset=end
    req(offset==N,'truncated face labels')
    return v.copy()

def probes(a,c,base,solution,optimum,rounds=ROUNDS):
    # The LP is finite and continuous. No penalty terms, RHS changes, presolve
    # assumptions, future requests or full-instance oracle prices are needed.
    m=len(solution)
    req(len(c)==base+m and a.shape[1]==len(c),'unaligned bank')
    include=np.r_[np.ones(base,dtype=bool),solution>1.e-8]
    weights=np.zeros(m,dtype=float)
    log=[]
    for _ in range(rounds):
        if include.all():break
        sel=np.flatnonzero(include)
        value,_,dual,_=bank._solve(a[:,sel],c[sel])
        req(abs(value-optimum)<=bank.TOL,'restricted support lost optimum')
        residual=c[base:]-a[:,base:].T@dual
        req(np.isfinite(residual).all() and np.all(residual[include[base:]]>=-bank.TOL),
            'violation already present')
        neg=np.flatnonzero(residual<bank.NEG)
        if not len(neg):break
        # A sparse separating set. Each customer or occupied vehicle nominates
        # its most violated alternative. Keep unselected ties as soft targets.
        severity=-residual[neg]
        weights[neg]+=severity/severity.sum()
        order=neg[np.argsort(-severity,kind='stable')]
        won=np.zeros(a.shape[0],bool)
        add=[]
        for j in order:
            k=int(base+j)
            rows=a.indices[a.indptr[k]:a.indptr[k+1]]
            if won[rows].all():continue
            won[rows]=True
            add.append(k)
        req(0<len(add)<=a.shape[0] and not include[add].any(),'empty separating batch')
        include[add]=True
        log.append((int(len(neg)),len(add),float(severity.max())))
    if log:weights/=len(log)
    req(np.all(weights[solution>1.e-8]==0),'support cut itself off')
    return weights,log

def build():
    import scipy
    if (HOME/'record.json').is_file():
        read_faces(PINS)
        print('Verified cached face supervision')
        return
    sig=provenance()
    complete=f.read(bank.HOME/'record.json')['cases']
    labels=bank.read_targets(PINS)
    data=np.zeros(N,dtype='<f4')
    cases=[]
    stats={False:Counter(),True:Counter()}
    for i,key,inner,offset,starts,customers,depot,edits,x in bank._states():
        full=complete[i]
        req((full['key'],full['inner'],full['offset'],full['actions'])==(key,inner,offset,len(edits)),
            'bad state')
        a,c,base=bank._matrix(starts,customers,depot,edits,x)
        req(base==full['base'],'different initial master')
        section=slice(offset,offset+len(edits))
        w,path=probes(a,c,base,labels[section,0],full['value'])
        data[section]=w
        counter=stats[inner]
        counter.update(states=1,active=int(bool(path)),passes=len(path),positive=int((w>0).sum()),
                       picked=sum(z[1] for z in path),capped=int(len(path)==ROUNDS))
        cases.append(dict(key=key,cuts=path))
        if (i+1)%100==0 or i==504:print(i+1,'train',stats[False],'inner',stats[True],flush=True)
    req(len(cases)==len(complete)==505 and sig==provenance(),'inconsistent training input')
    blob=data.tobytes()
    meta=dict(**sig,sha=f.digest(blob),dtype='<f4',cases=cases,train=stats[False],inner=stats[True],
              scipy=scipy.__version__,numpy=np.__version__,python=sys.version)
    f.publish(HOME/'weights.bin',blob)
    f.publish(HOME/'record.json',f.encoded(meta))
    req(np.array_equal(read_faces(PINS),data),'self-check failed')

def selfcheck():
    from scipy.sparse import csc_matrix
    # Master x_1+x_12=1, x_2+x_12=1. The third column alone is primal optimal.
    # The fourth covers customer 2 more cheaply than the second. Use a tiny
    # nondegenerate objective too; check both feasibility and the cost identity.
    a=csc_matrix(np.array([[1.,0.,1.,0.,1.],[0.,1.,1.,1.,0.]]))
    c=np.array([2.,2.,1.,.6,.6])
    val,x,_,_=bank._solve(a,c)
    w,log=probes(a,c,2,x[2:],val)
    req(abs(val-1.)<1.e-8 and w[0]==0 and (not log or abs(w.sum()-1)<1.e-8),'bad toy case')
    try:probes(a,c,2,np.zeros(3),val)
    except ValueError as exc:req('lost optimum'in str(exc),'wrong rejection')
    else:raise AssertionError('accepted an invalid primal witness')
    print('Toy LP and incomplete support checks passed',log)

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('action',choices=('build','selfcheck','verify'))
    arg=cli.parse_args()
    if arg.action=='selfcheck':selfcheck()
    else:
        with f.exclusive(OUT):
            if arg.action=='build':build()
            else:print('Verified',int((read_faces(PINS)>0).sum()),'individual blockers')
