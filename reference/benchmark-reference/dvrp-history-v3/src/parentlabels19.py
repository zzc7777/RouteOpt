"""Training only. A family is the same ordered surviving customer subsequence,
independent of eligible current start and of one newly disclosed insertion.
"""
from run19 import *
from collections import defaultdict
from math import exp,log
def map_targets(record):
    src=Path(record)
    old=p.rows(src/'trace.csv')
    d=p.lab/'runs/ancestor'
    ds=p.states()
    before={r['block']:r for r in old}
    after=p.rows(d/'score.csv')
    keys=set(panels()['train'])
    assert set(before)==keys=={q['block'] for q in after}
    assert len(keys)==len(old)==len(after)==265
    rows=[];total=usable=original=0;masses=[]
    for new in after:
        k=new['block'];v=ds[k];o=before[k]
        assert v['group']==o['split']==new['split']=='train'
        assert v['parent']==o['parent']==new['parent'] and v['parent'] in p.valid.groups['train']
        inp,st=p.snapshot(k,v)
        fresh,=st.fresh
        gain=defaultdict(float)
        with (src/o['file']).open('rb') as f,(src/o['benefits']).open('rb') as g:
            for data,target in zip(f,g,strict=True):
                r=data.split()
                n=int(r[0]);q=tuple(j for j in map(int,r[1:1+n]) if j>0 and j!=fresh)
                assert q and set(q).issubset(st.cust)
                gain[q]+=exp(float(target));original+=1
        y=[];seen=set()
        path=d/new['file']
        with path.open('rb') as f:
            for s in f:
                a=s.split();n=int(a[0]);q=tuple(j for j in map(int,a[1:1+n]) if j>0)
                assert fresh not in q and q not in seen and q in gain and len(a)==n+42
                seen.add(q)
                y.append(gain[q])
        if y:
            masses.append(sum(y)/sum(gain.values()))
            usable+=len(set(y))>1
        total+=len(y)
        label=path.with_name('family.txt')
        label.write_bytes(''.join(f'{log(max(1.e-25,u)):.12g}\n' for u in y).encode())
        rows.append(dict(block=k,parent=v['parent'],file=new['file'],split='train',benefits=label.relative_to(d).as_posix(),weight=1))
    p.table(d/'families.csv',rows)
    stats=dict(groups=len(rows),usable=usable,full=original,families=total,mean_mass=statistics.mean(masses),inputs=p.digest(src/'trace.csv'),teachers=p.digest(d/'families.csv'))
    p.dump(d/'families.json',stats);print(stats)
if __name__=='__main__':
    if sys.argv[1:] == ['export']:
        psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
        launch('ancestor',panels()['train'],['E'],1)
    else:map_targets(sys.argv[1])
