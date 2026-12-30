"""Offline only. Learn which feasible columns would have cut off later dual iterates."""
from label18 import *
import collections
def units(z):
    s=z.sum()
    return z/s if s>0 else z
def trace(data,tag='trace'):
    q=read(old/'train.json')['cases'];root=lab/'runs'/data
    rr=rows(root/'tight.csv')
    out=[];tot=collections.Counter()
    assert all(r['split']=='train' and r['parent'] in valid.groups['train'] for r in rr)
    for r in rr:
        k=r['block'];src=old/'labels17'/k/'A'
        ok=read(src/'ok.json')
        assert q[k]['group']=='train' and q[k]['parent']==r['parent'] and ok['input']==q[k]['input']
        for f in ['target17.txt','prices.csv','passes.csv']:assert digest(src/f)==ok['files'][f]
        close=int((src/'target17.txt').read_text().split()[0])
        prices=[p for p in rows(src/'prices.csv') if p['late']=='1']
        calls=rows(src/'passes.csv')
        assert len(prices)==len(calls)
        eligible=[(s,p) for s,p in zip(calls,prices) if int(s['iter'])<=close and p['valid']=='1' and p['soft']=='0']
        assert int(eligible[-1][0]['iter'])==close
        f=root/r['file'];b=f.with_name(tag+'.txt')
        ids=[];sz=[];cost=[]
        with f.open('rb') as inp:
            for line in inp:
                z=line.split();n=int(z[0]);sz.append(n)
                ids.extend(map(int,z[1:n+1]));cost.append(round(float(z[1+n+15]),1))
        n=len(sz)
        if not n:
            b.write_bytes(b'');out.append(dict(r,benefits=b.relative_to(root).as_posix()));continue
        inds=np.array(ids);start=np.cumsum([0]+sz)[:-1]
        closure=np.loadtxt(root/r['benefits'],ndmin=1);assert closure.size==n
        current=units(np.exp(closure))
        signal=np.zeros(n);xhits=np.zeros(n,bool)
        for s,p in eligible:
            assert s['relax']=='0' and (p['exact']=='1')==(s['level']=='2')
            dual={**parse(p['y']),**parse(p['u'],-1)}
            assert set(ids)<=dual.keys()
            ys=np.zeros(2*max(map(abs,dual))+1)
            for i,v in dual.items():ys[i]=v
            gain=np.add.reduceat(ys[inds],start)-cost
            if int(s['iter'])==close:
                assert gain.max()<1e-4
                assert np.max(np.abs(closure+2*np.log1p(np.maximum(0.,-gain)/2)))<1e-6
                break
            if int(s['add'])==0:continue
            viol=np.where(gain>1e-5,gain,0.)
            if viol.sum()==0.:continue
            # Expensive rounds with many additions matter, with diminishing weight.
            signal+=math.sqrt(int(s['add']))*units(viol)
            if p['exact']=='1':xhits|=viol>0.
        if np.any(signal):
            tot['with_signal']+=1
            target=.8*units(signal)+.2*current
        else:target=current
        tot['eligible']+=1;tot['actions']+=n;tot['exclude']+=int((signal>0).sum());tot['exact']+=int(xhits.sum())
        tot['states_hit_exact']+=int(np.any(xhits))
        np.savetxt(b,np.log(np.maximum(1e-15,target)),fmt='%.9g')
        out.append(dict(r,benefits=b.relative_to(root).as_posix()))
    table(root/(tag+'.csv'),out);dump(root/(tag+'.json'),dict(tot))
    print(dict(tot),flush=True)
if __name__=='__main__':trace(*sys.argv[1:])

