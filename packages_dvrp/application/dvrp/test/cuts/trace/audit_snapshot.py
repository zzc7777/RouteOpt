"""Read one closed pure-mixed root. All proof checks use route rows, never a dual vector."""
from collections import Counter, defaultdict
from dataclasses import dataclass
from fractions import Fraction as F
import json
import math
from pathlib import Path

import numpy as np

from run_trace import digest, fields


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


@dataclass(frozen=True)
class Route:
    start: int
    path: tuple
    cost: int  # tenths


@dataclass(frozen=True, order=True)
class Row:
    c: tuple  # physical customer IDs
    d: tuple  # stable external start IDs
    q: int
    w: tuple  # customer numerators in order, followed by vehicle numerators

    @property
    def rhs(self):
        return sum(self.w)//self.q

    def coefficients(self, routes, memory=None):
        """Independent scalar evaluation, including non-elementary visits and direct returns."""
        a = dict(zip(self.c, self.w))
        b = dict(zip(self.d, self.w[len(self.c):]))
        for r in routes:
            state, total = b.get(r.start, 0), 0
            for i in r.path:
                if memory is not None and i not in memory[r.start]:
                    state = 0
                else:
                    carry, state = divmod(state+a.get(i, 0), self.q)
                    total += carry
            yield total

    def as_dict(self):
        return dict(C=self.c, D=self.d, q=self.q, weights=self.w, rhs=self.rhs)


@dataclass
class Point:
    customers: tuple
    starts: tuple  # excludes origin
    routes: tuple
    x: tuple
    y: tuple

    def cost(self, weights):
        return sum((r.cost*w for r, w in zip(self.routes, weights)), F(0))/10

    def verify(self):
        require(len(self.routes)==len(self.x)==len(self.y), 'vector length mismatch')
        require(len(self.customers)==len(set(self.customers)) and len(self.starts)==len(set(self.starts))
                and 0 not in self.starts, 'duplicate or invalid rows')
        require(all(t in (0, 1) for t in self.y), 'nonintegral comparison plan')
        require(all(x >= 0 for x in self.x), 'negative column')
        for weights in (self.x, self.y):
            coverage, vehicles = Counter(), Counter()
            for r, w in zip(self.routes, weights):
                require(r.start in (0,)+self.starts and (r.start or r.path), 'invalid start or empty depot route')
                require(set(r.path).issubset(self.customers), 'unknown customer')
                if r.start:
                    vehicles[r.start] += w
                for i in r.path:
                    coverage[i] += w
            require(all(coverage[i]==1 for i in self.customers), 'customer equality failed')
            require(all(vehicles[k]==1 for k in self.starts), 'vehicle equality failed')

    def support(self):
        return Point(self.customers, self.starts, *map(tuple, zip(*(
            (r,x,y) for r,x,y in zip(self.routes,self.x,self.y) if x or y))))

    def violations(self, row, memory=None):
        v = tuple(row.coefficients(self.routes, memory))
        return tuple(sum((t*s for t,s in zip(v, weights)), F(0))-row.rhs for weights in (self.x,self.y))

    def mix(self):
        gap = self.cost(self.y)-self.cost(self.x)
        require(gap >= F(1,10), 'comparison threshold lies below the fractional solution')
        return F(1,10)/gap


def rational(raw):
    # Reconstruct a nearby witness, then verify every equality/inequality exactly.
    v = F(raw)
    w = v.limit_denominator(100000)
    require(abs(w-v) <= F(1,10**9) and w>=0, 'LP weight could not be reconstructed')
    return w


def read_tags(path):
    tags = defaultdict(list)
    with path.open(encoding='utf8') as f:
        for line in f:
            if line.strip():
                tags[line.split()[0]].append(fields(line))
    return tags


def ids(s):
    return tuple(json.loads(s))


def route_check(instance, stage, starts):
    # The stage contains vehicle-specific location, clock and residual capacity.
    vertices = {}
    for line in instance.read_text(encoding='utf-8-sig').splitlines():
        parts = line.split()
        if len(parts)==8 and parts[0].isdigit():
            vertices[int(parts[0])] = tuple(map(float,parts[1:7]))
    def arc(x,y,u,v):
        # stage_data.cpp::routeOptDistance takes sqrt(float), then truncates.
        return math.floor(10*(float(np.sqrt(np.float32((x-u)**2+(y-v)**2)))+1e-6))
    def route(k, path):
        start = starts[k]
        x,y,t,cap = (float(start[i]) for i in ('x','y','time','remaining_capacity'))
        cost = 0
        for i in path:
            u,v,d,a,b,s = vertices[i]
            length = arc(x,y,u,v)
            cost += length
            t = max(a, t+length/10)
            cap -= d
            require(t<=b+1e-6 and cap>=-1e-6, 'infeasible customer visit')
            x,y,t = u,v,t+s
        last = arc(x,y,float(stage['return_x']),float(stage['return_y']))
        require(t+last/10<=float(stage['return_deadline'])+1e-6, 'infeasible return')
        return Route(k,path,cost+last)
    return route

def decode(r, point, with_memory):
    local = point.customers
    def physical(values):
        require(all(1<=i<=len(local) for i in values), 'bad dense ID')
        return tuple(local[i-1] for i in values)
    c = physical(ids(r['c']))
    d = tuple(sorted(int(name[1:]) for name in r if name.startswith('k')))
    w = (ids(r['w']) or (1,)*len(c))+tuple(int(r[f'k{k}']) for k in d)
    row = Row(c,d,int(r['q']),w)
    require(len(w)==len(c)+len(d) and all(0<i<row.q for i in w) and d
            and set(d).issubset(point.starts) and int(r['rhs'])==row.rhs, 'bad row')
    memory = None
    if with_memory:
        memory = {k:set(physical(ids(r[f'm{k}']))) for k in (0,)+point.starts}
        require(all(set(c).issubset(m) for m in memory.values()), 'base outside memory')
    return row,memory


def load_run(directory):
    directory = directory.resolve()
    meta = json.loads((directory/'manifest.json').read_bytes())
    entry, = meta['runs']
    tag = entry['tag']
    base = directory/tag
    instance = Path(entry['cmd'][1])
    reference = Path(meta['history'])/(instance.stem+'-mixed_only.log')
    for key, path in [('root',base/'root.txt'),('log',base/'solve.log'),
                      ('instance',instance),('reference',reference)]:
        require(digest(path)==entry[key], f'changed input {key}')
    require(not entry['drift'], 'work changed; refuse historical attribution')
    trace = read_tags(base/'root.txt')
    log = read_tags(base/'solve.log')
    root, = trace['ROOT']
    end, = trace['END']
    stage, = log['STAGE']
    solve, = log['SOLVE']
    require(solve['executed']=='true' and solve['status']=='Optimal' and
            solve['stage']==stage['id']==root['stage'], 'stage/plan mismatch')
    require(root['ids']==stage['customers'] and root['max_base']=='5', 'customer map or template mismatch')
    with reference.open(encoding='utf8') as f:
        final = [fields(l) for l in f if l.startswith('ROOT_PROGRESS ') and fields(l)['stage']==stage['id']][-1]
    require(final['level']=='exact' and final['phase']=='cost' and final['added']=='0'
            and final['softbox']=='false', 'expected unperturbed final exact pricing')
    for key, prior in [('model','model'),('lp','lp'),('priced','priced_lb'),('active','priced_mixed_r1c'),
                       ('cols','real_before')]:
        require(abs(F(root[key])-F(final[prior])) <= F(1,10**8), 'historical root mismatch '+key)
    starts = {int(s['key']):s for s in log['START']}
    require(0 in starts and len(starts)==int(stage['external_starts'])+1, 'missing starts')
    route = route_check(instance,stage,starts)
    support, x, y = [], [], []
    error = F(0)
    for j,col in enumerate(trace['COL']):
        r = route(int(col['start']),ids(col['path']))
        require(j==int(col['j']) and abs(r.cost-10*F(col['cost']))<=F(1,10**6), 'column cost/ID mismatch')
        support.append(r)
        x.append(rational(col['x']))
        error = max(error,abs(x[-1]-F(col['x'])))
        y.append(0)
    require(len(x)==int(root['cols']), 'truncated column pool')
    index = {r:j for j,r in enumerate(support)}
    for info in log['ROUTE']:
        require(info['executed']=='true' and info['stage']==stage['id'], 'unaccepted comparison route')
        r = route(int(info['start']),ids(info['customers']))
        if r not in index:
            index[r] = len(x)
            support.append(r)
            x.append(F(0))
            y.append(0)
        y[index[r]] += 1
    pool = Point(ids(root['ids']),tuple(sorted(set(starts)-{0})),tuple(support),tuple(x),tuple(y))
    pool.verify()
    point = pool.support()
    for weights,cost in [(point.x,root['lp']),(point.y,solve['ub'])]:
        require(abs(point.cost(weights)-F(cost))<=F(1,10**8), 'reconstructed cost mismatch')
    require(len(trace['ACTIVE'])==int(root['active']) and len(trace['WIN'])==int(end['wins'])
            and len(trace['PICK'])==int(end['accepted']), 'truncated separation trace')
    active = [decode(r,point,True) for r in trace['ACTIVE']]
    for row,mem in active:
        require(max(point.violations(row,mem))<=0, 'active row violated')
    trace['max_error']=float(error)
    trace['appended_y']=len(x)-int(root['cols'])
    return pool,trace,active
