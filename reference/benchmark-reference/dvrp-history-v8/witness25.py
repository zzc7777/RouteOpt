"""How much can a cheap previous-plan insertion improve the *entry* bound?
Validation only. Rebuild the stage independently. This never measures a saving.
"""
import math
from collections import Counter
from build25 import f,pr,OUT
from test25 import projected

def insertion(path):
    plan,x,starts,cust,depot=projected(path)
    pr.req(sorted(k for k,_ in plan if k)==sorted(set(starts)-{0}),'vehicle coverage')
    def cost(k,q):return f.visit(starts[k],q,cust,depot)[0]
    values=[cost(k,q) for k,q in plan]
    base=sum(values)
    single=base+cost(0,(x,))
    best=single
    for (k,q),old in zip(plan,values,strict=True):
        for j in range(len(q)+1):
            try:v=cost(k,q[:j]+(x,)+q[j:])
            except ValueError as e:
                if 'Route infeasible' not in str(e):raise
                continue
            best=min(best,base+v-old)
    return single,best

def observations(origin,trial,names):
    for k,case in names.items():
        home=origin/trial/k
        r=f.read(home/'receipt.json')
        folder=home/r['folder']
        pr.req(all(f.sha(folder/q)==sha for q,sha in r['raw'].items()),'changed raw record')
        day,states,_=f.recorded(case,folder)
        rows=f.rows(folder/'stages.csv')
        entry={}
        for line in (folder/'log.txt').read_text('utf8',errors='replace').splitlines():
            if not line.startswith('BP_PROGRESS '):continue
            a=dict(v.split('=',1)for v in line.split()if '=' in v)
            if int(a['node'])!=0:entry.setdefault(int(a['stage']),a['entry_ub'])
        for state,body,fresh in states:
            i=state[0]
            path=(origin/'states'/f'{k}_{i:03d}.dat'if trial=='record'else
                  OUT/'inputs'/f's_{origin.name}_{k}_{i}.dat')
            pr.req(fresh==1 and path.read_bytes()==body,'not a recorded positive-time event')
            s,b=insertion(path)
            z=rows[i]
            pr.req(int(z['stage'])==i and not int(z['addH']),'not a cold observation')
            if z['status']=='Optimal':pr.req(float(z['ub'])<b+1.e-5,'below proved value')
            if i in entry:yield dict(parent=k,j=i,ub=float(z['ub']),opt=z['status']=='Optimal',
                 initial=float(entry[i]) if entry[i]!='NA' else None,single=s,best=b,nodes=int(z['nodes']))

def report(cohort):
    if cohort=='nds-valid':
        base=OUT/'nds/valid/cold_recheck'
        names={c['case']:c for c in f.read(base/'lock.json')['cases']}
        trial='record'
    else:
        base=OUT/'cohorts'/pr.checked(cohort)
        names=f.read(base/'capture.json')['cases']
        pr.req(all(pr.SPLIT[k]=='val'for k in names),'development only')
        trial='source'
    allrows=list(observations(base,trial,names))
    rows=[r for r in allrows if r['opt']]
    print(cohort,'branched',len(allrows),'proofs',len(rows),'insertion optimal',
          sum(abs(r['ub']-r['best'])<=1.e-5 for r in rows))
    for prefix,sub,methods in [('all proved',rows,['single','best']),
          ('finite first child upper',[r for r in rows if r['initial'] is not None],['initial','single','best'])]:
        if not sub:continue
        def total(k):return math.fsum(r[k]for r in sub)
        print(prefix,len(sub),'aggregate excess cost percent',
              {k:round(100*(total(k)/total('ub')-1),4)for k in methods})
        if 'initial' in methods:
            print('insertion vs original',Counter('better'if v<-1.e-5 else 'worse'if v>1.e-5 else 'same'
                  for v in [r['best']-r['initial']for r in sub]))

if __name__=='__main__':
    import argparse
    c=argparse.ArgumentParser(description=__doc__)
    c.add_argument('cohorts',nargs='+',help='named Solomon validation cohorts or nds-valid')
    for name in c.parse_args().cohorts:report(name)
