"""Shared C++ feature exporter. No solver, no external evaluation files."""
from credit26 import (HERE,OUT,f,pr,np,req,old_duals,locate,os,load,data_dir,
                      current,baseline,checker,rowids,as_prices)
from family26 import payload
import argparse
import subprocess
import shutil

BUILD=OUT/'encoder'
EXE=BUILD/('Release/market_data26.exe'if os.name=='nt'else'market_data26')
F,E=24,6

def source():
    return {p:f.sha(HERE/p)for p in ('market26.hpp','value/export26.cpp','value/CMakeLists.txt',
                                          'order_dp26.hpp','exporter26.py')}

def build():
    req(BUILD.resolve()==BUILD and EXE.resolve()==EXE,'export directory')
    if not BUILD.exists():
        BUILD.mkdir(parents=True)
        (BUILD/'owner26').write_bytes(b'market26')
    req((BUILD/'owner26').read_bytes()==b'market26','foreign build')
    cmake=shutil.which('cmake')
    subprocess.run([cmake,'-S',str(HERE/'value'),'-B',str(BUILD),'-DCMAKE_BUILD_TYPE=Release'],check=True)
    subprocess.run([cmake,'--build',str(BUILD),'--config','Release','-j','1'],check=True)
    selfcheck()
    (BUILD/'verified.json').write_bytes(f.encoded(dict(source=source(),binary=f.sha(EXE))))

def verify():
    req(EXE.resolve()==EXE and
        f.read(BUILD/'verified.json')==dict(source=source(),binary=f.sha(EXE)),'rebuild feature exporter')

def frame(parts,last):
    plan,x,origins,nodes,depot,raw=parts[:6]
    cust={j:nodes[j]for j in sorted(nodes)}
    starts={k:origins[k]for k in sorted(origins)}
    ids={v:j for j,v in enumerate(cust,1)}
    keys={k:j for j,k in enumerate(starts)}
    # Training-only prices are never written to this process.
    reference=0,{j:last[j]if j!=x else 0. for j in cust},{k:0. for k in starts if k}
    packet=payload(x,starts,cust,depot,list(raw),[reference])
    lines=[' '.join(str(f.distance(v,depot))for v in starts.values()),str(len(plan))]
    for k,q in plan:
        lines.append(' '.join(map(str,[keys[k],len(q),*[ids[i] for i in q]])))
    return packet+('\n'.join(lines)+'\n').encode('ascii')

def unpack(data,metas):
    off=0
    def take(dtype,k):
        nonlocal off
        v=np.frombuffer(data,dtype,count=k,offset=off)
        off+=v.nbytes
        return v
    out=[]
    for ref,choices in metas:
        n=len(ref)
        unit,count=take('<f8',2)
        b=take('<f8',n);ids=take('<i4',int(count))
        x=take('<f4',n*F).reshape(n,F)
        e=take('<f4',n*n*E).reshape(n,n,E)
        mask=take('u1',n*n).reshape(n,n)
        req(unit>=1. and np.max(abs(b-ref))<1.e-6 and ids.tolist()==choices,
            'different baseline or maximal set')
        req(np.isfinite(x).all()and np.isfinite(e).all()and np.all(np.diag(mask)==1)and
            np.array_equal(mask,mask.T),'invalid history graph')
        out.append((float(unit),x,e,mask))
    req(off==len(data),'feature stream length')
    return out

def encode(bodies,metas):
    raw=subprocess.run([str(EXE)],input=b''.join(bodies),stdout=subprocess.PIPE,check=True)
    return unpack(raw.stdout,metas)

def selfcheck():
    # Non-contiguous and deliberately unsorted keys. The new request is
    # visible, but cannot appear in either old input route or the old pool.
    origins={0:(0.,0.,0.,10.),8:(3.,0.,0.,2.),5:(6.,0.,0.,3.)}
    depot=(0.,0.,60.)
    cust={i:(float(i),0.,1.,0.,40.,1.)for i in [3,2,4]}
    parts=([(0,(2,3)),(5,()),(8,())],4,origins,cust,depot,{(2,):False,(2,3):True,(3,2):False})
    b,_=baseline(parts,checker(origins,cust,depot),{2:1.,3:1.})
    ref=np.array([b[i]for i in rowids(origins,cust)])
    data=frame(parts,{2:1.,3:1.})
    result=encode([data,data],[(ref,[1,2])]*2)
    for u,x,e,mask in result:
        req(u==6. and x.shape==(5,F) and np.max(np.abs(x[:,0]*u-ref))<1.e-6 and
            x[2,2]==1. and x[:,2].sum()==1. and x[:,3].sum()==2. and
            mask[2].sum()==5 and mask[3,4]==0 and e[0,1,1]==1.,'feature test')
    print('C++ encoder checked against Python balances, maximal orders and event mask.')

def home(name):
    req(name.isalnum()and name.isascii(),'unsafe study key')
    root=OUT/'graphs'/name
    req(root.resolve()==root,'redirected study')
    return root

def build_data(name):
    verify();raw,labels=load(name)
    path=home(name)
    tag=dict(binary=f.sha(EXE),source=source(),targets=f.sha(data_dir(name)/'done.json'))
    if (path/'done.json').exists():
        read(name);print('Verified existing encoder cache.');return
    if path.exists():req(f.read(path/'plan.json')==tag,'mismatched graph cache')
    else:
        path.mkdir(parents=True)
        (path/'plan.json').write_bytes(f.encoded(tag))
    nmax=max(len(y['keys'])for y in labels);N=len(labels)
    feats=np.zeros((N,nmax,F),np.float32)
    edges=np.zeros((N,nmax,nmax,E),np.float32)
    masks=np.zeros((N,nmax,nmax),np.uint8)
    units=np.zeros(N)
    sizes=np.zeros(N,np.int32)
    for t in range(0,N,24):
        metas=[];packets=[]
        for i,s in enumerate(raw[t:t+24],t):
            p,_=locate(s)
            parts=current(p)
            req(labels[i]['keys']==rowids(parts[2],parts[3]),'row ordering')
            packets.append(frame(parts,old_duals(p)))
            keep=set(parts[-2])
            metas.append((np.asarray(labels[i]['reference']),[h for h,q in enumerate(parts[5])if q in keep]))
        for i,(unit,x,e,v) in enumerate(encode(packets,metas),t):
            n=len(x)
            units[i]=unit;sizes[i]=n;feats[i,:n]=x
            edges[i,:n,:n]=e;masks[i,:n,:n]=v
    req(tag['source']==source(),'feature code changed')
    dest=path/'features.npz'
    with dest.open('xb')as out:np.savez(out,sizes=sizes,unit=units,x=feats,e=edges,mask=masks)
    with (path/'done.json').open('xb')as out:
        out.write(f.encoded(dict(inputs=f.sha(path/'plan.json'),digest=f.sha(dest))))
    print('rows',int(sizes.sum()),'states',N,'maximum',nmax,'sha256',f.sha(dest))

def read(name):
    verify();path=home(name)
    cfg=f.read(path/'plan.json');done=f.read(path/'done.json')
    dest=path/'features.npz'
    req(cfg==dict(binary=f.sha(EXE),source=source(),targets=f.sha(data_dir(name)/'done.json'))and
        done==dict(inputs=f.sha(path/'plan.json'),digest=f.sha(dest)),'unrecognized graph export')
    raw,y=load(name)
    with np.load(dest,allow_pickle=False)as bundles:
        data={k:bundles[k]for k in bundles}
    req(len(data['x'])==len(y) and data['sizes'].tolist()==[len(r['keys'])for r in y],
        'feature dimensions')
    return raw,y,data

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('build','graph','test'))
    parser.add_argument('name',nargs='?',default='start')
    a=parser.parse_args()
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.IDLE_PRIORITY_CLASS)
    if a.action=='build':build()
    if a.action=='test':verify();selfcheck()
    if a.action=='graph':build_data(a.name)
