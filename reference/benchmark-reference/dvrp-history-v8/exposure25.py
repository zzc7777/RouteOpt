"""Training diagnostic for the effect of a new time window on old ordered routes.

Use with a complete verified training-pair run, never a test panel.
The threshold separates groups for a mechanism check, not a learned policy.
"""
import math
from collections import defaultdict

import trainpair25 as pairs
from build25 import OUT, f, pr
from train25 import prior

req=pr.req


def exposure(current,event,starts,clients,depot):
    """Report the longest inherited suffix after the last on-time predecessor.

    Travel to the event uses the actual current start and the original order.
    Arrival before the new customer's deadline alone does not imply feasibility.
    """
    count=len(clients)-1
    longest=affected=0
    for v,seq in current:
        visits=f.visit(starts[v],seq,clients,depot)[1][:-1]
        req(len(visits)==len(seq),'incorrect number of stops')
        last=0
        for pos,(i,_,leave,_) in enumerate(visits,1):
            if leave+f.distance(clients[i],clients[event])<=clients[event][4]+1.e-6:
                last=pos
        longest=max(longest,len(seq))
        affected=max(affected,len(seq)-last)
    req(0<=affected<=longest<=count,'impossible projection')
    return affected/max(1,count),longest/max(1,count)


def load(name):
    home=OUT/'training_pairs'/pr.checked(name)
    req(home.resolve()==home,'unrecognized results path')
    plan=f.read(home/'plan.json')
    cases,inputs=pairs.population()
    req(plan['states']==cases and plan['passes']==1 and plan['kind']=='training_pairs'
        and plan['examples']==pairs.EXAMPLES and not plan['independent_test'],'unexpected training run')
    pairs.run.archive(plan['hashes'],True)
    rows=defaultdict(dict)
    for row in f.rows(home/'trials.csv'):
        k,m=row['block'],row['arm']
        item=cases[k]
        req(row['input_sha']==item['sha'] and row['split']==item['split']
            and row['parent']==item['parent'] and m not in rows[k],'unexpected pair')
        score=min(45.,float(row['bp'])+float(row['copy'])) if row['status']=='Optimal' else 45.
        req(abs(score-float(row['score']))<1.e-7,'different objective time')
        rows[k][m]=row
    req(rows.keys()==cases.keys() and all(d.keys()==plan['arms'].keys() for d in rows.values()),'incomplete pairs')
    totals=f.read(home/'summary.json')
    for m in plan['arms']:
        req(abs(math.fsum(float(z[m]['score']) for z in rows.values())-totals[m]['score'])<1.e-6,
            'changed score')
    h={k:exposure(*prior.projected(inputs[k][0])) for k in cases}
    return plan,rows,h


def show(name):
    plan,rows,h=load(name)
    for split in ('fit','inner'):
        keys=[k for k,d in plan['states'].items() if d['split']==split]
        for tag,subset in [('at_least_half',[k for k in keys if h[k][0]>=.5]),
                           ('below_half',[k for k in keys if h[k][0]<.5]),
                           ('dominant_but_low',[k for k in keys if h[k][0]<.5<=h[k][1]])]:
            print(split,tag,len(subset),'states',len({rows[k]['A']['parent'] for k in subset}),'parents')
            print('arm | score seconds | first exact starts | LP | exact | nodes | wins | lost proofs')
            for m in plan['arms']:
                def total(field):return math.fsum(float(rows[k][m][field]) for k in subset)
                wins=sum(float(rows[k][m]['score'])<float(rows[k]['A']['score']) for k in subset)
                losses=sum(rows[k][m]['status']!='Optimal' and rows[k]['A']['status']=='Optimal' for k in subset)
                print(m,*(round(total(field),4) for field in ['score','first_exact','lp','exact_s']),
                      int(total('nodes')),wins,losses)


if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run')
    show(parser.parse_args().run)
