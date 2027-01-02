"""Single-price edit targets for the frozen 502 training states.

A tick is a change in the full customer/vehicle price vector across two
successive cost-pricing calls. Ignore the initialization row, stop at the
recorded ordinary root closure. The first three ticks are training times.
The optional fourth row preserves its actual tick >=3 and is diagnostic
only: the first subsequent productive ordinary EXACT call. No outcome of
a later call is used to compute any earlier target.
"""
from common27 import *
from collections import Counter
import argparse
import numpy as np
import export27

GRAPH = 'visits1'
EPS = 1.e-5


def source():
    return dict(code=hashes(('live_labels27.py','counter27.py','native27.py',
                             'export27.py','common27.py')),
                graph=f.sha(storage('graph',GRAPH)/'done.json'),
                teacher=f.sha(OUT/'native'/'done.json'))


def clock(case,row,receipt,full,native):
    """Cross-check the pricing-pass clock and return only the quoted decisions."""
    _,key=case[:2]
    path,folder=native.locate(case)
    _,_,starts,cust,_=native.projected(path)
    ids=[0,*sorted(cust),*(-k for k in sorted(starts))]
    stop=receipt['support_end'][key]
    scope=receipt['price_scope'][key]
    lag=folder/'passes.csv'
    req(f.sha(lag)==receipt['auxiliary'][key][0],'changed pass counts')
    passes=f.rows(lag)
    quotes=f.rows(folder/'prices.csv')
    req(len(quotes)==1+len(passes)==1+len(row['calls']) and
        quotes[0]['late']=='0' and 0<stop<=len(passes),'pricing alignment')
    previous=None
    tick=-1
    result=[]
    for t in range(stop):
        q,p=quotes[t+1],passes[t]
        lev,records=row['calls'][t]
        added=int(p['add'])
        req(q['late']=='1' and q['valid']=='1' and q['soft']==p['soft'] and
            int(p['level'])==lev and int(q['exact'])==int(lev==2) and
            scope[t]==('S' if q['soft']=='1' else 'H') and added>=len(records),
            'invalid price, level or additions at '+key)
        y,u=native.prices(q,cust,starts)
        prices=dict(y)
        prices.update({-k:v for k,v in u.items()})
        changed=prices!=previous
        if changed:tick+=1
        previous=prices
        req(tick<len(full) and np.array_equal(full[tick],[prices.get(k,0.) for k in ids]),
            'price index disagreement')
        early=changed and tick<3
        # Nonempty refers to actual additions before filtering repeated visits.
        diagnostic=tick>=3 and len(result)==3 and lev==2 and scope[t]=='H' and added>0
        if early or diagnostic:
            req(not early or lev in (0,1),'early clock reached exact pricing')
            result.append([tick,t,scope[t],lev,added,len(records),prices])
    req(tick+1==len(full) and [a[0] for a in result[:3]]==[0,1,2] and
        lev==2 and scope[stop-1]=='H' and added==0,'unexpected quote window')
    return result


def targets(g,action):
    """Best positive negative-RC benefit per mother. Keep/insert wins a tie."""
    use=(g[:,1]>g[:,0]+EPS).astype(int)
    best=g[np.arange(len(g)),use]
    parent=np.flatnonzero(best>EPS)
    if not len(parent):return np.empty((0,5),dtype='<f8')
    move=action[parent,use[parent]]
    req((move[:,0]//2==use[parent]).all(),'missing edit')
    weight=best[parent]/best[parent].sum()
    return np.column_stack((parent,move,weight)).astype('<f8',copy=False)


def summarize(c,quote,y):
    i,t,scope,level,added,kept,_=quote
    c['frames']+=1
    c[scope]+=1
    c['level'+str(level)]+=1
    c['nonempty']+=int(bool(len(y)))
    c['labels']+=len(y)
    c['added_without_kept']+=int(added>0 and kept==0)
    for op in range(4):
        c['mass'+str(op)]+=float(y[y[:,1]==op,4].sum())


def build(name):
    # Only offline extraction needs numba. Loading in the GPU environment does not.
    import counter27,native27
    dest=storage('quotes',name)
    frozen=source()
    receipt=f.read(OUT/'native'/'done.json')
    blocks=[]
    binary=bytearray()
    stats={k:[Counter() for _ in range(4)] for k in ('fit','inner')}
    for (case,items,_),row in zip(export27.load(GRAPH),native27.load(),strict=True):
        parent,key,sig,x,_=case
        req(tuple(row[k] for k in ('parent','key','sig','x','inner'))==
            (parent,key,sig,x,parent in INNER),'unexpected training state')
        split='inner' if parent in INNER else 'fit'
        params,_,_=counter27.frame(case,items,receipt['support_end'][key])
        quotes=clock(case,row,receipt,params[-2],native27)
        pairs=np.array([(q[0],q[0]) for q in quotes],dtype=np.int64)
        gain,action=counter27.pay(*params[:-1],pairs)
        req(np.isfinite(gain).all() and (gain>=0).all(),'non-finite or negative pay')
        frames=[]
        for j,q in enumerate(quotes):
            y=targets(gain[:,j],action[:,j])
            summarize(stats[split][j],q,y)
            frames.append([*q,len(y)])
            binary.extend(y.tobytes())
        blocks.append([key,len(items),frames])
        if len(blocks)%100==0:print(len(blocks),'of 502',flush=True)
    req(len(blocks)==502 and stats['fit'][0]['frames']==319 and
        stats['inner'][0]['frames']==183 and frozen==source(),'training split or source drift')
    clock_bytes=f.encoded(blocks)
    meta=dict(name=name,graph=GRAPH,source=frozen,sha=f.digest(binary),
              frames_sha=f.digest(clock_bytes),stats=stats,
              fields=['tick','cost_call_zero_based','scope','level','added','physical','prices','labels'],
              note='Train on ticks 0,1,2. The optional tick >=3 is diagnostic only. '
                   'Values are local to the archived current LP, including soft-box prices.')
    f.publish(dest/'target.bin',bytes(binary))
    f.publish(dest/'frames.json',clock_bytes)
    f.publish(dest/'done.json',f.encoded(meta))


def check(y,lens):
    if not len(y):return
    a,op,l,r=y[:,:4].astype(np.int64).T
    req((y[:,:4]==np.floor(y[:,:4])).all() and a[0]>=0 and a[-1]<len(lens) and
        (np.diff(a)>0).all() and (op>=0).all() and (op<4).all() and
        (y[:,4]>0).all() and abs(float(y[:,4].sum())-1.)<1.e-9,'bad target distribution')
    size=lens[a]
    cut=op>=2
    req(np.where(cut,(l>=0)&(l<=r)&(r<size), (l==-1)&(r==-1)).all() and
        (size-np.where(cut,r-l+1,0)+op%2>=2).all(),'illegal rewrite')


def load(name='clock1'):
    """Yield (case,items,z,[(tick,{customer_or_negative_car: price},y),...])."""
    dest=storage('quotes',name)
    meta=f.read(dest/'done.json')
    raw=(dest/'target.bin').read_bytes()
    clock_bytes=(dest/'frames.json').read_bytes()
    req(meta['name']==name and meta['graph']==GRAPH and meta['source']==source() and
        meta['sha']==f.digest(raw) and meta['frames_sha']==f.digest(clock_bytes),
        'changed labels, frames or dependencies')
    import json
    blocks=json.loads(clock_bytes)
    data=np.frombuffer(raw,dtype='<f8').reshape(-1,5)
    req(len(blocks)==502 and np.isfinite(data).all(),'partial quote data')
    offset=0
    for (case,items,z),(key,m,quotes) in zip(export27.load(GRAPH),blocks,strict=True):
        req(case[1]==key and m==len(items) and len(quotes) in (3,4) and
            [q[0] for q in quotes[:3]]==[0,1,2],'unexpected event or early window')
        lens=np.array([len(r[-1]) for r in items])
        frames=[]
        previous=-1
        keys=None
        for i,t,kind,level,n,k,d,count in quotes:
            req(t>previous and kind in ('H','S') and n>=k>=0 and 0<=count<=m and
                (level in (0,1) if len(frames)<3 else i>=3 and kind=='H' and level==2 and n>0),
                'bad timing or diagnostic selection')
            previous=t
            prices={int(a):float(b) for a,b in d.items()}
            req(0 not in prices and case[3] in prices and len(d)==len(prices) and
                (keys is None or keys==prices.keys()) and np.isfinite(list(prices.values())).all(),
                'invalid quote')
            keys=prices.keys()
            y=data[offset:offset+count]
            offset+=count
            req(len(y)==count,'missing target')
            check(y,lens)
            frames.append((i,prices,y))
        yield case,items,z,frames
    req(offset==len(data),'unused target data')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('name',nargs='?',default='clock1')
    parser.add_argument('--verify',action='store_true',help='read and check only')
    args=parser.parse_args()
    dest=storage('quotes',args.name)
    if not args.verify:
        setup()
        dest.mkdir(exist_ok=True,parents=True)
        with f.exclusive(dest):
            if not (dest/'done.json').exists():build(args.name)
    print('States',sum(1 for _ in load(args.name)))
    info=f.read(dest/'done.json')
    for split,counts in info['stats'].items():
        for j,c in enumerate(counts):print(split,j,c)
    print('Targets',info['sha'],'frames',info['frames_sha'])
