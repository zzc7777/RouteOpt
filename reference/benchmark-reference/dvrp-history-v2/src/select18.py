"""Bounded pilots. Selection uses only prior cold costs/visits, not treatment effects."""
from pilot18 import *
def choose():
    def collect(name,kind):
        res=[r for r in rows(old/name/'score.csv') if r['arm']=='A' and r['kind']==kind]
        assert all(r['parent'] in valid.groups['train' if kind=='native' else 'val'] for r in res)
        return res
    train=collect('labels17','native')
    dev=collect('real17','run4')
    # Training work probes use the latest available moderate-cost stage per parent.
    # Exclude long and censored observations before viewing any new arm.
    by=lambda g,p:[q for q in g if q['parent']==p]
    t=lambda r:float(r['seconds'])
    name=lambda z:z['block']
    def top(g):return max(g,key=lambda x:(t(x),x['block']))
    def ids(g):return [r['block'] for r in g]
    tn=[x for x in train if x['status']=='Optimal' and 0.02<=t(x)<=0.9]
    tasks=[top(by(tn,p)) for p in sorted({x['parent'] for x in tn})]
    # Mini: 1 single-node and 1 multi-node if available per parent, else 2 single nodes.
    # Main pilot: add 2 random snapshots in [0.05,1] per parent and up to one
    # challenging point per parent in (1,3]. No full-day or first-hand test claims.
    mini=[];rest=[];hard=[];rng=random.Random(181205)
    for p in sorted({x['parent'] for x in dev}):
        manageable=[x for x in by(dev,p) if x['status']=='Optimal' and t(x)<=1.0]
        for tree in [True,False]:
            eligible=[x for x in manageable if (int(x['nodes'])>1)==tree]
            v=top(eligible or manageable);mini.append(v);manageable.remove(v)
        eligible=[x for x in manageable if t(x)>=.05]
        rest.extend(rng.sample(eligible if len(eligible)>=2 else manageable,2))
        eligible=[x for x in by(dev,p) if 1.<t(x)<=3 and x['status']=='Optimal']
        if eligible:hard.append(top(eligible))
    # Locked independent selection WITHIN DEVELOPMENT only: 2 event-time anchors per parent,
    # chosen without timing information (keep all statuses even if slow).
    excluded=set(ids(mini+rest+hard));anchors=[]
    for p in sorted({x['parent'] for x in dev}):
        allp=by(dev,p)
        for ratio in (.38,.78):
            v=min((x for x in allp if name(x) not in excluded),key=lambda x:(abs(int(x['stage'])-ratio*len(allp)),x['block']))
            anchors.append(v);excluded.add(name(v))
    panels={'probe':tasks,'mini':mini,'more':rest,'hard':hard,'anchors':anchors,'train':train}
    for k,rr in panels.items():
        p=home/(k+'18.json')
        if p.exists():assert read(p)==ids(rr)
        else:dump(p,ids(rr))
        print(k,len(rr),len(set(x['parent'] for x in rr)),round(sum(map(t,rr)),3),'prior cold seconds',ids(rr) if k!='train' else '')
if __name__=='__main__':choose()
