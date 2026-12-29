"""Independent exhaustive audit of weighted Rank-1 templates on a fixed LP point.
Run with --customers to include the corresponding customer-only library.
"""
import argparse
from collections import Counter
from fractions import Fraction as F
from functools import lru_cache
from itertools import combinations, islice, permutations
import json
import math
from pathlib import Path
import numpy as np

from audit_snapshot import Row, decode, ids, load_run, require

# Independent transcription of the default plans in lm_src_controller.cpp.
# Row numbers identify distinct physical rows, not ordered copies of equal weights.
PLANS = {
    1: [(2,'1')],
    3: [(2,'111')],
    4: [(3,'2111')],
    5: [(2,'11111'),(3,'11111'),(3,'22211'),(4,'33221'),(4,'22111'),(4,'31111'),(5,'32211')],
}
MIXED = ((2,1),(2,2),(2,3),(3,1),(3,2),(4,1))
ORDINARY = ((1,0),(3,0),(4,0),(5,0))


@lru_cache(None)
def plans(c,d):
    result = []
    for q,pattern in PLANS[c+d]:
        a = tuple(map(int,pattern))
        if d and (sum(a)%q==0 or sum(a)>=c*q):
            continue
        result.extend((q,w) for w in sorted(set(permutations(a))))
    return tuple(result)


def incidence(point):
    return np.array([[r.path.count(i) for r in point.routes] for i in point.customers]+
                    [[int(r.start==k) for r in point.routes] for k in point.starts],dtype=np.int64)


def bases(n,m,c,d,size):
    vehicles = tuple(combinations(range(n,n+m),d))
    order = (a+b for a in combinations(range(n),c) for b in vehicles)
    while group := list(islice(order,size)):
        yield np.asarray(group,dtype=np.int32)


def make_row(point,base,c,pattern):
    cut = tuple(point.customers[i] for i in base[:c])
    vehicles = tuple(point.starts[i-len(point.customers)] for i in base[c:])
    return Row(cut,vehicles,*pattern)


class Scanner:
    """Enumerate customer/vehicle subsets and all distinct permutations on each.
    Integer mode is the verifier. Floating mode is only a search heuristic for a witness.
    """
    def __init__(self, point, *, exact=True, compare=True):
        self.point = point
        self.n, self.m = len(point.customers), len(point.starts)
        self.A = incidence(point)
        self.repeat = np.flatnonzero(self.A.max(axis=0)>1)
        self.present = (self.A>0).astype(np.uint8)
        self.exact = exact
        self.scale = 1
        if exact:
            point.verify()
            self.scale = math.lcm(*(x.denominator for x in point.x))
            # A row coefficient is bounded by route length + 1, and the mass of
            # routes by n+m. Reserve room for the RHS, the correction and x_T.
            bound = (self.n+self.m+1)*(max(len(r.path) for r in point.routes)+2)+5
            factor = point.mix().denominator if compare else 1
            require(4*factor*self.scale*bound < 2**63, 'unsafe integer scale')
            self.x = np.array([int(x*self.scale) for x in point.x],dtype=np.int64)
        else:
            self.x = np.array(point.x,dtype=float)
        self.y = np.array(point.y,dtype=np.int64) if compare else None

    def batches(self,c,d,chunk=4096):
        if c>self.n or d>self.m:
            return
        P = plans(c,d)
        q = np.array([a for a,_ in P])
        weights = np.array([w for _,w in P],dtype=np.int64).T
        rhs = weights.sum(axis=0)//q
        # A support column hits one of 2^(c+d) binary patterns. Its total
        # weight in that bin contributes the same coefficient to each plan.
        binary = (np.arange(1<<(c+d))[:,None] >> np.arange(c+d)) & 1
        lut = (binary @ weights)//q
        for B in bases(self.n,self.m,c,d,chunk):
            code = self.present[B[:,0]]
            for j in range(1,c+d):
                code += self.present[B[:,j]] << j
            def evaluate(values):
                hist = np.zeros((len(B),len(binary)),dtype=values.dtype)
                np.add.at(hist,(np.arange(len(B))[:,None],code),values)
                return hist @ lut
            vx = evaluate(self.x)-self.scale*rhs
            vy = evaluate(self.y)-rhs if self.y is not None else None
            # Correct the binary bin on every affected non-elementary column.
            # The denominator applies AFTER all visits and the one start row.
            for j in self.repeat:
                visits = self.A[B,j]
                hit = np.flatnonzero((visits>1).any(axis=1))
                if len(hit):
                    delta = (visits[hit] @ weights)//q - lut[code[hit,j]]
                    vx[hit] += delta*self.x[j]
                    if vy is not None and self.y[j]:
                        vy[hit] += delta*self.y[j]
            yield B, vx, vy


def show(row,vx,vy,mix):
    return {**row.as_dict(), 'x':str(vx), 'y':str(vy), 'threshold':str(mix*vx+(1-mix)*vy)}


def scan(point, families, visited=(), on_violation=None, chunk=4096):
    """Positive counts are counts of definitions, before equivalence/deduplication."""
    point = point.support()
    scanner = Scanner(point)
    d0, mix = scanner.scale, point.mix()
    p, h = mix.numerator, mix.denominator
    results, wins = {}, {}
    seen = set(visited)
    # Compare the best possible assignment(s) on bases actually inspected.
    local_seen = {(tuple(point.customers.index(i) for i in base),d) for base,d in seen}
    for c,d in families:
        if c>scanner.n or d>scanner.m:
            continue
        patterns = plans(c,d)
        count = Counter(total=0,positive=0,threshold=0,visited_positive=0,visited_threshold=0)
        best = {}
        for B,X,Y in scanner.batches(c,d,chunk):
            T = p*X+(h-p)*d0*Y
            require(Y.max()<=0, 'invalid cut on integer plan')
            count['total'] += X.size
            count['positive'] += np.count_nonzero(X>0)
            count['threshold'] += np.count_nonzero(T>0)
            if mix<=F(5,9):
                require(np.array_equal(T>0,(X>0)&(Y==0)), 'tightness test failed')
            def record(name, scores, subset=None):
                if not scores.size:
                    return
                i,j = np.unravel_index(np.argmax(scores),scores.shape)
                value = int(scores[i,j])
                if name not in best or value>best[name][0]:
                    ii = i if subset is None else subset[i]
                    row = make_row(point,B[ii],c,patterns[j])
                    vx,vy = F(int(X[ii,j]),d0),F(int(Y[ii,j]))
                    require((vx,vy)==point.violations(row), 'scalar coefficient disagreement')
                    best[name] = (value,show(row,vx,vy,mix))
            record('max_x',X)
            record('max_threshold',T)
            if on_violation:
                for i,j in zip(*np.nonzero(X>0)):
                    on_violation(make_row(point,B[i],c,patterns[j]),int(X[i,j]),int(Y[i,j]),d0)
            if d and local_seen:
                # Only positive bases can give the separator a candidate.
                keep = [i for i in np.flatnonzero((X>0).any(axis=1)) if (tuple(B[i,:c]),d) in local_seen]
                if not keep:
                    continue
                count['visited_positive'] += np.count_nonzero(X[keep]>0)
                count['visited_threshold'] += np.count_nonzero(T[keep]>0)
                record('visited_max_x',X[keep],keep)
                record('visited_max_threshold',T[keep],keep)
                for i,j in zip(*np.nonzero(X[keep]>0)):
                    idx = keep[i]
                    row = make_row(point,B[idx],c,patterns[j])
                    key = group_key(row)
                    wins[key] = max(wins.get(key,F(0)), F(int(X[idx,j]),d0))
        expected = math.comb(scanner.n,c)*math.comb(scanner.m,d)*len(patterns)
        require(count['total']==expected, 'incomplete enumeration')
        results[f'{c}+{d}'] = {**count,**{k:v for k,(_,v) in best.items()}}
    return results,wins


def base_violations(p,choices):
    capacity = Scanner(p,compare=False)
    for base_ids,d in choices:
        c = tuple(p.customers.index(i) for i in base_ids)
        pattern = plans(len(c),d)
        multipliers = np.array([w for q,w in pattern],dtype=np.int64)
        q = np.array([q for q,w in pattern],dtype=np.int64)
        rhs = multipliers.sum(axis=1)//q
        for cars in combinations(range(capacity.n,capacity.n+capacity.m),d):
            base = c+cars
            coeff = (multipliers @ capacity.A[list(base)])//q[:,None]
            scores = coeff @ capacity.x - capacity.scale*rhs
            for j in np.flatnonzero(scores>0):
                yield make_row(p,base,len(c),pattern[j])


def group_key(row):
    return (row.c,len(row.d),row.q,tuple(sorted(row.w)))

def compare_trace(point,trace,wins):
    p = point.support()
    mix = p.mix()
    tol = F(trace['ROOT'][0]['tolerance'])
    expected = {k:v for k,v in wins.items() if v>tol}
    actual = {}
    for rec in trace['WIN']:
        row,_ = decode(rec,p,False)
        vx,vy = p.violations(row)
        key = group_key(row)
        require(key not in actual and abs(vx-F(rec['v']))<F(1,10**8), 'winner mismatch')
        actual[key] = vx
    require(actual==expected, 'shadow winners differ from exhaustive matching on visited bases')
    outcome = {}
    for tag in ('ACTIVE','WIN','PICK'):
        projections = set()
        stats = Counter(total=0,x=0,threshold=0,lost_on_y=0,full_x=0,full_threshold=0)
        best = None
        for rec in trace[tag]:
            row,mem = decode(rec,p,tag!='WIN')
            vx,vy = p.violations(row,mem)
            fx,fy = p.violations(row)
            stats['total'] += 1
            stats['x'] += int(vx>0)
            stats['full_x'] += int(fx>0)
            stats['threshold'] += int(mix*vx+(1-mix)*vy>0)
            stats['full_threshold'] += int(mix*fx+(1-mix)*fy>0)
            stats['lost_on_y'] += int(vy<fy)
            proj = tuple(row.coefficients(p.routes,mem))
            projections.add((row.rhs,*(t for t,w in zip(proj,p.x) if w)))
            if tag=='PICK':
                require(vx>tol and abs(vx-F(rec['v']))<F(1,10**8) and
                        all(a==b for a,b,w in zip(proj,row.coefficients(p.routes),p.x) if w),
                        'selected memory changed a support coefficient')
            if best is None or vx>best[0]:
                best = (vx,show(row,vx,vy,mix))
        outcome[tag] = {**stats,'projections_x':len(projections),'max_x':best[1] if best else None}
    return outcome


def audit(directory,customers):
    pool,trace,active = load_run(directory)
    p = pool.support()
    visited = {(tuple(p.customers[i-1] for i in ids(r['c'])),int(r['d'])) for r in trace['VISIT']}
    result,wins = scan(p,MIXED+(ORDINARY if customers else ()),visited)
    return dict(root=trace['ROOT'][0],last_gain=trace['GAIN'][-1] if trace['GAIN'] else None,
                replay=trace['END'][0],max_weight_error=trace['max_error'],added_y=trace['appended_y'],
                cost_x=str(p.cost(p.x)),cost_y=str(p.cost(p.y)),mix=str(p.mix()),
                positive_x=sum(x>0 for x in p.x),joint_support=len(p.routes),
                ng_mass=str(sum(w for r,w in zip(p.routes,p.x) if len(set(r.path))<len(r.path))),
                templates=result,visited=len(visited),pipeline=compare_trace(p,trace,wins))


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path,help='run-... directory written by run_trace --root-audit')
    parser.add_argument('--customers',action='store_true',help='also scan all client-only plans')
    args = parser.parse_args()
    print(json.dumps(audit(args.directory,args.customers),indent=2))
