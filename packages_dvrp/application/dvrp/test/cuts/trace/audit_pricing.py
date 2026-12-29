"""Reprice fixed diagnostic batches on the actual captured ng domain.
No new separation, cut retirement, incumbent or branching during these LP solves.
"""
import argparse
from dataclasses import replace
from fractions import Fraction as F
import json
import os
from pathlib import Path
import subprocess
import time

from audit_pool import Batch, FixedPool, background, entries, full, one_per_triple, repair
from audit_snapshot import Row, digest, load_run, read_tags, require, route_check
from audit_triples import triple_rows


class Pricing:
    def __init__(self,directory,pool,root):
        entry, = json.loads((directory/'manifest.json').read_bytes())['runs']
        base = directory/entry['tag']
        self.domain = base/'root.txt.domain'
        self.customer_hash = entry.get('customer')
        self.exe = Path(entry['cmd'][0]).with_name('dvrp_audit_price'+('.exe' if os.name=='nt' else ''))
        require(digest(self.domain)==entry['domain'] and digest(self.exe)==entry['pricer'],'changed domain or pricer')
        log = read_tags(base/'solve.log')
        stage, = log['STAGE']
        starts = {int(s['key']):s for s in log['START']}
        instance = Path(entry['cmd'][1])
        self.route = route_check(instance,stage,starts)
        lines = self.domain.read_text(encoding='ascii').splitlines()
        sid,t,deadline,n,m,revision = lines[0].split()
        require(sid==stage['id'] and t==stage['time'] and deadline==stage['return_deadline']
                and int(n)==len(pool.customers) and int(m)==len(pool.starts) and revision==root['ng']
                and len(lines)==1+len(starts)+len(pool.customers),'domain identity mismatch')
        self.order = tuple(int(l.split()[0]) for l in lines[1:1+len(starts)])
        require(self.order[0]==0 and set(self.order)==set(starts),'start mismatch')
        for k,line in zip(self.order,lines[1:]):
            s = starts[k]
            require(list(map(float,line.split()))==[float(s[key]) for key in
                    ('key','customer','x','y','time','remaining_capacity')],'start resources changed')
        self.ng = {}
        vertex = {}
        for line in instance.read_text(encoding='utf-8-sig').splitlines():
            v = line.split()
            if len(v)==8 and v[0].isdigit():
                vertex[int(v[0])] = list(map(float,v[1:7]))
        self.coords = {i:values[:2] for i,values in vertex.items()}
        self.coords[0] = [stage['return_x'],stage['return_y']]
        for i,line in zip(pool.customers,lines[1+len(starts):]):
            key,*data,bits = line.split()
            require(i==int(key) and vertex[i]==list(map(float,data)) and len(bits)==len(pool.customers)
                    and set(bits)<=set('01'),'domain customer mismatch')
            self.ng[i] = {j for j,flag in zip(pool.customers,bits) if flag=='1'}
            require(i in self.ng[i],'ng missing self')
        for r in pool.routes:
            self.check_ng(r)

    def check_ng(self,r):
        visited = set()
        require(len(r.path)<=len(self.ng) and (r.path or r.start),'route length outside domain')
        for i in r.path:
            require(i not in visited,'invalid ng repetition')
            visited.intersection_update(self.ng[i])
            visited.add(i)

    def customer_batch(self,pool,trace,quota):
        """Use the current customer separator once. Do not offer the 35 mixed rows for update."""
        require(0<quota and len(trace['COL'])==len(pool.routes),'customer control needs original column pool')
        exe = self.exe.with_name('dvrp_audit_customer'+self.exe.suffix)
        source = digest(exe)
        require(self.customer_hash in (None,source),'changed customer separator')
        dense = {i:j for j,i in enumerate(pool.customers,1)}
        nums = [len(dense),len(self.order),len(pool.routes),quota,*self.order]
        for i in (*pool.customers,0):
            nums.extend(self.coords[i])
        for info,r in zip(trace['COL'],pool.routes):
            nums.extend([r.start,info['x'],len(r.path),*(dense[i] for i in r.path)])
        out = subprocess.run([str(exe)],input=' '.join(map(str,nums))+'\n',
                             capture_output=True,text=True,timeout=40)
        if out.returncode:
            raise RuntimeError(out.stderr.strip() or f'separator failed {out.returncode}')
        count,*lines = out.stdout.splitlines()
        require(int(count)==len(lines) and 0<len(lines)<=quota,'bad customer batch size')
        selected = []
        p = pool.support()
        for line in lines:
            it = iter(line.split())
            def number():
                return int(next(it))
            def physical(size):
                ids = tuple(number() for _ in range(size))
                require(0<size<=len(dense) and all(1<=i<=len(dense) for i in ids)
                        and tuple(sorted(set(ids)))==ids,'invalid customer IDs')
                return tuple(pool.customers[i-1] for i in ids)
            q,rhs,v,size = number(),number(),float(next(it)),number()
            row = Row(physical(size),(),q,tuple(number() for _ in range(size)))
            require(size in (1,3,4,5) and all(0<w<q for w in row.w) and rhs==row.rhs,'invalid customer row')
            memory = {}
            for k in sorted(self.order):
                require(number()==k,'customer memory scope mismatch')
                memory[k] = set(physical(number()))
                require(memory[k].issuperset(row.c),'customer memory missing base')
            require(next(it,None) is None,'trailing data')
            vx,vy = p.violations(row,memory)
            require(abs(float(vx)-v)<1e-8 and vx>0 and vy<=0,'customer row mismatch')
            selected.append((row,memory))
        require(len(dict(selected))==len(selected),'duplicate customer rows')
        return selected,source

    def price(self,pool,rules,dual,direction):
        pi,mu,units = dual
        n = len(pool.customers)
        require(len(rules)==len(mu) and len(pi)==n+len(pool.starts),'inconsistent dual dimensions')
        vehicle = dict(zip(pool.starts,pi[n:]))
        nums = [int(v)/(units*10) for v in list(pi[:n])+[vehicle[k] for k in self.order[1:]]]
        nums.append(len(rules))
        for (r,m),u in zip(rules,mu):
            nums.extend([int(u)/(units*10),r.q,r.rhs,len(r.c),len(r.d)])
            for j,w in zip(r.c+r.d,r.w):
                nums.extend((j,w))
            for k in (0,)+pool.starts:
                memory = sorted(m[k]) if m else pool.customers
                nums.extend([len(memory),*memory])
        answer = subprocess.run([str(self.exe),str(self.domain),direction],input=' '.join(map(str,nums))+'\n',
                                capture_output=True,text=True,timeout=40)
        if answer.returncode:
            raise RuntimeError(answer.stderr.strip() or f'pricer failed {answer.returncode}')
        customers = dict(zip(pool.customers,pi[:n]))
        minima,columns = {},{}
        labels = None
        for line in answer.stdout.splitlines():
            tag,k,*tail = line.split()
            k = int(k)
            if tag=='EXACT':
                labels = k
                continue
            require(k in self.order,'unknown start')
            if tag=='EMPTY':
                require(k==0 and k not in minima,'unexpected infeasible start')
                minima[k] = None
                continue
            require(tag in ('BEST','ADD'),'unrecognized price output')
            cost,rc,*seq = tail
            r = self.route(k,tuple(map(int,seq)))
            self.check_ng(r)
            checked = reduced(r,rules,dual,customers,vehicle)
            require(abs(float(rc)-float(checked))<=1e-7 and abs(float(cost)-r.cost/10)<=1e-7,
                    'independent route price failed')
            if tag=='BEST':
                require(k not in minima,'duplicate minimum')
                minima[k] = checked
            if checked<0:
                columns[r] = checked
        require(labels is not None and set(minima)==set(self.order),'missing exact start')
        require(all(minima[r.start]<=v+F(1,10**7) for r,v in columns.items()),'candidate below declared minimum')
        return minima,columns,labels


def reduced(r,rules,dual,customers,vehicles):
    pi,mu,units = dual
    value = r.cost*units-int(vehicles.get(r.start,0))-sum(int(customers[j]) for j in r.path)
    value -= sum(int(w)*next(row.coefficients([r],mem)) for (row,mem),w in zip(rules,mu) if w)
    return F(value,units*10)


def extend(p,cols):
    new = tuple(cols)
    return replace(p,routes=p.routes+new,x=p.x+(F(0),)*len(new),y=p.y+(0,)*len(new))


def correction(p,minima):
    # Any feasible point uses exactly one route of each external vehicle,
    # and no more than n nonempty depot routes.
    return len(p.customers)*min(F(0),minima[0] or F(0))+sum(min(F(0),minima[k]) for k in p.starts)


def close(pricer,pool,active,selected,kind,direction='both',iterations=25,seconds=100):
    """Fixed-memory controls and the finite memory expansion test start with the same pool."""
    before = background(active,selected)
    original = selected
    fixed = before+full([r for r,_ in selected])
    adaptive = kind.endswith('-adaptive')
    trace = []
    began = time.monotonic()
    for _ in range(iterations):
        require(time.monotonic()-began<seconds,'diagnostic wall budget exhausted')
        lp = FixedPool(pool)
        if adaptive:
            solution,dual = lp.solve(fixed)
            selected,info = repair(lp,before,selected,dual)
            current = before+selected
            require(lp.solve(current)[0]['cost']<=solution['cost']+1e-6,'invalid repaired objective')
        else:
            current = before+selected
            solution,dual = lp.solve(current)
            info = None
        minima,cols,labels = pricer.price(pool,current,dual,direction)
        pi,mu,units = dual
        customers = dict(zip(pool.customers,pi))
        vehicles = dict(zip(pool.starts,pi[len(pool.customers):]))
        extra = {r:v for r,v in cols.items() if v<0}
        require(set(extra).isdisjoint(pool.routes),'negative price of a pool route')
        losses = 0
        if adaptive:
            for r,v in extra.items():
                vfull = reduced(r,fixed,dual,customers,vehicles)
                require(vfull>=v,'negative loss for a new column')
                losses += int(vfull>=0)
        lower = F(solution['lower'])+correction(pool,minima)
        upper = F(solution['upper'])
        require(lower<=upper,'dual exceeds primal')
        trace.append(dict(pool=len(pool.routes),cost=float(upper),lower=float(lower),labels=labels,
                          negative=len(extra),memory_only=losses if adaptive else None,
                          starts={k:str(v) for k,v in minima.items()},entries=entries(selected)))
        if not extra:
            require(upper-lower<F(1,10**5),'insufficient final dual precision')
            return dict(mode=kind,direction=direction,lower=str(lower),upper=str(upper),
                        added=len(pool.routes)-trace[0]['pool'],passes=len(trace),
                        start_entries=entries(original),end_entries=entries(selected),
                        labels=sum(z['labels'] for z in trace),trace=trace)
        pool = extend(pool,extra)
    raise RuntimeError(f'{kind}: no complete result after {iterations} rounds')


def price_controls(directory,controls,direction):
    pool,trace,active = load_run(directory)
    pricer = Pricing(directory,pool,trace['ROOT'][0])
    batch = Batch(pool,trace,active)
    p = pool.support()
    best = one_per_triple(list(triple_rows(p)[0]),p)
    augmented = batch.select(batch.winners+best)
    require(len(augmented)==len(batch.actual),'unequal update counts')
    control = None
    for mode in controls:
        if mode=='base':
            selected = []
        elif mode.startswith('customer'):
            if control is None:
                control = pricer.customer_batch(pool,trace,batch.quota)
            selected,signature = control
        elif mode.startswith('legacy'):
            selected = batch.actual
        else:
            selected = augmented
        if mode in ('protected','sparse'):
            lp = FixedPool(pool)
            before = background(active,selected)
            strong,prices = lp.solve(before+full([r for r,m in selected]))
            selected,_ = repair(lp,before,selected,prices)
            if mode=='sparse':
                selected = [item for item,price in zip(selected,prices[1][len(before):]) if price<0]
        report = close(pricer,pool,active,selected,mode,direction)
        if mode.startswith('customer'):
            report.update(customer_sha256=signature,rows=len(selected),
                          sizes=[len(r.c) for r,_ in selected],weighted=sum(len(set(r.w))>1 for r,_ in selected))
        yield report


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('controls',nargs='+',choices=('base','legacy','augmented','protected','sparse',
                                                 'legacy-adaptive','augmented-adaptive',
                                                 'customer','customer-adaptive'))
    cli.add_argument('--direction',choices=('forward','both'),default='both')
    opts = cli.parse_args()
    for report in price_controls(opts.directory,opts.controls,opts.direction):
        print(json.dumps(report),flush=True)
