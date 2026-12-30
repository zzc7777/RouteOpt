"""Reconstruct the reverse-order comparison without replacing the original 8-day panel."""
from pathlib import Path
import sys,io,csv,json
from summarize20 import check,rows,compute,save
def combine(base,reverse):
    s=rows(base/'days.csv')
    r=rows(reverse/'days.csv')
    # Pre-exposed days which previously got through the 45 s/stage protocol.
    chosen={'c107','c207','r109','rc107','rc207'}
    check(set(q['parent'] for q in r)==chosen,'reverse sample')
    combined=[]
    for p in sorted(chosen):
        left=[z for z in s if z['parent']==p]
        right=[z for z in r if z['parent']==p]
        check([m['arm'] for m in left]==[m['arm'] for m in right][::-1],'order mismatch')
        for a,b in zip(left,reversed(right)):
            check(all(a[k]==b[k] for k in ('arm','initial_n','positive_planned','parent','repeat')),'protocol')
            combined.extend([a,dict(b,repeat=2)])
    return combined
def pair_report(evidence,write=False):
    items=combine(evidence/'dev04',evidence/'reverse04')
    res=compute(items)
    common=res['common']
    for p in [1,2]:
        z=compute([dict(r,repeat=1) for r in items if r['parent'] in common and int(r['repeat'])==p])
        res['pass_'+str(p)]=z
    keys=[k for k in common if k!='rc207']
    if keys:res['excluding_rc207']=compute([z for z in items if z['parent'] in keys])
    path=evidence/'paired04.json'
    if write:
        save(path,(json.dumps(res,ensure_ascii=False,indent=2,allow_nan=False)+'\n').encode())
    else:
        check(res==json.loads(path.read_bytes()),'paired summary mismatch')
    print('Two passes, common days',len(common),'/',5)
    for m,g in res['groups'].items():
        print(m,'mean sum, dynamic & wall',g.get('common_dyn_s'),g.get('common_outer_s'),
              'vs A %',g.get('vs_A_pct_dyn_s'),g.get('vs_A_pct_outer_s'))
    print('matched',res['matched'])
    return res
if __name__=='__main__':pair_report(Path(sys.argv[1]))