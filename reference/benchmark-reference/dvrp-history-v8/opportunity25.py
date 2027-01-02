"""Which prior-stage edits could have produced a negative column at the
original price vectors, before calling the complete pricing algorithm?

No solver. Training parents only. This is NOT an estimate of saved time.
A hit says nothing about later prices or certificate work after reoptimization.
"""
import os
for flag in ('MKL_NUM_THREADS','OPENBLAS_NUM_THREADS','OMP_NUM_THREADS'):
    os.environ[flag]='1'
import argparse
from collections import Counter
from pathlib import Path
import rankcheck25 as r
from rankcheck25 import np, req, prior, f, INNER


def prices(path):
    def read(raw):
        return {int(i):float(v) for i,v in (p.split('=') for p in raw.split('|') if p)}
    eligible=[]
    for i,z in enumerate(f.rows(path)):
        if z['valid']==z['exact']==z['late']=='1' and z['soft']=='0':
            eligible.append((i,read(z['y']),read(z['u'])))
    req(eligible,'no eligible closed teacher price')
    return eligible


def reduced(routes,features,trace):
    # Columns are elementary. The final training price is an uncut
    # terminal-price witness at the root, not an online input.
    n0=trace[0]
    keys=[*n0[1],*(-k for k in n0[2])]
    col={j:i for i,j in enumerate(keys)}
    cost=np.round(features[:,10].astype(np.float64)*200.,1)
    inc=np.zeros((len(routes),len(keys)),dtype=np.float64)
    for i,(k,q) in enumerate(routes):
        if k:inc[i,col[-k]]=1.
        for v in q:inc[i,col[v]]=1.
    dual=np.array([[a[j]if j>0 else b[-j]for j in keys]for _,a,b in trace])
    rc=cost[:,None]-inc@dual.T
    req(np.isfinite(rc).all() and rc[:,-1].min()>=-2.e-4,'bad uncut terminal price')
    return rc


def opportunities(key,hashes,edits,x):
    d=prior.LAB/'teach'/key
    q=f.read(d/'record.json')
    req(q['parent']in INNER and q['split']=='train' and q['block']==key,'wrong teacher')
    w=d/q['folder']
    req(all(f.sha(w/name)==hashes[name]for name in ('prices.csv','stages.csv','target17.txt')),'source changed')
    path=w/'prices.csv'
    trace=prices(path)
    rc=reduced(edits,x,trace)
    # Verify alignment of optional auxiliary timings independently against
    # the archived stage totals. Neither stage duration nor individual
    # pricing times enter supervision.
    passes=f.rows(w/'passes.csv')
    log=f.rows(path)
    z,=f.rows(w/'stages.csv')
    req(len(log)==1+len(passes) and log[0]['late']=='0' and
        all(a['late']=='1' and (a['exact']=='1')==(b['level']=='2') and a['soft']==b['soft']
            for a,b in zip(log[1:],passes,strict=True)),'pass alignment')
    req(len([p for p in passes if p['level']=='2'])==int(z['root_exact']),'missing exact pass')
    times=np.array([float(passes[i-1]['pricing'])for i,_,_ in trace])
    productive=np.array([int(passes[i-1]['add'])>0 for i,_,_ in trace])
    req(times.sum()<=float(z['exact_s'])+.0001 and np.all(times>=0),'root vs tree time')
    hits=rc<-1.e-5
    req(not np.any(hits[:,~productive]),'candidate at a zero-column root pass')
    return z,times,productive,hits


def run(names):
    fits={k:r.load(k)for k in names}
    fit=next(iter(fits.values()))[0]
    for q,_ in fits.values():
        req(q['twin'] and not q['release'] and q['teacher_index']==prior.PIN and
            all(q['manifest'][v]==fit['manifest'][v]for v in ('inputs','features','edits')),'different action sets')
    total=Counter()
    for key,sig,fresh,hashes,edits,x in r.states(fit):
        req(f.sha(prior.LAB/'inputs'/(key+'.dat'))==sig,'history input')
        z,times,active,hits=opportunities(key,hashes,edits,x)
        n=int(z['n'])
        total.update(states=1,lp_s=float(z['lp']),eligible=len(times),productive=int(active.sum()),
                     stage_s=float(z['seconds']),exact_s=float(z['exact_s']),productive_s=times[active].sum())
        scores={'rule':r.rule(x)}
        scores.update({k:predict(x,edits)for k,(_,predict)in fits.items()})
        selected={'all':np.arange(len(edits))}
        for k,v in scores.items():
            order=sorted(range(len(edits)),key=lambda j:(-v[j],edits[j]))
            for rate in (1,2,4):
                subset=order[:min(160,rate*n+4)]
                if k=='rule':req((x[subset,3]<4).all(),'rule clipping')
                selected[k+'/b'+str(rate)]=subset
        for k,take in selected.items():
            mask=hits[take].any(axis=0)
            total[k+'_hits']+=int(mask.sum())
            total[k+'_seconds']+=times[mask].sum()
    print('Teacher root LPs. Time refers to ORIGINAL calls, not predicted savings.')
    print(' '.join(k+'='+format(v,'.7g') for k,v in total.items() if not k.endswith(('_seconds','_hits'))))
    for k in selected:
        print(k,'negative hits',total[k+'_hits'],'of',total['productive'],'seconds %.5f'%total[k+'_seconds'])
    return total

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('names',nargs='*',default=['grow2'])
    run(p.parse_args().names)
