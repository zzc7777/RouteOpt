"""Offline instructional targets for keeping observed route prices bounded.

One GNN, trained only on real orders in the fitting mothers. Each event is
an independent LP problem. A cold pricing log supplies reference directions
only to this offline teacher. The inference driver never reads those logs.
"""
from common27 import *
import argparse
import numpy as np
from collections import Counter
import time
import budget27 as b
import native27,label27,export27,counter27


def source():
    return hashes(['teach27.py','budget27.py','face27.py','menu27.py','counter27.py',
                   'together27.py','label27.py','export27.py','native27.py'])


def turn(case,items,record,meta):
    parent,key,signature,x,_=case
    req((parent,key,signature,x,parent in INNER)==tuple(record[n]for n in
        ('parent','key','sig','x','inner'))and pr.SPLIT[parent]=='train','not a training event')
    stop=meta['support_end'][key]
    params,_,path=counter27.frame(case,items,stop)
    master,keys,geom=b.problem(params,path)
    probes=list(b.directions(record,meta['price_scope'][key],stop,keys))
    value,script,closed=b.reference(master,probes)
    cap=min(160,2*len(geom[2])+4)
    picked=b.select(master,geom,items,script,cap)
    # A single action may provide two vehicles, but needs just one target.
    actions={tuple(int(i)for i in row[:4])for row in master[0][picked]}
    req(len({a[:2]for a in actions})==len(actions)and len(actions)<=cap,
        'multiple intervals for one action')
    votes=sum(script[a]for a in actions)
    rows=[];stats=Counter(states=1,probes=len(probes),closed=len(closed),labels=len(actions),
                nonempty=int(bool(actions)),slots=int(picked.sum()),capped=int(picked.sum()==cap))
    for a in sorted(actions):
        w=script[a]/votes
        rows.append([*a,w])
        stats['op'+str(a[1])]+=w
        stats['multi']+=w*int(a[2]>=0 and a[3]>a[2])
    return np.array(rows,dtype='<f8').reshape(-1,5),stats


def check(name):
    meta,_=label27.read(name)
    req(meta['kind']=='directional' and meta['teacher_code']==source(),'label program changed')
    seen=Counter();mothers=set()
    for parent,key,x,items,z,y in label27.cases(name):
        seen['inner'if parent in INNER else 'fit']+=1
        mothers.add(parent)
        req(len(set(map(tuple,y[:,:2])))==len(y)and pr.SPLIT[parent]=='train','training outputs')
    req(all(seen[k]==meta['stats'][k]['nonempty']for k in ('fit','inner')),'wrong row counts')
    print('Nonempty',dict(seen),'mothers',len(mothers),'digest',meta['sha'])


def build(name):
    graph='visits1'
    code=source();origin=label27.source(graph)
    out=storage('imitation',name)
    req(not out.exists(),'existing data, use --verify')
    meta=f.read(OUT/'native/done.json')
    start=time.perf_counter()
    data=bytearray();sizes=[]
    counts={'fit':Counter(),'inner':Counter()}
    for (case,items,_),record in zip(export27.load(graph),native27.load(),strict=True):
        parent,key=case[:2]
        try:
            y,stats=turn(case,items,record,meta)
        except Exception as exc:
            raise ValueError('Failed on '+key)from exc
        part='inner' if parent in INNER else 'fit'
        counts[part].update(stats)
        data.extend(y.tobytes())
        sizes.append([key,len(items),len(y)])
        if len(sizes)%25==0:print(len(sizes),'training archives',round(time.perf_counter()-start,1),
                                  'seconds',flush=True)
    req(len(sizes)==502 and source()==code and label27.source(graph)==origin,'changed training archive')
    out.mkdir(parents=True)
    receipt=dict(name=name,graph=graph,kind='directional',teacher_code=code,source=origin,
                 sha=f.digest(data),sizes=sizes,stats=counts)
    f.publish(out/'target.bin',bytes(data))
    f.publish(out/'done.json',f.encoded(receipt))
    for k,v in counts.items():print(k,dict(v))
    check(name)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name')
    p.add_argument('--verify',action='store_true')
    args=p.parse_args()
    setup()
    if args.verify:check(args.name)
    else:
        with f.exclusive(OUT):build(args.name)
