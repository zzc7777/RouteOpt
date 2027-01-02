"""Training-only benchmark of flexible, order-preserving route repair.

Score a family of children of one *real* old column. No price from a later
call is available online. Prices here are labels/diagnostics only.
"""
from exchange26 import (HERE,OUT,V8,pr,f,os,np,EPS,rankcheck25,prior,old,req,
                        train_points,INNER,checker,repaired,projected,REPEAT)
from order26 import templates,InOrder
from collections import Counter,defaultdict
from coverage26 import qualities,greedy
import subprocess
import argparse
import shutil

ROOT=pr.ROOT
BUILD=OUT/'decoder'
EXE=BUILD/('Release/history26.exe' if os.name=='nt' else 'history26')
DT=np.dtype([('rc','<f8'),('key','<i4'),('gap','<i4'),('lo','<u8'),('hi','<u8'),('work','<i4')])

def decoder_files():
    return {k:f.sha(HERE/k) for k in ('CMakeLists.txt','order_dp26.hpp','order_dp26.cpp')}

def build():
    req(OUT.resolve()==OUT and BUILD.resolve()==BUILD and EXE.resolve()==EXE,'build redirection')
    if BUILD.exists():
        marker=BUILD/'owner26'
        req(marker.is_file() and marker.read_bytes()==b'history26','unrecognized decoder directory')
    else:
        BUILD.mkdir(parents=True)
        (BUILD/'owner26').write_bytes(b'history26')
    cmake=shutil.which('cmake')
    req(cmake,'CMake not found')
    subprocess.run([cmake,'-S',str(HERE),'-B',str(BUILD),'-DCMAKE_BUILD_TYPE=Release'],check=True)
    subprocess.run([cmake,'--build',str(BUILD),'--config','Release','-j','1'],check=True)
    subprocess.run([str(EXE),'test'],check=True)
    # Contents, not modification times, identify this tested binary.
    seal=BUILD/'tested.sha'
    seal.write_text(f.sha(EXE)+'\n'+' '.join(decoder_files().values()),'ascii')

def validate():
    req(EXE.resolve()==EXE and EXE.is_file() and
        (BUILD/'tested.sha').read_text('ascii')==f.sha(EXE)+'\n'+' '.join(decoder_files().values()),
        'build/test decoder before use')

def current(path):
    plan,x,starts,cust,depot=projected(path)
    z=templates(path,cust,x)
    seq=InOrder(z)
    maxi=[q for q in z if seq.parents(q).bit_count()==1]
    req(maxi,'no projected template')
    # The plan is measured separately, even when contained in a longer order.
    options=list(dict.fromkeys(maxi+[q for q in z if z[q] and q not in maxi]))
    return plan,x,starts,cust,depot,z,seq,maxi,options

def payload(x,starts,cust,depot,orders,prices,origins=None):
    # Customer ids and vehicle keys occupy different spaces.
    idx={v:j for j,v in enumerate(cust,1)}
    data=[]
    def row(*v):data.append(' '.join(map(str,v)))
    row(len(cust),len(starts),len(orders),len(prices),idx[x],depot[2])
    for stop in cust.values():
        row(*stop[2:],f.distance(stop,depot),*[f.distance(stop,v)for v in cust.values()])
    for k,v in starts.items():
        row(k,*v[2:],*[f.distance(v,u)for u in cust.values()])
    for r,seq in enumerate(orders):
        row(*(() if origins is None else (origins[r],)),len(seq),*[idx[v]for v in seq])
    for _,y,u in prices:
        req(y.keys()==cust.keys() and set(u)==set(starts)-{0},'dual rows')
        row(*(y[v]for v in cust),*(u.get(k,0.)for k in starts))
    return ('\n'.join(data)+'\n').encode('ascii')

def decode(parts,prices,min_old):
    plan,x,starts,cust,depot,z,seq,maxi,orders=parts
    data=payload(x,starts,cust,depot,orders,prices)
    result=subprocess.run([str(EXE),str(min_old)],input=data,stdout=subprocess.PIPE,check=True)
    table=np.frombuffer(result.stdout,DT).reshape(len(prices),len(orders))
    req(not np.isnan(table['rc']).any() and not np.isneginf(table['rc']).any(),'invalid decoder prices')
    req(np.array_equal(table['key']>=0,np.isfinite(table['rc'])),'invalid emptiness')
    return table

def witness(r,order,x):
    mask=int(r['lo'])+(int(r['hi'])<<64)
    gap=int(r['gap'])
    old=tuple(v for j,v in enumerate(order) if mask&(1<<j))
    req(mask.bit_length()<=len(order) and -1<=gap<=len(old),'bad suffix reconstruction')
    return int(r['key']),old if gap<0 else old[:gap]+(x,)+old[gap:]

def checked_witness(rec,order,x,price,min_old,cost):
    k,q=witness(rec,order,x)
    _,y,u=price
    req(k>=0 and len(q)>=2 and len(q)-int(x in q)>=min_old,'empty solution')
    value=cost(k,q)-sum(y[v]for v in q)-u.get(k,0.)
    req(abs(value-rec['rc'])<2.e-6,'mismatched optimal child')
    return k,q

def source_rank(path,cust,x):
    rows=path.read_text('ascii').splitlines()
    n,m,p,k=map(int,rows[0].split()[6:10])
    values={}
    for t,s in enumerate(rows[n+m+2:n+m+2+p+k]):
        r=s.split()
        rc,wt=(0.,1.) if t<p else map(float,r[:2])
        origin,size,*q=map(int,r[0 if t<p else 2:])
        seq=tuple(dict.fromkeys(v for v in q if v in cust))
        if not seq:continue
        req(x not in seq and len(q)==size,'prior input error')
        val=max(-50.,min(200.,rc))
        values[seq]=max(values.get(seq,-1.e6),20.*wt-val)
    return values

def pick_order(path,x,cust,orders,edits,features,predict):
    """Strong rule vs existing network transferred without training.

    Credit an entire maximal order for the most promising contained order.
    This is a ranking diagnostic. No candidate is marked priceable here.
    """
    library=InOrder({q:False for q in orders})
    def promote(scores):
        v=np.full(len(orders),-np.inf)
        for q,val in scores.items():
            b=library.parents(q)
            req(b>0,'a projection lacks a maximal parent')
            while b:
                j=(b&-b).bit_length()-1;b&=b-1
                v[j]=max(v[j],val)
        return v
    score=source_rank(path,cust,x)
    def rank(v):
        return np.array(sorted(range(len(orders)),key=lambda j:(-v[j],-score[orders[j]],-len(orders[j]),orders[j])))
    def carry(vals):
        by={}
        for (k,q),v in zip(edits,vals,strict=True):
            child=tuple(i for i in q if i!=x)
            by[child]=max(by.get(child,-np.inf),float(v))
        return rank(promote(by))
    canonical=rank(np.array([score[o]for o in orders]))
    # A length-first baseline is essential since a longer order may
    # implicitly open many more columns at the same number of parents.
    return {'previous':canonical,
            'long':rank(list(map(len,orders))),
            'lifted':rank(promote(score)),
            'rule25':carry(rankcheck25.rule(features)),
            'net25':carry(predict(features,edits))}


def compare_fixed(d,parts,prices,edits,features,predict,best,t,cost):
    # Compare four search neighborhoods on IDENTICAL v8 nominations.
    # Also check all eligible fixed placements, independently of any rank.
    plan,x,starts,cust,depot,z,seq,maxi,options=parts
    scores=predict(features,edits)
    order=sorted(range(len(edits)),key=lambda j:(-scores[j],edits[j]))
    cap=min(160,2*len(cust)+4)
    locked=[edits[j]for j in order]
    ranks={k:i for i,k in enumerate(starts)}
    labels=['fixed','gap','start','both']
    vals={}
    for mode in labels:
        group=locked if mode=='fixed' else locked[:cap]
        data=payload(x,starts,cust,depot,[q for k,q in group],prices,[ranks[k]for k,q in group])
        proc=subprocess.run([str(EXE),mode],input=data,stdout=subprocess.PIPE,check=True)
        table=np.frombuffer(proc.stdout,DT).reshape(len(prices),len(group))
        for label,cutoff in ([(mode,cap),('fixedAll',len(group))] if mode=='fixed' else [(mode,cap)]):
            val=table['rc'][:,:cutoff]
            vals[label]=val.min(1)
            req((best<=vals[label]+EPS).all(),'maximal order lost a repair')
            for row,j in enumerate(val.argmin(1)):
                record=table[row,j]
                if not np.isfinite(record['rc']):continue
                k,q=group[j]
                witness_key,r=checked_witness(record,tuple(a for a in q if a!=x),x,prices[row],1,cost)
                if mode in ('fixed','gap'):req(k==witness_key,'unlocked start')
                if mode in ('fixed','start'):
                    it=iter(q)
                    req(all(v in it for v in r),'unlocked disclosure')
    req((vals['fixedAll']<=vals['fixed']+EPS).all(),'changed nomination')
    for label in ('gap','start'):
        req((vals[label]<=vals['fixed']+EPS).all()and(vals['both']<=vals[label]+EPS).all(),
            'increasing family lost optimal witness')
    for label,g in vals.items():
        hit=g<-EPS;extra=hit&(vals['fixed']>=-EPS)
        d[label+'hit']=int(hit.sum())
        d[label+'s']=float(t[hit].sum())
        d[label+'new']=int(extra.sum());d[label+'extra_s']=float(t[extra].sum())
        use=best<-EPS
        d[label+'quality']=float((np.maximum(-g[use],0.)/-best[use]).sum())
        d[label+'top']=int((use&(g<=best+EPS)).sum())
    extra=(best<-EPS)&(vals['fixedAll']>=-EPS)
    d['above_fixed']=int(extra.sum());d['above_fixed_s']=float(t[extra].sum())

def audit(item,min_old,predict):
    parent,key,x,path,hashes,edits,z=item
    a,t,act,hits=old.opportunities(key,hashes,edits,z)
    root=prior.LAB/'teach'/key
    files=root/f.read(root/'record.json')['folder']
    prices=old.prices(files/'prices.csv')
    parts=current(path)
    plan,x0,starts,cust,depot,raw,seq,maxi,options=parts
    req(x==x0 and len(cust)==int(a['n']) and len(prices)==len(t),'input alignment')
    cost=checker(starts,cust,depot)
    base=repaired(cost,plan,x,starts,cust)
    known=hits.any(axis=0)
    for i,(_,y,u)in enumerate(prices):
        known[i]|=any(cost(k,q)-sum(y[v]for v in q)-u.get(k,0.)<-EPS for k,q in base)
    table=decode(parts,prices,min_old)
    v=table['rc']
    lim=len(maxi)
    val=v[:,:lim]
    best=val.min(1)
    req(not np.any(best[~act]<-EPS),'negative priced route at closure')
    if min_old==1:req(not (known&(best>=-EPS)).any(),'lost genuine direct repair')
    for i,j in enumerate(val.argmin(1)):
        # Verify the cheapest available child at every price. Also verify
        # deterministic samples of the remainder against the physical input.
        for g in {j,0,lim-1,(17*i+9)%lim,len(options)-1}:
            if np.isfinite(v[i,g]):checked_witness(table[i,g],options[g],x,prices[i],min_old,cost)
    d=Counter(states=1,stage_s=float(a['seconds']),exact_s=float(a['exact_s']),
              productive=int(act.sum()),productive_s=float(t[act].sum()),
              direct=int(known.sum()),direct_s=float(t[known].sum()),
              missing=int((act&~known).sum()),missing_s=float(t[act&~known].sum()),
              templates=len(raw),maximal=lim,calls=lim*len(t),steps=int(table['work'][:,:lim].sum()))
    d['peak']=int(table['work'][:,:lim].max())
    gain=np.maximum(0.,-best)
    verified=set()
    def inspect(label,subset):
        partial=v[:,subset]
        which=np.asarray(subset)[partial.argmin(1)]
        g=partial.min(1)
        for i,j in enumerate(which):
            if np.isfinite(g[i]) and (i,j) not in verified:
                checked_witness(table[i,j],options[j],x,prices[i],min_old,cost)
                verified.add((i,j))
        mask=g<-EPS
        new=mask&~known
        use=best<-EPS
        q=np.maximum(0.,-g[use])/gain[use]
        d[label+'hit']=int(mask.sum())
        d[label+'s']=float(t[mask].sum())
        d[label+'new']=int(new.sum())
        d[label+'extra_s']=float(t[new].sum())
        d[label+'quality']=float(q.sum())
        d[label+'top']=int((use&(g<=best+EPS)).sum())
        d[label+'steps']=int(table['work'][:,subset].sum())
    inspect('all',list(range(lim)))
    which=[j for j,o in enumerate(options)if raw[o]]
    if which:inspect('plan',which)
    needs=act&~known&(best<-EPS)
    take=table[np.arange(len(best)),val.argmin(1)]
    d['novel_event']=int(np.sum(needs&(take['gap']>=0)))
    d['novel_event_s']=float(t[needs&(take['gap']>=0)].sum())
    strategies=pick_order(path,x,cust,maxi,edits,z,predict)
    budgets=[('one',1),('four',4),('small',max(1,len(cust)//2)),
             ('full',len(cust)),('wide',min(160,2*len(cust)+4))]
    strategies['hindsight']=greedy(qualities(val),max(k for _,k in budgets))
    for label,idx in strategies.items():
        for name,cap in budgets:
            inspect(label+'_'+name,idx[:cap])
    if min_old==1:compare_fixed(d,parts,prices,edits,z,predict,best,t,cost)
    return d

def run(min_old,limit=0):
    validate()
    fit,predict=rankcheck25.load('repeatp')
    req(fit['model']==REPEAT,'wrong transferred network')
    agg=defaultdict(Counter);peak=0
    for j,item in enumerate(train_points()):
        if limit and j>=limit:break
        n=round(float(item[-1][0,34])*60)
        d=audit(item,min_old,predict)
        peak=max(peak,d.pop('peak'))
        for name in ('all','large' if n>=30 else 'small',item[0]):agg[name].update(d)
    if not limit:req(agg['all']['states']==183 and agg['all']['productive']==907,'teacher changed')
    print('Training inner holdout only. Keep at least',min_old,'old stops, peak extensions',peak)
    for group in ('all','large','small'):
        if not agg[group]:continue
        d=agg[group]
        print(group,*[k+'='+format(d[k],'.6g') for k in ('states','stage_s','exact_s',
            'productive','productive_s','direct','direct_s','missing','missing_s',
            'templates','maximal','calls','steps','novel_event','novel_event_s')])
        if min_old==1:
            print('above entire v8 fixed-position pool',d['above_fixed'],format(d['above_fixed_s'],'.6g'))
            print('SAME nominations. Extras vs fixed. Count, s, extra, extra_s, gain, best')
            for name in ['fixed','gap','start','both','fixedAll']:
                print(name,*[format(d[name+t],'.6g') for t in ('hit','s','new','extra_s','quality','top')])
        print('Extras vs full direct repairs. Name, hits, original seconds, extra hits, extra seconds, sum relative gain, best hits, DP extensions')
        for name in ['all','plan']+[k+'_'+s for k in ('previous','long','lifted','rule25','net25','hindsight')
                                         for s in ('one','four','small','full','wide')]:
            print(name,*[format(d[name+t],'.6g') for t in ('hit','s','new','extra_s','quality','top','steps')])
    for g in sorted(INNER):
        d=agg[g]
        print(g,*[format(d[k],'.5g')for k in ('states','missing','allnew','allextra_s','allhit')])
    return agg

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('build','audit','test'))
    cli.add_argument('--min-old',type=int,default=1,choices=(1,2))
    cli.add_argument('--limit',type=int,default=0)
    a=cli.parse_args()
    if a.action=='build':build()
    elif a.action=='test':
        validate()
        subprocess.run([str(EXE),'test'],check=True)
    else:
        if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
        run(a.min_old,a.limit)
