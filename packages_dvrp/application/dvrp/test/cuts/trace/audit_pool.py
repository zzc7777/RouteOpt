"""Fixed-column counterfactuals for a captured root. Does not run a pricing algorithm."""
import argparse
from collections import Counter
from fractions import Fraction as F
import json
from pathlib import Path

import numpy as np
from scipy.optimize import linprog
from scipy.sparse import csr_matrix, vstack

from audit_library import Scanner, base_violations, incidence, make_row, plans
from audit_snapshot import decode, ids, load_run, require
from audit_triples import explain_seeds, triple_rows


def memory(row, starts, support, old):
    """Conflict cover on nonzero columns. Old entries are mandatory."""
    a = dict(zip(row.c,row.w))
    b = dict(zip(row.d,row.w[len(row.c):]))
    keep = {k:set(old[k] if old else row.c) for k in (0,)+starts}
    edges = {k:set() for k in keep}
    for r in support:
        k = r.start
        residue = b.get(k,0)
        boundaries = []
        for i in r.path:
            if i in a:
                residue = (residue+a[i]) % row.q
            elif i not in keep[k]:
                boundaries.append((i,residue))
        keep[k].update(i for i,t in boundaries if t>residue)
        for pos,(j,u) in enumerate(boundaries):
            for i,t in boundaries[:pos]:
                if t>u:
                    if i==j:
                        keep[k].add(j)
                    else:
                        edges[k].add(tuple(sorted((i,j))))
    for k,nodes in keep.items():
        pairs = [(i,j) for i,j in edges[k] if i not in nodes and j not in nodes]
        added = []
        while True:
            degree = Counter(v for i,j in pairs if i not in nodes and j not in nodes for v in (i,j))
            if not degree:
                break
            i = min(degree,key=lambda x:(-degree[x],x))
            nodes.add(i)
            added.append(i)
        for i in reversed(added):
            nodes.remove(i)
            if any(u not in nodes and v not in nodes for u,v in pairs):
                nodes.add(i)
    return keep


class Batch:
    """Offline simulator. Reproduce the signed, ordered snapshot before altering its candidates."""
    def __init__(self,pool,trace,active):
        self.pool = pool
        self.old = dict(active)
        self.raw = [float(r['x']) for r in trace['COL'] if float(r['x'])]
        self.R = [pool.routes[j] for j,r in enumerate(trace['COL']) if float(r['x'])]
        self.winners = [decode(v,pool,False)[0] for v in trace['WIN']]
        self.actual = [decode(v,pool,True) for v in trace['PICK']]
        self.quota = int(trace['ROOT'][0]['quota'])
        self.eps = float(trace['ROOT'][0]['tolerance'])
        self.cache = {}
        require(tuple(sorted(pool.customers))==pool.customers, 'memory tie order requires sorted physical IDs')
        require(len(active)+self.quota<=127, 'diagnostic cannot ignore state quota')
        self.baseline = self.select(self.winners)
        require(self.baseline==self.actual, 'counterfactual selection does not recover actual compact batch')

    def project(self,row):
        if row not in self.cache:
            v = tuple(row.coefficients(self.R))
            # Match MSVC's sequential long double accumulation (binary64).
            # Python 3.12 sum() uses compensated summation and breaks some ties differently.
            value = 0.0
            for x,w in zip(v,self.raw):
                value += x*w
            value -= row.rhs
            mem = None
            if value>self.eps:
                mem = memory(row,self.pool.starts,self.R,self.old.get(row))
                require(tuple(row.coefficients(self.R,mem))==v, 'counterfactual memory loss')
            self.cache[row] = (value,(row.rhs,v),mem)
        return self.cache[row]

    def select(self,rows,include_old=True):
        # The C++ selector visits inherited rows before newly discovered rows.
        candidates = list(dict.fromkeys((list(self.old) if include_old else [])+list(rows)))
        require(len(candidates)<=1998, 'candidate truncation outside diagnostic scope')
        keys = []
        for j,r in enumerate(candidates):
            value,projection,mem = self.project(r)
            if value>self.eps:
                keys.append((-value,sum(map(len,mem.values())),r.q,j))
        taken = []
        seen = set()
        for *_,j in sorted(keys):
            row = candidates[j]
            _,proj,mem = self.project(row)
            if proj not in seen:
                seen.add(proj)
                taken.append((row,mem))
                if len(taken)==self.quota:
                    break
        return taken


def violated(point,c,d,visited=None):
    scanner = Scanner(point,compare=False)
    patterns = plans(c,d)
    for B,X,_ in scanner.batches(c,d):
        for i,j in zip(*np.nonzero(X>0)):
            r = make_row(point,B[i],c,patterns[j])
            if visited is None or (r.c,d) in visited:
                yield r


def one_per_triple(rows, point):
    # For a given base, prefer the largest exact violation, then the
    # lexicographically first assignment. No access to the integer plan.
    best = {}
    for row in rows:
        lhs = sum(x*a for x,a in zip(point.x,row.coefficients(point.routes)))
        key = (row.rhs-lhs,row.w,row.d)
        if row.c not in best or key<best[row.c][0]:
            best[row.c] = key,row
    return [r for _,r in sorted(best.values())]


def full(rows):
    return [(r,None) for r in rows]


class FixedPool:
    def __init__(self,pool):
        self.pool = pool
        self.A = csr_matrix(incidence(pool))
        self.c = np.array([r.cost for r in pool.routes],dtype=np.int64)
        self.cache = {}

    def matrix(self,rules):
        # Never replace a route by its support signature in the LP.
        rows = []
        for row,mem in rules:
            key = (row,tuple((k,tuple(sorted(v))) for k,v in sorted(mem.items())) if mem else None)
            if key not in self.cache:
                v = np.fromiter(row.coefficients(self.pool.routes,mem),dtype=np.int16)
                self.cache[key] = csr_matrix(v[None,:])
            rows.append(self.cache[key])
        return vstack(rows,format='csr'),np.array([r.rhs for r,m in rules],dtype=np.int64)

    def solve(self,rules,columns=None):
        G,b = self.matrix(rules)
        A,c = self.A,self.c
        if columns is not None:
            A,G,c = A[:,columns],G[:,columns],c[columns]
        h = linprog(c,G,b,A,np.ones(A.shape[0]),method='highs-ds')
        require(h.success,h.message)
        # The native solve discovers bases. Neither optimality nor feasibility
        # claims rely solely on solver tolerances. Recheck in integer arithmetic.
        x,scale = primal(A,G,b,h.x)
        upper = F(sum(int(c[j])*v for j,v in x.items()),scale*10)
        pi,mu,units = dual(A,G,b,c,h)
        certified = F(sum(map(int,pi))+sum(int(i)*int(j) for i,j in zip(mu,b)),units*10)
        require(0<=upper-certified<F(1,10**5), 'fixed-pool primal/dual gap too large')
        return dict(cost=float(upper),upper=str(upper),lower=str(certified),rows=len(rules),
                    positive=len(x),prices=int(np.count_nonzero(mu))), (pi,mu,units)


def basis_solution(matrix,rhs):
    """Fraction-free elimination for a small square system on the LP support."""
    rows = [list(map(int,a))+[int(b)] for a,b in zip(matrix,rhs)]
    n,previous = len(rows),1
    for i in range(n):
        pivot = next((j for j in range(i,n) if rows[j][i]),None)
        require(pivot is not None, 'singular candidate basis')
        rows[i],rows[pivot] = rows[pivot],rows[i]
        a = rows[i]
        for b in rows[i+1:]:
            for k in range(i+1,n+1):
                b[k],rem = divmod(a[i]*b[k]-b[i]*a[k],previous)
                require(rem==0, 'nonintegral elimination step')
            b[i] = 0
        previous = a[i]
    x = [F(0)]*n
    for i in reversed(range(n)):
        x[i] = (F(rows[i][n])-sum(rows[i][j]*x[j] for j in range(i+1,n)))/rows[i][i]
    return x


def primal(A,G,b,z):
    """Recover a rational feasible point. Handle large denominators via the active basis."""
    support = np.flatnonzero(z>1e-9)
    E = A[:,support].toarray()
    B = G[:,support].toarray()
    def check(vals):
        from math import lcm
        scale = lcm(*(v.denominator for v in vals))
        num = [int(v*scale) for v in vals]
        vec = np.asarray(num,dtype=object)
        if (min(num)>=0 and np.all(E @ vec==scale) and
                np.all(B @ vec<=b.astype(object)*scale)):
            return dict(zip(support,num)),scale
    for cap in (10000,100000,1000000):
        result = check([F(float(x)).limit_denominator(cap) for x in z[support]])
        if result is not None:
            return result
    from scipy.linalg import qr
    tight = abs(B @ z[support]-b)<1e-7
    M = np.vstack([E,B[tight]])
    rhs = np.r_[np.ones(len(E),dtype=int),b[tight]]
    basis = qr(M.T,pivoting=True,mode='economic')[2][:len(support)]
    result = check(basis_solution(M[basis],rhs[basis]))
    require(result is not None, 'cannot certify a primal witness')
    return result


def dual(A,G,b,c,h):
    # Try exact basic prices first. If no safe common scale is found,
    # give an outward-rounded lower certificate instead.
    from math import lcm
    for cap in (10000,100000,1000000):
        prices = [F(float(x)).limit_denominator(cap) for x in np.r_[h.eqlin.marginals,h.ineqlin.marginals]]
        units = lcm(*(p.denominator for p in prices))
        if units.bit_length()>45:
            continue
        ints = [int(p*units) for p in prices]
        if ((int(np.max(c))*units+max(map(abs,ints))*
             (int(A.sum(axis=0).max())+int(G.sum(axis=0).max()))) * 8 >= 2**63):
            continue
        pi,mu = np.array(ints[:A.shape[0]],dtype=np.int64),np.array(ints[A.shape[0]:],dtype=np.int64)
        if np.all(mu<=0) and np.all(c*units-A.T @ pi-G.T @ mu>=0):
            return pi,mu,units
    units = 10**8
    pi0 = np.rint(h.eqlin.marginals*units)
    mu0 = np.minimum(0,np.rint(h.ineqlin.marginals*units))
    bound = int(np.max(c))*units+int(np.max(np.abs(pi0)))*int(A.sum(axis=0).max())
    bound += int(np.max(np.abs(mu0)))*int(G.sum(axis=0).max())
    require((4+int(A.sum(axis=0).max()))*bound<2**63 and int(A.sum(axis=0).min())>=1,'unsafe dual scale or empty column')
    pi,mu = pi0.astype(np.int64),mu0.astype(np.int64)
    reduced = c*units-A.T @ pi-G.T @ mu
    # A column uses at least one equality, including any direct return.
    pi += min(int(reduced.min()),0)
    require(np.all(c*units-A.T @ pi-G.T @ mu>=0) and np.all(mu<=0), 'dual correction failed')
    return pi,mu,units


def background(active,selected):
    keys = {r for r,_ in selected}
    return [(r,m) for r,m in active if r not in keys]


def repair(lp,before,selected,prices):
    """Protect one feasible full-row dual on the frozen pool without using y.
    Keep inherited nodes. Each obligation is an explicit (row,route) pair.
    """
    pi,mu,units = prices
    rows = [r for r,_ in selected]
    G,_ = lp.matrix(before+selected)
    Fmat,_ = lp.matrix(before+full(rows))
    slack = lp.c*units-lp.A.T @ pi-Fmat.T @ mu
    require(slack.min()>=0, 'invalid full-row certificate')
    delta = (Fmat-G)[len(before):].toarray()
    require(delta.min()>=0, 'limited coefficient exceeds full')
    losses = delta * (-mu[len(before):,None])
    deficit = losses.sum(axis=0)-slack
    bad = np.flatnonzero(deficit>0)
    obligations = [[] for r in rows]
    for j in bad:
        needed = int(deficit[j])
        for i in np.argsort(-losses[:,j],kind='stable'):
            if needed<=0:
                break
            obligations[i].append(lp.pool.routes[j])
            needed -= int(losses[i,j])
        require(needed<=0, 'uncovered reduced cost')
    protected = [(r,memory(r,lp.pool.starts,routes,old)) if routes else (r,old)
                 for (r,old),routes in zip(selected,obligations)]
    matrix,_ = lp.matrix(before+protected)
    require((matrix-G).min()>=0 and (Fmat-matrix).min()>=0, 'non-monotone repair')
    require((lp.c*units-lp.A.T @ pi-matrix.T @ mu).min()>=0,'column failed repaired dual check')
    initial_count = entries(protected)
    # Delete optional additions while retaining this same dual. Only columns
    # that actually use this start and customer can lose a coefficient.
    margin = lp.c*units-lp.A.T @ pi-matrix.T @ mu
    for i,(r,mem) in enumerate(protected):
        price = -int(mu[len(before)+i])
        for k in sorted(mem):
            for u in sorted(mem[k]-selected[i][1][k],reverse=True):
                J = [j for j,col in enumerate(lp.pool.routes) if col.start==k and u in col.path]
                route = [lp.pool.routes[j] for j in J]
                original = np.fromiter(r.coefficients(route,mem),dtype=np.int64)
                mem[k].remove(u)
                smaller = np.fromiter(r.coefficients(route,mem),dtype=np.int64)
                loss = price*(original-smaller)
                if (margin[J]<loss).any():
                    mem[k].add(u)
                else:
                    margin[J] -= loss
    final,_ = lp.matrix(before+protected)
    require((final-G).min()>=0 and np.array_equal(lp.c*units-lp.A.T @ pi-final.T @ mu,margin)
            and margin.min()>=0, 'pruned certificate failed')
    return protected,dict(before_pruning=initial_count,negative=len(bad),negative_x_zero=sum(lp.pool.x[j]==0 for j in bad),
                          starts=dict(Counter(lp.pool.routes[j].start for j in bad)),
                          obligations=sum(map(len,obligations)),touched=sum(bool(o) for o in obligations),
                          dual_nonzero=int(np.count_nonzero(mu[len(before):])))


def entries(rules):
    return sum(len(s) for _,memory in rules for s in memory.values())


def route_probe(directory,pool,spec):
    """Check one legal elementary path outside the recorded pool."""
    from audit_snapshot import route_check, read_tags
    meta = json.loads((directory/'manifest.json').read_bytes())['runs'][0]
    log = read_tags(directory/meta['tag']/'solve.log')
    starts = {int(s['key']):s for s in log['START']}
    make = route_check(Path(meta['cmd'][1]),log['STAGE'][0],starts)
    key,seq = spec.split(':')
    path = tuple(map(int,seq.split(','))) if seq else ()
    require(int(key) in starts and (int(key) or path) and len(path)==len(set(path))
            and set(path).issubset(pool.customers),'invalid route probe')
    r = make(int(key),path)
    require(r not in pool.routes,'route already belongs to this pool')
    return r


def check_extension(pool,extra,before,plain,protected,prices):
    from dataclasses import replace
    extended = replace(pool,routes=pool.routes+(extra,),x=pool.x+(F(0),),y=pool.y+(0,))
    extended.verify()
    pi,mu,units = prices
    other = FixedPool(extended)
    def price(rules):
        G,_ = other.matrix(before+rules)
        rc = extra.cost*units-int((other.A[:,-1].T @ pi)[0])-int((G[:,-1].T @ mu)[0])
        return F(rc,units*10)
    full_rc,mem_rc = price(plain),price(protected)
    result = dict(start=extra.start,path=extra.path,cost=extra.cost/10,
                  full_price=str(full_rc),memory_price=str(mem_rc),
                  full=other.solve(before+plain)[0],limited=other.solve(before+protected)[0])
    if full_rc>=0 and mem_rc<0:
        new,info = repair(other,before,protected,prices)
        result['fix'] = [dict(row=r.as_dict(),added=sorted(m[extra.start]-prior[extra.start]))
                         for (r,m),(_,prior) in zip(new,protected) if m!=prior]
        result['recovered'] = other.solve(before+new)[0]
    return result


def inspect_batch(lp,active,selected,extra=None):
    before = background(active,selected)
    plain = full([r for r,m in selected])
    original,_ = lp.solve(before+selected)
    strong,prices = lp.solve(before+plain)
    protected,info = repair(lp,before,selected,prices)
    updated,_ = lp.solve(before+protected)
    require(F(strong['lower'])<=F(updated['upper'])<=F(strong['upper'])+F(1,10**5),
            'protected batch optimum outside certificate')
    # A superseded zero-price update can be replaced by the old (weaker) row.
    sparse = [item for item,price in zip(protected,prices[1][len(before):]) if price<0]
    support,_ = lp.solve(background(active,sparse)+sparse)
    require(F(strong['lower'])<=F(support['upper'])<=F(strong['upper'])+F(1,10**5),
            'dual-subset certificate failed')
    return dict(updates=len(selected),new=len(before)+len(selected)-len(active),
                nonzero_rows=len(sparse),nonzero_memory=entries(sparse),support=support,
                nonzero_triples=sum(len(r.c)==3 and len(r.d)==1 for r,m in sparse),
                probe=check_extension(lp.pool,extra,before,plain,protected,prices) if extra else None,
                limited=original,full=strong,protected=updated,repair=info,
                memory=entries(selected),expanded=entries(protected),
                dense=len(selected)*(len(lp.pool.starts)+1)*len(lp.pool.customers),
                triples=sum(len(r.c)==3 and len(r.d)==1 for r,m in selected))


def inspected_rows(p,trace):
    choices = ((tuple(p.customers[i-1] for i in ids(v['c'])),int(v['d'])) for v in trace['VISIT'])
    return list(base_violations(p,choices))


def compare(directory,ceilings=False,probe=None):
    pool,trace,active = load_run(directory)
    p = pool.support()
    batch = Batch(pool,trace,active)
    lp = FixedPool(pool)
    triples,scale,stats = triple_rows(p)
    enumeration = list(violated(p,3,1))
    require(set(enumeration)==set(triples) and all(p.violations(r)[0]==F(v,scale) for r,v in triples.items()),
            'sparse triple separation disagrees with exact enumeration')
    best = one_per_triple(enumeration,p)
    stats.update(explain_seeds(pool,trace,enumeration))
    stats.update(definitions=len(triples),vehicle_heavy=sum(r.w[-1]==2 for r in triples),
                 projections=len({batch.project(r)[1] for r in triples}),
                 winners=len(best),winner_projections=len({batch.project(r)[1] for r in best}))
    joint = batch.select(batch.winners+best)
    sub = np.flatnonzero([bool(x or y) for x,y in zip(pool.x,pool.y)])
    result = dict(triple=stats,baseline=lp.solve(active)[0],
                  only_support=lp.solve(background(active,batch.actual)+batch.actual,sub)[0],
                  actual=inspect_batch(lp,active,batch.actual),
                  augmented=inspect_batch(lp,active,joint,route_probe(directory,pool,probe) if probe else None),
                  triples_only=inspect_batch(lp,active,batch.select(best)))
    if ceilings:
        checks = {}
        for name,candidates in [('inspected',inspected_rows(p,trace)),
                                ('triple_winners',best),('triple_all',enumeration)]:
            # Keep all 35 active rows, updating a duplicate once. These ceilings
            # deliberately relax the per-batch update and state quotas.
            limited = [(r,batch.project(r)[2]) for r in candidates]
            require(all(m is not None for _,m in limited),'below admission threshold')
            before = background(active,limited)
            checks[name] = dict(count=len(candidates),limited=lp.solve(before+limited)[0],
                                 full=lp.solve(before+full(candidates))[0])
            if name=='inspected':
                checks[name]['full_with_active_strengthened']=lp.solve(
                    full(list(dict.fromkeys([r for r,_ in active]+candidates))))[0]
        result['ceilings'] = checks
    return result


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--ceilings',action='store_true',help='also solve larger one-batch LP controls')
    cli.add_argument('--probe',metavar='START:SEQUENCE',help='also test one new elementary route, comma-separated IDs')
    args = cli.parse_args()
    print(json.dumps(compare(args.directory,args.ceilings,args.probe),indent=2))
