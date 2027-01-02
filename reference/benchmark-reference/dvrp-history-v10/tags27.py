"""Ensure identical initial edits in the paired timing ablations."""
from common27 import *
from collections import Counter


def audit(name,methods):
    home=storage('runs',name)
    plan=f.read(home/'plan.json')
    sig=f.sha(home/'plan.json')
    req(plan['kind']=='fixed' and set(methods)<=plan['arms'].keys(),'incorrect arms')
    events={}
    for j,(i,keys,order)in enumerate(plan['schedule']):
        for m in methods:
            root=home/f'p{i}'/f'b{j}'/m
            rec=f.read(root/'receipt.json')
            req(rec['key']==[i,keys,m] and rec['code']==0 and sig==rec['hash'],'receipt')
            p=root/rec['folder']/'edits25.csv'
            req(p.resolve()==p and p.parent.parent==root and rec['raw'][p.name]==f.sha(p),'log changed')
            for k,r in zip(keys,f.rows(p),strict=True):
                req(int(r['stage'])==plan['states'][k]['stage'],'stage')
                events.setdefault((i,k),{})[m]=r
    req(len(events)==len(plan['states'])*plan['passes'],'incomplete list')
    for g in events.values():
        for key in ('starter_tag','seed_base','seed_extra','parents'):
            req(len({v[key]for v in g.values()})==1,'initial order or budget mismatch')
    print(name,len(events),'paired starts,',*methods)
    stats=Counter()
    for (i,k),g in events.items():
        changed=len({z['quote_tag']for z in g.values()})>1
        if name=='swap16':
            tried=int(g['early']['tried'])
            req(not int(g['joint']['tried']) and not int(g['joint']['checked']),'unexpected shortcut')
            if tried:print('early check only',i,k,'pricing changed',changed)
            if changed and not tried:print('other pricing difference',i,k)
            stats['early_full_check']+=tried
        stats['different_offers']+=int(changed)
    print(dict(stats))



def paired_lp():
    """Post-hoc LP value of actual submissions with the same base plan."""
    setup()
    import marginal27 as t
    h=storage('runs','crossed')
    spec=f.read(h/'plan.json')
    cols=['base','R','manual','point','fixed','edit','joint']
    print('sum of restricted LPs',*cols,'manual+point','fixed+edit','manual+joint')
    sums=[0.]*(len(cols)+3)
    for key,meta in spec['states'].items():
        p,_=pr.snapshot(key,meta)
        plan,x,starts,cust,depot=t.projected(p)
        if not plan:continue
        solve=t.master(starts,cust,t.checker(starts,cust,depot))
        picked={}
        for m in cols[1:]:
            folder=t.load(h,key,m)
            row,=f.rows(folder/'edits25.csv')
            seeds=t.starters(folder)
            a=set(seeds[:int(row['seed_base'])])
            req(a==picked.setdefault('base',a),'common fallback')
            picked[m]=set(seeds)|{t.pair(r)for r in f.rows(folder/'offered25.csv')}
            req(picked[m]>=a,'missing fallback')
        z=[solve(picked[m])for m in cols]+[solve(picked[a]|picked[b])for a,b in
                                          [('manual','point'),('fixed','edit'),('manual','joint')]]
        sums=[x+y for x,y in zip(sums,z,strict=True)]
        print(key,*[round(x,4)for x in z])
    print('sum',*[round(x,5)for x in sums])

def ceiling():
    """Ex-post menu diagnostic. Not an actual deployable meta-policy."""
    import report27 as rp
    a,arms=rp.read(['swap16'])
    key=('point','fixed','edit','joint')
    req(all(m in arms for m in key),'missing crossed arms')
    by=[rp.aggregate([g],arms)for g in a.values()]
    req(all(v['proofs']==2 for z in by for v in z.values()),'incomplete stages')
    def pick(methods):
        return sum(min(z[m]['score']for m in methods)for z in by)
    ref=pick(['A']); rule=pick(['manual'])
    print('A, rule, time to attribute half, relative to rule',
          ref,rule,2*rule-ref,(ref-rule)/rule)
    for subset in [key,('manual',*key),tuple(arms)]:
        v=pick(subset)
        print('fastest in hindsight per stage',*subset,round(v,6),'saved',round(1-v/ref,6),
              'net_share',round((rule-v)/(ref-v),6)if ref>v else None)


if __name__=='__main__':
    audit('pricing16',['static','lock','react'])
    audit('swap16',['early','joint'])
    paired_lp()
    ceiling()
