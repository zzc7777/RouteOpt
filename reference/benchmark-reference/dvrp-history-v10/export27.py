"""Export one visit node per projected prior route and retained customer.
This invokes the isolated feature writer only, never a solve or a label.
"""
from common27 import *
from build27 import guard
from credit26 import training,prior
import numpy as np
import argparse
import uuid
from collections import Counter


def source():
    return hashes(('build27.py','common27.py','rewrite27.hpp','actions27.inc','export27.py'))


def view(meta,binfile):
    z=np.fromfile(binfile,dtype='<f4')
    req(z.size%F==0 and np.isfinite(z).all(),'network input')
    z=z.reshape(-1,F)
    records=[]
    with meta.open('rt',encoding='ascii')as fp:
        for line in fp:
            i,parent,start,*q=map(int,line.split())
            req(q and len(set(q))==len(q) and parent>=0,'old visit identity')
            records.append((i,parent,start,tuple(q)))
    req(sum(len(q)for i,j,k,q in records)==len(z),'different number of visits')
    return records,z


def load(name):
    p=storage('graph',name)
    meta=f.read(p/'done.json')
    dest=p/meta['where']
    req(meta['source']==source()and dest.resolve()==dest and dest.parent==p and
        f.sha(p/'cases.json')==meta['cases'] and meta['manifest']==prior.PIN and
        f.sha(dest/'features.bin')==meta['features'] and f.sha(dest/'edits.txt')==meta['orders'],
        'changed observation or encoder')
    cases=f.read(p/'cases.json')
    req(len(cases)==502 and len({k for a,k,*_ in cases})==502 and
        sum(a in INNER for a,k,*_ in cases)==183 and
        all(pr.SPLIT[a]=='train'and a==k.split('_')[0] for a,k,*_ in cases),'training fold')
    records,z=view(dest/'edits.txt',dest/'features.bin')
    req(len(records)==meta['parents'] and len(z)==meta['visits'],'layout')
    lo=off=0
    for i,c in enumerate(cases):
        hi=lo
        end=off
        while hi<len(records) and records[hi][0]==i:
            end+=len(records[hi][3]);hi+=1
        orders=records[lo:hi]
        req(orders and len(set(r[3]for r in orders))==len(orders) and
            all(c[3] not in r[3]for r in orders),'projected duplicate or future request')
        yield c,orders,z[off:end]
        lo=hi;off=end
    req(lo==len(records)and off==len(z),'extra observations')


def build(name):
    guard()
    p=storage('graph',name)
    p.mkdir(parents=True,exist_ok=True)
    if not (p/'done.json').exists():
        data=training()
        files=[]
        for a,k,signature,x,_ in data:
            path=prior.LAB/'inputs'/(pr.checked(k)+'.dat')
            raw=path.read_bytes()
            req(f.digest(raw)==signature and path.resolve()==path,'unexpected training state')
            files.append(raw.rstrip()+b'\n')
        pack=p/'states.dat'
        f.publish(pack,b''.join(files))
        f.publish(p/'cases.json',f.encoded(data))
        tmp=p/uuid.uuid4().hex[:8]
        first=source()
        pr.available()
        pr.child(EXE,pack,dict(HP_ARM10='A',HP_METHOD='record',HP_EDIT25='export',HP_DUMP27='1'),tmp)
        req(first==source(),'encoder changed mid-export')
        records,v=view(tmp/'edits.txt',tmp/'features.bin')
        info=dict(where=tmp.name,source=source(),binary=f.sha(EXE),cases=f.sha(p/'cases.json'),
                  manifest=prior.PIN,features=f.sha(tmp/'features.bin'),orders=f.sha(tmp/'edits.txt'),
                  parents=len(records),visits=len(v))
        f.publish(p/'done.json',f.encoded(info))
    totals={False:Counter(),True:Counter()}
    for c,orders,z in load(name):
        totals[c[0]in INNER].update(states=1,parents=len(orders),visits=len(z),longest=max(len(q)for _,_,_,q in orders))
    for j,w in totals.items():
        print('inner' if j else 'fit',w['states'],'events',w['parents'],'orders',w['visits'],'stop occurrences')
    print('metadata',f.sha(p/'done.json'))


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    a=cli.parse_args()
    setup()
    with f.exclusive(OUT):build(a.name)
