"""Offline validation. The pricing control never reads the teacher data."""
from build25 import HERE,OUT,f,pr,render,builder
from pathlib import Path
import collections,sys,unittest
sys.path.append(str(HERE.parent/'dvrp-history-v7'))
from test_repair import projected
def parents(path):
    lines=path.read_text('ascii').splitlines()
    n,m,np,count=map(int,lines[0].split()[6:10])
    k=n+m+2
    plan=[list(map(int,r.split()[2:])) for r in lines[k:k+np]]
    pool=[list(map(int,r.split()[4:])) for r in lines[k+np:k+np+count]]
    return pool+plan,len(pool)

def sets_trace(rows, expected, x, logged, starts, cust, depot):
    """Reconstruct all feasible ordered repair proposals, including native singletons."""
    k=int(expected['seed_base'])
    budget=min(160,int(expected['batch'])*len(cust)+4)
    first=[tuple(r) for r in rows[:k]]
    known=set(first)
    need=sorted(cust)
    vehicles=sorted(v for v in starts if v)
    def total(plan):
        f.require(sorted(i for r in plan for i in r[1:])==need and
                  sorted(r[0] for r in plan if r[0])==vehicles,'unbalanced repaired cover')
        return sum(f.visit(starts[r[0]],r[1:],cust,depot)[0] for r in plan)
    baseline=best=total(first)
    selected=first
    accepted,other=[],[]
    tried=better=0
    for t in logged:
        if len(accepted)+len(other)>=budget:break
        candidate=(int(t['start']), *map(int,t['seq'].split('.')))
        if x not in candidate[1:] or candidate in known:continue
        tried+=1
        leftovers=[]
        for start,*old in first:
            vehicle=start if start!=candidate[0] else 0
            kept=tuple(i for i in old if i not in candidate[1:])
            if vehicle or kept:leftovers.append((vehicle,*kept))
        # Verify matched coverage separately before testing physical feasibility.
        proposal=[candidate,*leftovers]
        f.require(sorted(i for r in proposal for i in r[1:])==need and
                  sorted(r[0] for r in proposal if r[0])==vehicles,'incorrect alternative plan')
        try:cost=total(proposal)
        except ValueError:continue
        add=[r for r in leftovers if len(r)>2 and r not in known]
        if len(accepted)+len(other)+1+len(add)>budget:continue
        known.update(add)
        known.add(candidate)
        accepted.append(candidate)
        other.extend(add)
        better+=cost<baseline-1.e-8
        if cost<best-1.e-8:
            selected=proposal
            best=cost
    f.require(first+accepted+other==[tuple(r) for r in rows] and tried==int(expected['set_examined'])
              and better==int(expected['set_better']) and len(accepted)==int(expected['seed_extra'])
              and len(other)==int(expected['set_extra']),'whole repair mismatch')
    return selected if int(expected['sets'])==2 else first


def basis_trace(folder,expected,initial,logged,starts,cust,depot,positive=None):
    path=folder/'basis25.txt'
    f.require(path.exists()==bool(int(expected.get('set_basis',0))),'missing basis witness')
    if not path.exists():return
    k=int(expected['seed_base'])
    strategy=int(expected['strategy'])
    chosen=[tuple(map(int,line.split())) for line in path.read_text('ascii').splitlines()]
    plan=[tuple(r) for r in initial[:k]]
    offered=[(int(z['start']),*map(int,z['seq'].split('.'))) for z in logged]
    cap=min(160,int(expected['batch'])*len(cust)+4) if int(expected['batch']) else 0
    edits=[r for r in offered if r not in set(plan)][:cap]
    if int(expected.get('sets',0)):f.require(strategy==2,'unexpected basis ranking')
    else:f.require([tuple(t) for t in initial[k:]]==edits,'incorrect seed ranking')
    positions={j:i for i,j in enumerate([*cust,*(-v for v in starts if v)])}
    if positive is not None:
        plan=positive
        k=len(plan)
    f.require(len(chosen)==len(positions) and chosen[:k]==plan,'wrong positive plan')
    # Check trace using integer parity on a fresh row ordering. A square
    # 0/1 matrix with odd determinant is also nonsingular over the reals.
    basis={}
    def insert(r):
        vehicle,*q=r
        f.require(len(q)==len(set(q)) and vehicle in starts,'invalid basis route')
        f.visit(starts[vehicle],q,cust,depot)
        word=sum(1<<positions[j] for j in q)
        if vehicle:word|=1<<positions[-vehicle]
        while word:
            p=word.bit_length()-1
            if p not in basis:
                basis[p]=word
                return True
            word^=basis[p]
        return False
    for r in plan:f.require(insert(r),'dependent plan')
    extras=[r for r in edits if strategy>=3 and insert(r)]
    f.require(len(extras)==int(expected['basis_edits']) and chosen[k:k+len(extras)]==extras,
              'mismatched prioritized basis edits')
    for r in chosen[k+len(extras):]:
        f.require(len(r)<=2 and insert(r),'invalid native completion')
    f.require(len(basis)==len(positions),'insufficient rank')


def gain_trace(folder,expected,keys,logged,starts,cust):
    """Independently reconstruct the full set of eligible repairs for each LP."""
    import math
    price_path=folder/'prices25.csv'
    f.require(price_path.exists()==bool(int(expected.get('gain',0))),'unexpected price trace')
    if not price_path.exists():return
    n=len(cust)
    cap=min(160,int(expected['batch'])*n+4)
    weights={(int(t['start']),tuple(map(int,t['seq'].split('.')))):float(t['value']) for t in logged}
    prices=collections.defaultdict(dict)
    for t in f.rows(price_path):
        rd=int(t['round'])
        j=int(t['row'])
        f.require(t['stage']==expected['stage'] and 1<=rd<=int(expected['calls']) and j not in prices[rd],
                  'wrong price snapshot')
        prices[rd][j]=float(t['dual'])
    reqrows=set(cust)|{-k for k in starts if k}
    chosen=collections.defaultdict(set)
    for t in f.rows(folder/'offered25.csv'):
        chosen[int(t['round'])].add((int(t['start']),tuple(map(int,t['seq'].split('.')))))
    f.require(chosen.keys()<=prices.keys(),'missing ranked round')
    shared=set()
    contests=eligible=0
    for rd,y in sorted(prices.items()):
        f.require(y.keys()==reqrows and all(math.isfinite(v) for v in y.values()),'incomplete raw dual')
        val={}
        for r,cost in keys.items():
            k,q=r
            rc=cost-y.get(-k,0.)-math.fsum(y[t] for t in q)
            if rc>=-1.e-5 or r in shared:continue
            val[r]=weights[r]+math.log(-rc) if expected['mode']=='net' else -rc
        eligible+=len(val)
        contests+=len(val)>cap
        yes=chosen[rd]
        f.require(yes<=val.keys() and len(yes)==min(cap,len(val)),'incorrect set of negative repairs')
        if yes and len(yes)<len(val):
            low=min(val[t] for t in yes)
            high=max(val[t] for t in val.keys()-yes)
            f.require(high<=low+1.e-7*max(1.,abs(low)),'wrong weighted shortlist')
        shared.update(yes)
    f.require(eligible==int(expected['eligible_gain']) and contests==int(expected['contests']),
              'wrong opportunity count')


def transfer_trace(folder,expected,logged,plan,x,starts,cust,depot,keys,joint):
    """Replay the best single extra stop with the current prices and f.visit."""
    path=folder/'moved25.csv'
    if not path.is_file():
        f.require(not (folder/'moveprices25.csv').exists(),'orphan insertion prices')
        return
    limit=min(160,int(expected['batch'])*len(cust)+4)
    donors={v for _,seq in plan for v in seq}
    f.require(donors==set(cust)-{x},'unknown or committed donor')
    def key(r):
        return int(r['start']),tuple(map(int,r['seq'].split('.')))
    by=collections.defaultdict(dict)
    for a in f.rows(folder/'moveprices25.csv'):
        rd=int(a['round'])
        i=int(a['row'])
        f.require(a['stage']==expected['stage'] and 2<=rd<=int(expected['calls']) and i not in by[rd],
                  'wrong transfer price snapshot')
        by[rd][i]=float(a['dual'])
    if logged:f.require(set(by)==set(range(2,int(expected['calls'])+1)),'missing transfer prices')
    actual=collections.defaultdict(list)
    used=set()
    for a in f.rows(path):
        rd,j,v=map(int,(a['round'],a['rank'],a['moved']))
        f.require(0<=j<min(limit,len(logged)) and (rd,j) not in used and rd in by,'illegal parent')
        used.add((rd,j))
        k,q=key(a)
        u,old=key(logged[j])
        f.require(a['stage']==expected['stage'] and k==u and v in donors and v not in old and
                  q.count(v)==1 and tuple(i for i in q if i!=v)==old and (k,q) not in joint,
                  'untraceable transfer')
        joint[k,q]=rd
        keys[k,q]=f.visit(starts[k],q,cust,depot)[0]
    f.require(len(used)==int(expected['derived']),'transfers missing')
    have=set()
    first=folder/'initial25.txt'
    if first.exists():
        for line in first.read_text('ascii').splitlines():
            k,*q=map(int,line.split())
            have.add((k,tuple(q)))
    for a in f.rows(folder/'offered25.csv'):
        rd=int(a['round'])
        if rd==1:have.add(key(a))
        else:actual[rd].append(key(a))
    for rd,y in sorted(by.items()):
        f.require(set(y)==set(cust)|{-k for k in starts if k},'incomplete transfer prices')
        it=iter(actual[rd])
        count=0
        for j,a in enumerate(logged):
            if count==limit:break
            k,q=key(a)
            def feasible():
                yield q,keys[k,q]
                if j<limit:
                    for pos in range(len(q)+1):
                        for v in sorted(donors-set(q)):
                            child=q[:pos]+(v,)+q[pos:]
                            try:cost=f.visit(starts[k],child,cust,depot)[0]
                            except ValueError as e:
                                if 'Route infeasible' not in str(e):raise
                                continue
                            yield child,cost
            negative={}
            for child,c in feasible():
                if (k,child) in have:continue
                rc=c-y.get(-k,0.)-sum(y[v]for v in child)
                if rc<-1.e-5:negative[k,child]=rc
            if not negative:continue
            picked=next(it,None)
            f.require(picked in negative and negative[picked]<=min(negative.values())+1.e-6,
                      'did not take best priced transfer')
            have.add(picked)
            count+=1
        f.require(next(it,None) is None,'unexpected transfer')


def batch_trace(folder,expected,keys,logged,starts,cust):
    """Check the native batch, each root price and the repaired shortlist."""
    mode=int(expected.get('inline',0))
    summaries=folder/'inloop25.csv'
    f.require(summaries.is_file()==bool(mode),'wrong integration trace')
    if not mode:return
    def event(row):
        f.require(row['stage']==expected['stage'],'wrong stage')
        return int(row['round'])
    def key(row):
        seq=tuple(map(int,row['seq'].split('.'))) if row['seq'] else ()
        return int(row['start']),seq
    prices=collections.defaultdict(dict)
    existing=collections.defaultdict(set)
    offered=collections.defaultdict(list)
    for row in f.rows(folder/'loopprices25.csv'):
        dy=prices[event(row)]
        idx=int(row['row'])
        f.require(idx not in dy,'duplicate row price')
        dy[idx]=float(row['dual'])
    for row in f.rows(folder/'native25.csv'):
        existing[event(row)].add(key(row))
    for row in f.rows(folder/'offered25.csv'):
        offered[event(row)].append(key(row))
    have=set()
    seed=folder/'initial25.txt'
    if seed.exists():
        for text in seed.read_text('ascii').splitlines():
            k,*q=map(int,text.split())
            have.add((k,tuple(q)))
    limit=min(160,int(expected['batch'])*len(cust)+4)
    events=f.rows(summaries)
    f.require(len(events)==int(expected['inline_rounds']) and
              sum(int(a['boxed']) for a in events)==int(expected['box_rounds']),'incomplete native calls')
    sequence=[event(row) for row in events]
    first=1+int(int(expected['seed_base'])>0)
    f.require(sequence==list(range(first,int(expected['calls'])+1)) and
              set(sequence)==prices.keys() and offered.keys()<=prices.keys() and
              existing.keys()<=prices.keys(),'wrong pricing calls')
    for row in events:
        rd=event(row)
        y=prices[rd]
        f.require(set(y)==set(cust)|{-k for k in starts if k} and row['level'] in ('0','1')
                  and row['boxed'] in ('0','1'),'wrong pricing context')
        f.require(len(existing[rd])==int(row['native']) and (mode==2 or not existing[rd]),
                  'wrong co-submission')
        have.update(existing[rd])
        eligible=[]
        for a in logged:
            r=key(a)
            if r in have:continue
            k,q=r
            rc=keys[r]-sum(y[v]for v in q)-y.get(-k,0.)
            if rc<-1.e-5:eligible.append(r)
            if len(eligible)==limit:break
        f.require(eligible==offered[rd] and len(eligible)==int(row['sent']),'unexpected integrated order')
        have.update(eligible)


def audit(path,folder,expected):
    plan,x,starts,cust,depot=projected(path)
    old,np=parents(path)
    logged=f.rows(folder/'variants25.csv')
    if not np:f.require(not logged,'missing pool')
    keys={}
    for t in logged:
        i=int(t['mother'])
        f.require(0<=i<len(old),'invented template')
        seq=tuple(map(int,t['seq'].split('.')))
        start=int(t['start'])
        f.require(start in starts and len(set(seq))==len(seq)>=2,'invalid edited route')
        core=[j for j in old[i] if j in cust and j!=x]
        remaining=iter(core)
        retain=[j for j in seq if j!=x]
        f.require(retain and all(j in remaining for j in retain),'lost ordering or original customer')
        if int(t.get('released',0)):
            v=int(t['released'])
            unique=list(dict.fromkeys(core))
            f.require(v in unique and x in seq and v not in seq,'fabricated release')
            suffix=unique[unique.index(retain[0]):]
            f.require(retain==[j for j in suffix if j!=v],'altered multiple stops')
        length=f.visit(starts[start],seq,cust,depot)[0]
        f.close(length,t['cost'])
        key=start,seq
        f.require(key not in keys,'duplicate template')
        keys[key]=length
    gain_trace(folder,expected,keys,logged,starts,cust)
    batch_trace(folder,expected,keys,logged,starts,cust)
    direct=set(keys)
    joint={}
    transfer_trace(folder,expected,logged,plan,x,starts,cust,depot,keys,joint)
    pathjoin=folder/'joined25.csv'
    if pathjoin.exists():
        for a in f.rows(pathjoin):
            u,v=int(a['left']),int(a['right'])
            budget=min(160,int(expected['batch'])*len(cust)+4)
            f.require(0<=u<min(len(logged),budget) and 0<=v<min(len(logged),budget),'not shortlisted')
            l,r=logged[u],logged[v]
            f.require(l['mother']!=r['mother'] and a['start']==l['start'],'pair provenance')
            n,m=int(a['cut']),int(a['suffix'])
            before=list(map(int,l['seq'].split('.')))
            after=list(map(int,r['seq'].split('.')))
            f.require(1<=n<=len(before) and 1<=m<=len(after),'invalid split')
            if int(a['reverse']):after=after[::-1]
            prefix,suffix=before[:n],after[-m:]
            q=tuple(prefix+([x]if int(a['via'])else [])+suffix)
            f.require(set(prefix)-{x} and set(suffix)-{x} and len(set(q)-{x})>=3 and
                      len(q)==len(set(q)) and q==tuple(map(int,a['seq'].split('.'))),'wrong splice')
            k=int(a['start']),q
            f.require(k not in joint and int(a['round'])>=2,'duplicate / premature join')
            joint[k]=int(a['round'])
            keys[k]=f.visit(starts[k[0]],q,cust,depot)[0]
        f.require(len(joint)==int(expected['joined']),'missing join')
        for field,tag in [('reverse','flipped'),('via','bridge')]:
            f.require(sum(int(a[field]) for a in f.rows(pathjoin))==int(expected[tag]),'witness count')
    skipped=folder/'skipped25.csv'
    if skipped.exists():
        f.require(not joint and not pathjoin.exists(),'cannot mix decoders')
        budget=min(160,int(expected['batch'])*len(cust)+4)
        used=set()
        for a in f.rows(skipped):
            i=int(a['rank'])
            rd=int(a['round'])
            f.require(0<=i<min(len(logged),budget) and (rd,i) not in used,'unknown/duplicate subsequence parent')
            used.add((rd,i))
            src=logged[i]
            keep=tuple(map(int,a['seq'].split('.')))
            old_order=iter(map(int,src['seq'].split('.')))
            f.require(src['start']==a['start'] and keep and all(j in old_order for j in keep),
                      'subsequence changed vehicle or visit order')
            k=int(a['start']),keep
            f.require(k not in joint and 2<=rd<=int(expected['calls']),'subsequence round')
            joint[k]=rd
            keys[k]=f.visit(starts[k[0]],keep,cust,depot)[0]
        f.require(len(joint)==int(expected['derived']),'untraceable subsequence')
    sent=set()
    byprice=collections.defaultdict(dict)
    submitted=set()
    pick=int(expected.get('pick',0))
    def family(q):return tuple(i for i in q if i!=x)
    if pick:
        f.require(len({family(q)for k,q in direct})==int(expected['groups']),'surviving orders')
    for r in f.rows(folder/'offered25.csv'):
        k=int(r['start']),tuple(map(int,r['seq'].split('.')))
        f.require(k in keys and k not in sent,'unknown or duplicate')
        if k in joint:f.require(joint[k]==int(r['round']),'wrong join round')
        if pick:
            ticket=(int(r['round']),family(k[1]))
            f.require(ticket not in submitted,'conflicting variants in one round')
            submitted.add(ticket)
        sent.add(k)
        y=byprice[int(r['round'])]
        v=float(r['vehicle'])
        if k[0]==0:f.close(v,0.)
        f.close(v,y.setdefault(-k[0],v))
        d=list(map(float,r['prices'].split('|')))
        for i,q in zip(k[1],d,strict=True):f.close(q,y.setdefault(i,q))
        reduced=keys[k]-v-sum(d)
        f.close(reduced,r['rc']);f.require(reduced<-1.e-5,'not negative')
    f.require(len(sent)==int(expected['offered']) and joint.keys()<=sent and len(direct)==int(expected['kept']),'accounting')
    initial=folder/'initial25.txt'
    count=int(expected.get('seed_base',0))
    f.require(initial.is_file()==bool(count),'missing initial routes')
    if 'starter_tag' in expected:
        def diagnostic(routes):
            n=0
            for when,route in sorted(routes):
                for value in [when+1,route[0],len(route)-1,*route[1:]]:
                    n=((n^value)*1099511628211)&((1<<64)-1)
            return n
        head=[(0,list(map(int,line.split()))) for line in initial.read_text('ascii').splitlines()] if count else []
        tail=[(int(t['round']),[int(t['start']),*map(int,t['seq'].split('.'))])
              for t in f.rows(folder/'offered25.csv')]
        f.require(diagnostic(head)==int(expected['starter_tag']),'initial submissions changed')
        f.require(diagnostic(tail)==int(expected['quote_tag']),'priced submissions changed')
    if not count:f.require(not (folder/'basis25.txt').exists(),'orphan basis')
    if count:
        from witness25 import insertion
        rows=[list(map(int,r.split()))for r in initial.read_text('ascii').splitlines()]
        positive=None
        end=count+int(expected['seed_extra'])
        numplan=int(expected.get('plan_size',0))
        paired=int(expected.get('set_extra',0))
        if int(expected.get('sets',0)):positive=sets_trace(rows,expected,x,logged,starts,cust,depot)
        basis_trace(folder,expected,rows,logged,starts,cust,depot,positive)
        f.require(len(rows)==end+int(expected.get('family_size',0))+numplan+paired,'wrong initial count')
        if int(expected.get('plan_drop',0))==2:
            limit=min(160,int(expected['batch'])*len(cust)+4)
            originals={tuple(a)for a in rows[:count]}
            taken=set(originals)
            released=set()
            chosen=[]
            mothers=[(int(t['start']),*map(int,t['seq'].split('.'))) for t in logged]
            alternatives=0
            for parent in mothers:
                k,*seq=parent
                if len(seq)<3:continue
                for j,i in enumerate(seq):
                    q=seq[:j]+seq[j+1:]
                    trial=(k,*q)
                    if i in released or trial in taken or len(chosen)>=limit:continue
                    try:f.visit(starts[k],q,cust,depot)
                    except ValueError:continue
                    chosen.append(list(trial))
                    taken.add(trial)
                    released.add(i)
                    alternatives+=parent not in originals
            f.require(alternatives==int(expected['alt_parent']),'wrong alternate parent count')
            f.require(len(chosen)==numplan and chosen==rows[end:],'wrong nominated children')
            other=[list(a)for a in mothers if a not in taken][:limit-numplan]
            f.require(other==rows[count:end],'wrong ordered edits after nomination')
        elif int(expected.get('plan_drop',0)):
            want=[]
            for k,*seq in rows[:count]:
                if len(seq)<3:continue
                for j in range(len(seq)):
                    q=seq[:j]+seq[j+1:]
                    try:f.visit(starts[k],q,cust,depot)
                    except ValueError:continue
                    if [k]+q not in rows[:count] and [k]+q not in want:want.append([k]+q)
            if int(expected['batch']):want=want[:min(160,int(expected['batch'])*len(cust)+4)]
            f.require(len(want)==numplan and want==rows[end:],'wrong order or missing plan neighbors')
        else:f.require(not numplan,'unexpected plan neighbors')
        f.require(sorted(r[0]for r in rows[:count] if r[0])==sorted(set(starts)-{0}) and
                  sorted(j for r in rows[:count] for j in r[1:])==sorted(cust) and
                  all(r[0]or len(r)>1 for r in rows),'initial cover')
        f.close(sum(f.visit(starts[k],q,cust,depot)[0] for k,*q in rows[:count]),insertion(path)[1])
        extra={(k,tuple(q))for k,*q in rows[count:end]}
        if pick:
            chosen=[]
            previous={tuple(q)for q in rows[:count]}
            used=set()
            cap=min(160,int(expected['batch'])*len(cust)+4)
            for t in logged:
                q=list(map(int,t['seq'].split('.')))
                r=[int(t['start']),*q]
                if tuple(r) in previous or family(q) in used:continue
                chosen.append(r);used.add(family(q))
                if len(chosen)==cap:break
            f.require(rows[count:end]==chosen,'wrong family choices for initial master')
        dropped=set()
        for k,*q in rows[end:len(rows)-numplan-paired]:
            f.require(len(q)>=2 and len(set(q))==len(q),'invalid derived column')
            f.visit(starts[k],q,cust,depot)
            matches={j for i,t in extra if i==k and len(t)==len(q)+1 for j in t if j!=x and
                     [u for u in t if u!=j]==q}
            # Different mothers can yield the same child. Check the exact
            # greedy witness separately when regenerating the whole order.
            f.require(matches,'derived route is not a single deletion')
            dropped.update(matches)
        f.require(len(dropped)>=len(rows)-end-numplan-paired,'insufficient distinct deletion witnesses')
        full={(k,tuple(q))for k,*q in rows}
        f.require(len(full)==len(rows) and extra<=direct and not sent.intersection(full),
                  'startup provenance/duplicate')
    witness=folder/'witness25.txt'
    f.require(witness.is_file()==bool(int(expected.get('confirmed','0'))),'missing plan witness')
    if witness.is_file():
        from witness25 import insertion
        rows=[list(map(int,r.split()))for r in witness.read_text('ascii').splitlines()]
        f.require(sorted(r[0]for r in rows if r[0])==sorted(set(starts)-{0}) and
                sorted(j for r in rows for j in r[1:])==sorted(cust) and all(r[0]or len(r)>1 for r in rows),
                'physical witness coverage')
        total=sum(f.visit(starts[k],q,cust,depot)[0] for k,*q in rows)
        f.close(total,expected['cover_cost'])
        f.close(insertion(path)[1],expected['insert_cost'])
        if int(expected['best_edit'])>0:
            if int(expected.get('chain_mode',0)):
                i=int(expected['best_edit'])-1
                src=logged[i]
                key=int(src['start']),tuple(map(int,src['seq'].split('.')))
                f.require(x in key[1] and key in {(k,tuple(q))for k,*q in rows},'untraceable chain anchor')
            else:f.require(any(x in q and (k,tuple(q)) in sent for k,*q in rows),'no anchored negative route')

class Test25(unittest.TestCase):
    def test_frozen(self):
        a=builder.build20.render();b=render()
        prefix='x/frozen/application/dvrp/src/'
        bp=prefix+'branch_and_price/src/bp_controller.cpp'
        plain=a[bp].replace(b'\r\n',b'\n')
        final=b'    result.seconds=elapsed();'
        self.assertEqual(plain.count(final),1)
        self.assertEqual(b[bp],plain.replace(final,b'    MemoryExperiment::Edit25::finishStage();\n'+final))
        self.assertEqual({k for k in a if a[k]!=b[k]},
              {bp,'x/logic.hpp','x/ports.hpp',prefix+'column_generation/src/root_cg_controller.cpp',
               prefix+'node/include/rmp_controller.hpp',prefix+'node/src/rmp_controller.cpp',
               prefix+'pricing/include/pricing_internal.hpp',prefix+'pricing/src/labeling_common.cpp'})
        self.assertEqual(set(b)-set(a),{'edit25.inc','policy25.inc','join25.inc','chain25.inc','subsequence25.inc','span25.inc','transfer25.inc','inloop25.inc'})
    def test_roundoff_recheck(self):
        import math
        a=render()['x/frozen/application/dvrp/src/pricing/src/labeling_common.cpp'].decode()
        self.assertIn('budget.options.level!=PricingLevel::Exact &&\n           std::isfinite(expectedRc)',a)
        self.assertIn('std::abs(center-RC_TOLERANCE)>bound',a)
        def guard(terms,label,original):
            bound=min(1.e-6,4.*sys.float_info.epsilon*sum(map(abs,terms)))
            central=math.fsum(terms)
            return (min(terms)<=-1.e8 and max(terms)>=1.e8 and
                    max(abs(central-label),abs(central-original))<=bound and
                    abs(central+1.e-5)>bound and (label<-1.e-5)==(original<-1.e-5))
        terms=[617.3,-1033.6749999761578,433.47499999999934,-19.699999999999818,1.e9,-1.e9]
        label=(999999127.1250001-999999720.2625)+590.5374999999999
        original=617.3-619.89999997615826+1.e9-1.e9
        self.assertNotAlmostEqual(label,original,places=8)
        self.assertTrue(guard(terms,label,original))
        self.assertFalse(guard(terms,label+2.e-6,original))
        self.assertFalse(guard([-1.01e-5,1.e9,-1.e9],-1.01e-5,-1.01e-5))
        self.assertFalse(guard(terms[:-2],label,original))

    def test_flags(self):
        import run25
        self.assertEqual(run25.flags('R0b4p4H')['HP_COMPLETE25'],'H')
        self.assertEqual(run25.flags('R5b4p4TMV')['HP_HANDOFF25'],'V')
        for j,name in enumerate(('primal','units','phase','basis'),1):
            self.assertEqual(run25.flags('R5b2p4TMVx-'+name)['HP_START25'], str(j))
        with self.assertRaises(ValueError):run25.flags('R5b2p4TVx-basis')
        with self.assertRaises(ValueError):run25.flags('R5b2p4TMN-basis')
        self.assertEqual(run25.flags('R5b4p4TVx-gain')['HP_HANDOFF25'],'Vx')
        with self.assertRaises(ValueError):run25.flags('R0b4p4TVx')
        self.assertEqual(run25.flags('R0b4p4TV')['HP_HANDOFF25'],'V')
        self.assertEqual(run25.flags('R0b4p4TV-gain')['HP_GAIN25'],'1')
        with self.assertRaises(ValueError):run25.flags('R0b4p4TMV-gain')
        with self.assertRaises(ValueError):run25.flags('R5b4p4VT-gain')
        with self.assertRaises(ValueError):run25.flags('R0b4p4TV-fixed')
        with self.assertRaises(ValueError):run25.flags('R5b4p4TMDV')
        self.assertEqual(run25.flags('R0b2p4HTMDR')['HP_EVENT25'],'1')
        self.assertNotIn('HP_EVENT25',run25.flags('R0b4p4TH'))
        self.assertEqual(run25.flags('R0b2p4TMIDR')['HP_SPAN25'],'2')
        self.assertEqual(run25.flags('R0b0p1MD')['HP_PLAN_DROP25'],'1')
        self.assertEqual(run25.flags('R0b2p4TMNR')['HP_PLAN_DROP25'],'2')
        with self.assertRaises(ValueError):run25.flags('R0b0p1MN')
        with self.assertRaises(ValueError):run25.flags('R0b2p4TMIN')
        self.assertEqual(run25.flags('R0b2p4T-along')['HP_LOOP25'],'2')
        self.assertEqual(run25.flags('R0b2p4TM-firstbase')['HP_LOOP25'],'1')
        self.assertEqual(run25.flags('R0b2p4TMO-alongbase')['HP_HANDOFF25'],'O')
        with self.assertRaises(ValueError):run25.flags('R0b2p4TMO-along')
        for k in ('R5b4p4T-first','R0b2p1TM-first','R0b2p4TV-along','R0b1p4T-firstbase'):
            with self.assertRaises(ValueError):run25.flags(k)
        self.assertEqual(run25.flags('R0b2p4TMV-move')['HP_MOVE25'],'1')
        self.assertEqual(run25.flags('R0b2p4TMV-movebase')['HP_START25'],'2')
        for item in ('R0b2p4TV-movebase','R5b2p4TM-move','R0b4p1T-move','R0b4p4-move'):
            with self.assertRaises(ValueError):run25.flags(item)
        self.assertEqual(run25.flags('R0b2p4TMV-sets')['HP_SETS25'],'1')
        self.assertEqual(run25.flags('R0b2p4TMV-warmsets')['HP_START25'],'2')
        with self.assertRaises(ValueError):run25.flags('R5b2p4TMV-sets')
        with self.assertRaises(ValueError):run25.flags('R0b2p4TV-sets')
        self.assertNotIn('HP_SPAN25',run25.flags('R0b0p1I'))
        with self.assertRaises(ValueError):run25.flags('R0b2p4TBAD')
        with self.assertRaises(ValueError):run25.flags('R0b2p4TMYD')
        self.assertEqual(run25.flags('R5b4p4T-one')['HP_PICK25'],'1')
        self.assertEqual(run25.flags('R0b2p4TMR-fixed')['HP_PICK25'],'2')
        with self.assertRaises(ValueError):run25.flags('R5b4p4VT-one')
        with self.assertRaises(ValueError):run25.flags('R5b4p4-one')

    def test_real_input(self):
        p=pr.ROOT/'build/hp22-night/inputs/rc107_r16_55.dat'
        if not p.exists():self.skipTest('missing trace')
        plan,x,*_=projected(p)
        seq,n=parents(p)
        self.assertEqual(x,28)
        self.assertTrue(all(x not in q for q in seq))
        self.assertGreater(n,0)
if __name__=='__main__':unittest.main()
