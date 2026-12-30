"""Training only. Match the unperturbed first root LP closure, not the online first dual."""
import numpy as np
from pilot18 import *
def parse(text,sign=1):
    return {int(i)*sign:float(x) for i,x in (y.split('=') for y in text.split('|') if y)}
def run(data,sub='tight'):
    q=read(old/'train.json')['cases'];root=lab/'runs'/data
    rr=rows(root/'score.csv');assert all(r['split']=='train' and r['parent'] in valid.groups['train'] for r in rr)
    out=[];supports=near=finite=0;low=0.
    for r in rr:
        k=r['block'];src=old/'labels17'/k/'A'
        ok=read(src/'ok.json')
        assert q[k]['group']=='train' and q[k]['parent']==r['parent'] and ok['input']==q[k]['input']
        for f in ['target17.txt','prices.csv','passes.csv']:assert digest(src/f)==ok['files'][f]
        close=int((src/'target17.txt').read_text().split()[0])
        prices=[p for p in rows(src/'prices.csv') if p['late']=='1']
        eligible=[(s,p) for s,p in zip(rows(src/'passes.csv'),prices) if int(s['iter'])<=close and p['valid']=='1' and p['soft']=='0']
        s,p=eligible[-1]
        assert int(s['iter'])==close and s['level']=='2' and s['add']=='0'
        dual={**parse(p['y']),**parse(p['u'],-1)}
        # The first uncut closure prices every valid elementary route at nonnegative RC.
        # Soft targets weight routes within a few travel units of supporting the final LP.
        scores=[];f=root/r['file'];b=f.with_name(sub+'.txt')
        with f.open('rb') as inp:
            for line in inp:
                parts=line.split();d=int(parts[0]);seq=tuple(map(int,parts[1:d+1]))
                cost=round(float(parts[d+1+15]),1)
                rc=cost-sum(dual[j] for j in seq)
                low=min(low,rc)
                if rc< -0.0001:raise ValueError((k,cost,seq,rc))
                supports+=rc<1e-5;near+=rc<4;finite+=1
                scores.append(-2*math.log1p(max(rc,0.)/2.0))
        assert len(scores)==int(r['nrows'])
        np.savetxt(b,scores,fmt='%.9g')
        out.append(dict(block=k,parent=r['parent'],file=r['file'],split='train',benefits=b.relative_to(root).as_posix(),weight=1))
    table(root/(sub+'.csv'),out)
    print(len(rr),'training blocks',finite,'actions',supports,'tight',near,'< 4','min rc',low)
if __name__=='__main__':run(*sys.argv[1:])
