"""Offline diagnostics on two consecutive signed supports. Does not alter the cut pool."""
from collections import Counter
from math import fsum

import numpy as np

from audit_snapshot import require


def numerators(row, support):
    """Total unrounded numerator, including each external start exactly once."""
    vehicle = dict(zip(row.d,row.w[len(row.c):]))
    return tuple(vehicle.get(r.start,0)+sum(v*a[i] for i,v in zip(row.c,row.w)) for r,x,a in support)


def remainders(row, support, memory=None):
    """Integer left coefficients and right side after substituting the master equalities."""
    g = sum(row.w)%row.q
    require(2<=row.q<=5 and g>0, 'unsupported residue normalization')
    total = numerators(row,support)
    if memory is None:
        return tuple(t%row.q for t in total),g
    actual = row.coefficients((r for r,x,a in support),memory)
    adjusted = tuple(t-row.q*c for t,c in zip(total,actual))
    require(all(0<=x<2**55 for x in adjusted), 'invalid memory or unsafe cross product')
    return adjusted,g


def repair_type(row, memory, support, full, limited):
    """Can one extra (start, customer) restore all *coefficients*, including signed columns?"""
    lost = [(r,a,f) for (r,x,a),f,m in zip(support,full,limited) if f!=m]
    require(lost, 'no coefficient lost')
    if len({r.start for r,a,f in lost})>1:
        return 'multiple_starts'
    k = lost[0][0].start
    candidates = set.intersection(*(set(a)-memory[k] for r,a,f in lost))
    for i in sorted(candidates):
        trial = {**memory,k:memory[k]|{i}}
        if tuple(row.coefficients((r for r,a,f in lost),trial))==tuple(f for r,a,f in lost):
            return 'single_entry'
    return 'multiple_entries'


class BatchComparison:
    """Compare old picks, as recorded, without assuming they remain active next round."""
    def __init__(self, current, support, following, eps):
        self.support,self.following = support,following
        self.stats = Counter(dict.fromkeys(('old_limited','old_full_only','old_uncertain','old_safe',
                                             'residue_equal','residue_weaker','residue_other',
                                             'broken_full','broken_memory','kept_limited',
                                             'single_entry','multiple_entries','multiple_starts',
                                             'one_update','one_new','one_same','one_absent','one_distinct','one_implied'),0))
        self.repairs = []
        initial,full,limited,right = [],[],[],[]
        old_routes = {(r.start,r.path) for r,x,a in support}
        for _,row,memory in current:
            a,g = remainders(row,support)
            require(a==remainders(row,support,memory)[0], 'previous support memory mismatch')
            b,_ = remainders(row,following)
            c,_ = remainders(row,following,memory)
            require(all(u<=v and (u==v or (r.start,r.path) not in old_routes)
                        for u,v,(r,x,d) in zip(b,c,following)), 'lost carry on a previous route')
            initial.append(a)
            full.append(b)
            limited.append(c)
            right.append(g)
            totals = numerators(row,following)
            def score(values,positive=False):
                return fsum(((t-u)//row.q)*x for t,u,(r,x,d) in zip(totals,values,following)
                            if not positive or x>0)-row.rhs
            low,high,bound = score(c),score(b),score(b,True)
            require(min(abs(y-eps) for y in (low,high,bound))>1.e-10, 'ambiguous old row threshold')
            key = ('old_limited' if low>eps else 'old_full_only' if high>eps else
                   'old_uncertain' if bound>eps else 'old_safe')
            self.stats[key] += 1
            if key=='old_full_only':
                full_counts = tuple(t//row.q for t in totals)
                limited_counts = tuple((t-u)//row.q for t,u in zip(totals,c))
                kind = repair_type(row,memory,following,full_counts,limited_counts)
                self.stats[kind] += 1
                if kind=='single_entry':
                    self.repairs.append((row,full_counts))
        self.initial = np.asarray(initial,dtype=np.int64)
        self.full = np.asarray(full,dtype=np.int64)
        self.limited = np.asarray(limited,dtype=np.int64)
        self.right = np.asarray(right,dtype=np.int64)[:,None]

    def check_repairs(self, later):
        """Match each one-entry option to the actual later batch without using it for selection."""
        new = {row:identifier for identifier,row,memory in later}
        projections = {(row.rhs,tuple(row.coefficients(r for r,x,a in self.following)))
                       for _,row,memory in later}
        missing = set()
        implied = set()
        compared = [remainders(row,self.following) for row in new] if self.repairs else []
        for row,full in self.repairs:
            signature = row.rhs,full
            if row in new:
                key = 'one_update' if new[row] else 'one_new'
            elif signature in projections:
                key = 'one_same'
            else:
                key = 'one_absent'
                missing.add(signature)
                a,g = remainders(row,self.following)
                if any(all(x*g<=y*h for x,y in zip(b,a)) for b,h in compared):
                    implied.add(signature)
            self.stats[key] += 1
        self.stats['one_distinct'] = len(missing)
        self.stats['one_implied'] = len(implied)
        require(sum(self.stats[k] for k in ('single_entry','multiple_entries','multiple_starts'))
                == self.stats['old_full_only'], 'repair accounting error')
        require(sum(self.stats[k] for k in ('one_update','one_new','one_same','one_absent'))
                == self.stats['single_entry'], 'one-entry accounting error')

    def classify(self, target):
        """For a full target test all single previous rows. Equal residuals take precedence."""
        if not self.right.size:
            self.stats['residue_other'] += 1
            return
        old,g = remainders(target,self.support)
        next_,_ = remainders(target,self.following)
        # An old normalized residue vector no larger than target implies target.
        delta = self.right*old-g*self.initial
        match = (delta>=0).all(axis=1)
        if not match.any():
            self.stats['residue_other'] += 1
            return
        self.stats['residue_equal' if (delta==0).all(axis=1).any() else 'residue_weaker'] += 1
        second = self.right*next_
        if not (match & (g*self.full<=second).all(axis=1)).any():
            self.stats['broken_full'] += 1
        elif not (match & (g*self.limited<=second).all(axis=1)).any():
            self.stats['broken_memory'] += 1
        else:
            self.stats['kept_limited'] += 1
