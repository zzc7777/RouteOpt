"""Independent five-row arithmetic for signed support snapshots. No solver or cut selection."""
from collections import Counter, defaultdict
from itertools import combinations, permutations
from math import lcm

from audit_snapshot import require


def has_five_cycle(rows,edges):
    """Undirected support graph with five distinct row IDs."""
    require(len(set(rows))==len(rows)==5,'expected five rows')
    for rest in permutations(rows[1:]):
        if rest[0]<rest[-1]:
            cycle = (rows[0],)+rest
            if all(frozenset((cycle[i-1],cycle[i])) in edges for i in range(5)):
                return True
    return False


class Extensions:
    """Integer units for the exact binary weights read from one snapshot."""

    def __init__(self, customers, starts, support, tolerance):
        self.customers = tuple(sorted(customers))
        self.starts = tuple(sorted(starts))
        require(self.starts and min(self.starts)>0 and len(set(self.starts))==len(self.starts),
                'bad external starts')
        eps, den = tolerance.as_integer_ratio()
        raw = [(r.start, a, *x.as_integer_ratio()) for r,x,a in support if x]
        self.unit = lcm(den, *(d for k,a,u,d in raw))
        self.eps = eps*(self.unit//den)
        require(self.eps>0, 'expected positive tolerance')
        self.cols = [(k,a,u*(self.unit//d)) for k,a,u,d in raw]
        self.joint, self.external = Counter(), set()
        self.visit = defaultdict(Counter)
        mass, selected = Counter(), Counter()
        self.repeat = set()
        for k,a,x in self.cols:
            require(k==0 or k in self.starts,'unknown start')
            if x<=0:
                continue
            if k:
                selected[k] += x  # Includes direct returns.
            for i,count in a.items():
                if count>1:
                    self.repeat.add(i)
                mass[i] += x
                if k:
                    self.visit[k][i] += x
            for edge in combinations(sorted(a),2):
                self.joint[edge] += x
                if k:
                    self.external.add(edge)
        self.high = {i for i,s in mass.items() if 2*s>=2*self.unit+self.eps}
        self.all = any(2*s>=2*self.unit+self.eps for s in selected.values())

    def screened(self, triple):
        """True means admitted before ranking, not necessarily violated."""
        if self.all or self.repeat.intersection(triple) or self.high.intersection(triple):
            return True
        edges = tuple(combinations(sorted(triple),2))
        return bool(self.external.intersection(edges)) or all(self.joint[e]>0 for e in edges)

    def best_three(self, triple):
        """Full 3+1 maximum (including non-violated values) in snapshot units."""
        best = None
        for heavy in (None,*triple):
            amount = -self.unit
            gains = dict.fromkeys(self.starts,0)
            for k,a,x in self.cols:
                z = sum(a[i] for i in triple)+(a[heavy] if heavy is not None else 0)
                amount += (z//3)*x
                if k and z%3+(2 if heavy is None else 1)>=3:
                    gains[k] += x
            value = amount+max(gains.values())
            best = value if best is None else max(best,value)
        return best

    def residual(self, customers):
        """For sets with no admitted triple, return the edge test and the RHS-two upper bound."""
        c = tuple(sorted(customers))
        d = 5-len(c)
        require(d in (1,2) and len(self.starts)>=d and
                not any(self.screened(t) for t in combinations(c,3)), 'outside residual domain')
        edges = [e for e in combinations(c,2) if self.joint[e]>0]
        matched = bool(edges) if d==2 else any(set(e).isdisjoint(f) for e,f in combinations(edges,2))
        external = sorted((sum(self.visit[k][i] for i in c) for k in self.starts), reverse=True)
        upper = sum(self.joint[e] for e in edges)+sum(external[:d])-2*self.unit
        return matched, upper

    def residual_motifs(self, customers, vehicles):
        """Heavy mixed triangle and five-cycle tests on the five fixed rows."""
        c = tuple(sorted(customers))
        vs = tuple(-k for k in vehicles)
        require(len(c)+len(vs)==5 and len(set(vs))==len(vs) and
                all(-v in self.starts for v in vs), 'invalid vehicle choice')
        self.residual(c)
        rows = c+vs
        def mass(i,j):
            i,j = sorted((i,j))
            if j<0:
                return 0
            return self.visit[-i][j] if i<0 else self.joint[i,j]
        edges = {frozenset((i,j)) for i,j in combinations(rows,2) if mass(i,j)}
        heavy = any(2*(mass(i,j)+mass(i,v)+mass(j,v)) > 2*self.unit+self.eps
                    for i,j in combinations(c,2) for v in vs)
        return heavy, has_five_cycle(rows,edges)

    def joint_maxima(self, triple, q, weights):
        """Assign slots 4 and 5 to two different external starts or to a customer and a start.

        Return (score, key4, key5) and {customer: (score, key5)} in integer units.
        Ties prefer the lexicographically smaller assigned keys.
        """
        require(len(set(triple))==3 and len(weights)==5 and all(0<w<q for w in weights),
                'invalid template')
        alpha, beta = weights[-2:]
        base = -(sum(weights)//q)*self.unit
        vehicle4, vehicle5, customer = Counter(), Counter(), Counter()
        cross = defaultdict(Counter)
        for k,a,x in self.cols:
            z = sum(w*a[i] for i,w in zip(triple,weights))
            integral, residue = divmod(z,q)
            base += integral*x
            carry = int(residue+beta>=q)
            if k:
                vehicle4[k] += int(residue+alpha>=q)*x
                vehicle5[k] += carry*x
            for i,count in a.items():
                if i in triple:
                    continue
                extra, after = divmod(residue+alpha*count,q)
                customer[i] += extra*x
                delta = int(after+beta>=q)-carry
                if k and delta:
                    cross[i][k] += delta*x
        order = sorted(self.starts,key=lambda k:(-vehicle5[k],k))
        best2 = None
        if len(order)>=2:
            scores = []
            for k in order:
                other = order[1] if k==order[0] else order[0]
                scores.append((base+vehicle4[k]+vehicle5[other],k,other))
            best2 = min(scores,key=lambda r:(-r[0],r[1:]))
        best1 = {}
        for i in self.customers:
            if i in triple:
                continue
            corrections = cross[i]
            # At most degree(i)+1 inspections for an uncorrected vehicle.
            outside = next((k for k in order if k not in corrections),None)
            choices = [(vehicle5[k]+v,k) for k,v in corrections.items()]
            if outside is not None:
                choices.append((vehicle5[outside],outside))
            gain, k = min(choices,key=lambda r:(-r[0],r[1]))
            best1[i] = base+customer[i]+gain, k
        return best2, best1
