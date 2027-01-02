"""Distill signed, actually submitted root routes into source-relative edits.

Templates are the real projected orders before considering x. They are not
potential outcomes. Represent each teacher route by the shortest contiguous
erasure transforming an old order into the teacher's old-customer list plus
an admission bit for x. The teacher never supplies a slot, arc or new start.
"""
from common27 import *
import export27,native27
import numpy as np
import argparse
from collections import Counter
import math


def source(graph):
    return dict(code=hashes(('label27.py','native27.py','common27.py','export27.py')),
                graph=f.sha(storage('graph',graph)/'done.json'),
                teacher=f.sha(OUT/'native'/'done.json'))


def matches(orders,wanted):
    """Map target sequences to all their shortest edit witnesses."""
    full={q:i for i,q in enumerate(orders)}
    req(len(full)==len(orders),'nonunique parent')
    result={q:[(full[q],-1,-1)] for q in wanted if q in full}
    left=wanted-full.keys()
    for i in sorted(range(len(orders)),key=lambda j:len(orders[j])):
        q=orders[i]
        for a in range(len(q)):
            for b in range(a+1,len(q)+1):
                if b-a==len(q):continue
                body=q[:a]+q[b:]
                if body not in left:continue
                items=result.setdefault(body,[])
                if not items or len(orders[items[0][0]])==len(q):
                    items.append((i,a,b-1))
    return result


def convert(orders,x,row,stop,kind):
    def key(q):
        return tuple(t for t in q if t!=x),int(x in q)
    calls=[]
    if kind=='support':
        votes=Counter()
        for k,q,w in row['support']:
            if len(q)>1 and len(set(q))==len(q):votes[key(q)]+=float(w)
        if votes:calls.append(votes)
    else:
        for level,records in row['calls'][:stop]:
            if kind=='late' and level!=2:continue
            votes=Counter()
            for k,q,cost,rc in records:
                if rc is None:continue
                req(rc<0. and len(q)>=2 and len(q)==len(set(q)),'invalid observed submission')
                # Multiple sources or insertion gaps with one output coverage
                # represent one decision. Do not reward artificial duplicates.
                votes[key(q)]=1.
            if votes:calls.append(votes)
    need={q for v in calls for q,take in v}
    witness=matches(orders,need)
    labels=Counter()
    stat=Counter(states=1,goals=len(need),matched=len(witness),calls=len(calls))
    for batch in calls:
        mass=sum(w for (q,_),w in batch.items() if q in witness)
        if mass<=0:continue
        stat['hit']+=1
        for (q,take),w in batch.items():
            alts=witness.get(q)
            if not alts:continue
            for i,l,r in alts:
                op=2*int(l>=0)+take
                labels[i,op,l,r]+=w/(mass*len(alts))
    total=sum(labels.values())
    stat['nonempty']=int(bool(labels))
    values=[]
    for (i,op,l,r),w in sorted(labels.items()):
        prob=w/total
        stat['mass'+str(op)]+=prob
        stat['multi']+=prob*(l>=0 and r>l)
        values.append([i,op,l,r,prob])
    return np.array(values,dtype='<f8').reshape(-1,5),stat


def build(name,graph,kind):
    p=storage('imitation',name)
    p.mkdir(parents=True,exist_ok=True)
    frozen=source(graph)
    if (p/'done.json').exists():
        info=f.read(p/'done.json')
        req(info['kind']==kind and info['graph']==graph,'another label set')
        read(name)
        print('verified',info['stats'])
        return
    cut=f.read(OUT/'native'/'done.json')['support_end']
    counts={'fit':Counter(),'inner':Counter()}
    data=bytearray()
    sizes=[]
    for (case,orders,z),target in zip(export27.load(graph),native27.load(),strict=True):
        parent,key,sig,x,_=case
        req((parent,key,sig,x,parent in INNER)==tuple(target[k]for k in
            ('parent','key','sig','x','inner')),'mixed samples')
        y,stats=convert([q for _,_,_,q in orders],x,target,cut[key],kind)
        counts['inner' if parent in INNER else 'fit'].update(stats)
        data.extend(y.tobytes())
        sizes.append([key,len(orders),len(y)])
        if len(sizes)%100==0:print(len(sizes),'of 502',flush=True)
    req(len(sizes)==502 and source(graph)==frozen,'unexpected training states or changed inputs')
    f.publish(p/'target.bin',bytes(data))
    meta=dict(name=name,graph=graph,kind=kind,source=frozen,sha=f.digest(data),sizes=sizes,stats=counts)
    f.publish(p/'done.json',f.encoded(meta))
    for k,s in counts.items():print(k,dict(s))
    print('Label digest',meta['sha'])


def read(name):
    p=storage('imitation',name)
    meta=f.read(p/'done.json')
    content=(p/'target.bin').read_bytes()
    req(meta['name']==name and meta['source']==source(meta['graph']) and
        len(meta['sizes'])==502 and f.digest(content)==meta['sha'],'label digest mismatch')
    data=np.frombuffer(content,dtype='<f8').reshape(-1,5)
    req(len(data)==sum(s[2]for s in meta['sizes']) and np.isfinite(data).all(),'partial label file')
    return meta,data


def cases(name):
    meta,data=read(name)
    off=0
    for (key,m,count),(case,items,values) in zip(meta['sizes'],export27.load(meta['graph']),strict=True):
        parent,k,signature,x,_=case
        req(k==key and len(items)==m,'different library')
        y=data[off:off+count];off+=count
        if not count:continue
        req((y[:,:4]==np.floor(y[:,:4])).all()and y[:,0].min()>=0 and y[:,0].max()<m
            and y[:,1].min()>=0 and y[:,1].max()<4 and abs(y[:,4].sum()-1.)<1.e-6
            and y[:,4].min()>0,'illegal edit label')
        yield parent,key,x,items,values,y
    req(off==len(data),'unused target')


def test():
    q=[(1,2,3,4,5),(1,2,3),(2,3,1),(4,5,2)]
    m=matches(q,{(1,3),(2,3),(1,2,3),(5,4),(1,5)})
    req(m[(1,3)]==[(1,1,1)] and m[(2,3)]==[(1,0,0),(2,2,2)]
        and m[(1,2,3)]==[(1,-1,-1)] and (5,4)not in m
        and m[(1,5)]==[(0,1,3)],'minimum deletion witness')
    row={'calls':[(0,[(0,[1,3],10,-2),(1,[1,3],14,-3),(1,[1,8,5],10,-4)]),
                  (2,[(0,[1,8,2,3],20,-3)])]}
    z,s=convert(q,8,row,2,'native')
    req(s['mass2']==.25 and s['mass3']==.25 and s['mass1']==.5,'voice per teacher')
    print('Shortest scripts, tied parents, unseen order, multi-visit edits and call weights checked.')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--graph',default='visits1')
    cli.add_argument('--kind',choices=['native','late','support'],default='native')
    args=cli.parse_args()
    test()
    if args.name!='test':
        setup()
        with f.exclusive(OUT):build(args.name,args.graph,args.kind)
