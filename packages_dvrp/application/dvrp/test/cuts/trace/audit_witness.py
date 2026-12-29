"""Portable elementary witness for a frozen family of customer sets.
Generation uses the captured pool. Verification needs just this JSON and the instance.
"""
import argparse
from fractions import Fraction as F
from itertools import combinations
import json
from math import comb
from pathlib import Path
import numpy as np

from audit_library import plans, base_violations
from audit_snapshot import Point, Row, route_check, ids, read_tags, digest, load_run, require
from audit_triples import triple_rows


def visit_shape(trace, customers):
    return [(tuple(customers[i-1] for i in ids(r['c'])),int(r['d']))
            for r in trace['VISIT'] if len(ids(r['c']))>=3]


def enlarged(point,large):
    """All two-customer choices + each inspected larger (C,d), no assignment filtering."""
    for d in (1,2,3):
        yield from ((c,d) for c in combinations(point.customers,2))
    yield from large


def check_family(point,large):
    return base_violations(point,enlarged(point,large))


def generate(directory):
    from audit_pool import FixedPool, full, inspected_rows, primal
    from scipy.optimize import linprog
    pool,trace,active = load_run(directory)
    meta = json.loads((directory/'manifest.json').read_bytes())['runs'][0]
    log = read_tags(directory/meta['tag']/'solve.log')
    large = visit_shape(trace,pool.customers)
    rows = dict.fromkeys([r for r,_ in active]+inspected_rows(pool.support(),trace))
    lp = FixedPool(pool)
    I = np.flatnonzero([len(r.path)==len(set(r.path)) for r in pool.routes])
    A = lp.A[:,I]
    for attempt in range(12):
        G,b = lp.matrix(full(rows))
        G = G[:,I]
        sol = linprog(lp.c[I],G,b,A,np.ones(A.shape[0]),method='highs-ds')
        require(sol.success, sol.message)
        num,den = primal(A,G,b,sol.x)
        J = [I[j] for j in num if num[j]]
        weights = tuple(F(v,den) for v in num.values() if v)
        # The reference plan never enters the LP or the separation weights.
        x = [F(0)]*len(pool.routes)
        for j,w in zip(J,weights):
            x[j] = w
        p = Point(pool.customers,pool.starts,pool.routes,tuple(x),pool.y).support()
        pending = list(check_family(p,large))
        if not pending:
            break
        rows.update(dict.fromkeys(pending))
    else:
        raise ValueError('no verified witness within the local search limit')
    root, = trace['ROOT']
    return dict(schema=1,source=dict(root_sha256=meta['root'],instance_sha256=meta['instance'],
                                    stage=root['stage'],model=root['model']),
                stage=log['STAGE'][0],starts=log['START'],denominator=den,
                reference_tenths=int(pool.cost(pool.y)*10),
                reference=[[r.start,r.path] for r,y in zip(pool.routes,pool.y) if y],
                large=large,active=[r.as_dict() for r,_ in active],
                columns=[[int(j),int(w*den),r.start,r.path] for j,w,r in zip(J,weights,(pool.routes[j] for j in J))])


def verify(data,instance):
    require(data['schema']==1 and data['source']['instance_sha256']==digest(instance),'certificate input mismatch')
    stage = data['stage']
    require(stage['id']==data['source']['stage'] and stage['instance'].strip('"')==instance.stem,
            'stage identity mismatch')
    starts = {int(s['key']):s for s in data['starts']}
    require(len(starts)==int(stage['external_starts'])+1 and 0 in starts and len(starts)==len(data['starts']),
            'ambiguous start keys')
    route = route_check(instance,stage,starts)
    routes,weights,y = [],[],[]
    d = data['denominator']
    require(type(d) is int and d>0,'invalid denominator')
    for _,num,k,path in data['columns']:
        require(type(num) is int and num>0 and len(set(path))==len(path),'non-elementary or nonpositive column')
        routes.append(route(k,tuple(path)))
        weights.append(F(num,d))
        y.append(0)
    for k,path in data['reference']:
        routes.append(route(k,tuple(path)))
        weights.append(F(0))
        y.append(1)
    p = Point(ids(stage['customers']),tuple(sorted(set(starts)-{0})),tuple(routes),tuple(weights),tuple(y))
    p.verify()
    require(p.cost(p.y)*10==data['reference_tenths'] and p.cost(p.x)<=p.cost(p.y)-F(1,10),'cost threshold failed')
    large = [(tuple(c),k) for c,k in data['large']]
    require(len(set(large))==len(large) and all((len(c),k) in ((3,1),(3,2),(4,1))
            and len(set(c))==len(c) and set(c).issubset(p.customers) for c,k in large),'invalid base domain')
    active = [Row(tuple(r['C']),tuple(r['D']),r['q'],tuple(r['weights'])) for r in data['active']]
    for row in active:
        require(set(row.c).issubset(p.customers) and set(row.d).issubset(p.starts)
                and (row.q,row.w) in plans(len(row.c),len(row.d)) and max(p.violations(row))<=0,
                'invalid or violated existing full row')
    require(not any(check_family(p,large)), 'violated row in frozen family')
    count = sum(comb(len(p.starts),k)*len(plans(len(c),k)) for c,k in enlarged(p,large))
    outside = sum(len(r.c)>2 and (r.c,len(r.d)) not in large for r in active)
    omitted,scale,_ = triple_rows(p)
    best = max(omitted,key=omitted.get) if omitted else None
    return dict(cost=str(p.cost(p.x)),value=float(p.cost(p.x)),support=len(data['columns']),
                reference=str(p.cost(p.y)),domain=count,extra_active=outside,
                omitted_31=len(omitted),separating=best.as_dict() if best else None,
                violation=str(F(omitted[best],scale)) if best else None)


def match_snapshot(data,directory):
    pool,trace,active = load_run(directory)
    row = json.loads((directory/'manifest.json').read_bytes())['runs'][0]
    require(row['root']==data['source']['root_sha256'],'wrong LP snapshot')
    require(data['large']==json.loads(json.dumps(visit_shape(trace,pool.customers))) and
            data['active']==json.loads(json.dumps([r.as_dict() for r,_ in active])), 'incomplete frozen family')
    log = read_tags(directory/row['tag']/'solve.log')
    require(data['stage']==log['STAGE'][0] and data['starts']==log['START'], 'changed stage resources')
    require(data['reference']==[[r.start,list(r.path)] for r,y in zip(pool.routes,pool.y) if y]
            and data['reference_tenths']==10*pool.cost(pool.y),'changed reference plan')
    require(data['source']['model']==trace['ROOT'][0]['model'],'changed model revision')
    for j,_,k,path in data['columns']:
        require(0<=j<int(trace['ROOT'][0]['cols']) and (pool.routes[j].start,pool.routes[j].path)==(k,tuple(path)),
                'witness route not in pool')


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('certificate',type=Path)
    parser.add_argument('--generate',type=Path,help='derive a new witness from a run-... directory')
    parser.add_argument('--match',type=Path,help='also verify against original LP and separation trace')
    args = parser.parse_args()
    data = generate(args.generate) if args.generate else json.loads(args.certificate.read_bytes())
    instance = Path(__file__).resolve().parents[3]/'instance/chen_xu_2006_event_v1'/(data['stage']['instance'].strip('"')+'.txt')
    result = verify(data,instance)
    if args.generate:
        with args.certificate.open('x',encoding='utf8') as out:
            json.dump(data,out,separators=(',',':'))
            out.write('\n')
    if args.match:
        match_snapshot(json.loads(args.certificate.read_bytes()),args.match)
    print(json.dumps(result,indent=2))
