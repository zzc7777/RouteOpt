"""No CPLEX dependency. Run with python -B -m unittest discover -s <trace> -p test_root_audit.py."""
from collections import Counter
from dataclasses import replace
from fractions import Fraction as F
from itertools import combinations
import json
from pathlib import Path
import random
from tempfile import TemporaryDirectory
import unittest

from audit_library import MIXED, ORDINARY, Scanner, make_row, plans, scan
from audit_pool import FixedPool, basis_solution, entries, memory, repair
from audit_pricing import Pricing, correction, extend, reduced
from audit_snapshot import Point, Route, Row, rational
from audit_triples import dense_triples, triple_rows
from audit_witness import verify
from compare_stages import verify_options
from summarize_stages import pricing_groups
from run_trace import run as run_trace
from summarize_stages import pair, verify_selections


def example(seed):
    # IDs of vehicles deliberately overlap IDs of customers. Each customer
    # occurs exactly three times across the pool of weight-1/3 columns.
    rng = random.Random(seed)
    customers,starts = (1,3,5,7,11),(3,5,9)
    tokens = list(customers)*3
    rng.shuffle(tokens)
    paths = [[] for _ in range(10)]
    for i in tokens:
        paths[rng.randrange(7)].append(i)
    routes = [Route(k,tuple(seq),1) for k,seq in zip(starts*3,paths)]
    routes += [Route(k,(i,),10) for k,i in zip(starts,customers)]
    routes += [Route(0,customers[3:],10)]
    return Point(customers,starts,tuple(routes),(F(1,3),)*9+(F(0),)*4,(0,)*9+(1,)*4)


def brute(row,r):
    # Direct definition, no state, zero-weight correction or binary shortcut.
    a = sum(w*r.path.count(i) for i,w in zip(row.c,row.w))
    return (a + sum(w for k,w in zip(row.d,row.w[len(row.c):]) if r.start==k))//row.q


class AuditTests(unittest.TestCase):
    def test_dense_coverage(self):
        starts = {0, 17, 42}
        routes = [(Route(0,(1,2,3),0),2/3)] + [(Route(17,(i,),0),1/3) for i in (1,2,3)]
        routes.append((Route(42,(),0),1.))
        def count(n):
            return dense_triples(n, starts, [(r,x,Counter(r.path)) for r,x in routes], 1e-6)
        self.assertEqual(count(3),(1,8,1,1))
        self.assertEqual(count(2),(0,0,0,0))
        routes.extend([(Route(17,(1,2,1,4),0),0.25), (Route(0,(4,3,4),0),-0.025)])
        scores = []
        for c in combinations(range(1,5),3):
            rows = [Row(c,(k,),3,tuple(1+int(i==h) for i in range(4)))
                    for k in (17,42) for h in range(4)]
            scores.append(sum(sum(brute(row,r)*x for r,x in routes) > 1+1e-6 for row in rows))
        self.assertEqual(count(4),(4,32,sum(v>0 for v in scores),sum(scores)))

    def test_winner_identities(self):
        cols = [(Route(0,(1,2,3),0),2/3)] + [(Route(17,(i,),0),1/3) for i in (1,2,3)]
        cols.append((Route(42,(),0),1.))
        support = [(r,x,Counter(r.path)) for r,x in cols]
        def check(winners):
            return dense_triples(4, {0,17,42}, support, 1e-6, winners)
        best = (17,(1,1,1,2),2/3)
        self.assertEqual(check({(1,2,3):best}),(4,32,1,1))
        for wrong in ({}, {(1,2,4):best}, {(1,2,3):best,(1,2,4):best},
                      {(1,2,3):(42,best[1],2/3)}, {(1,2,3):(17,(2,1,1,1),2/3)},
                      {(1,2,3):(17,best[1],.5)}):
            with self.assertRaises(ValueError):
                check(wrong)

    def test_selection_certificate(self):
        trace = """ROUND n=4 pool=4 active=0 quota=1 selected=1 status=0
COL start=0 x=0.6666666666666666 path=[1,2,3]
COL start=17 x=0.3333333333333333 path=[4,1]
COL start=17 x=0.3333333333333333 path=[2]
COL start=17 x=0.3333333333333333 path=[3]
PICK id=0 q=3 rhs=1 c=[1,2,3] w=[] v=0.666666666666667 k17=2 m0=[1,2,3] m17=[1,2,3,4]
"""
        with TemporaryDirectory() as tmp:
            path = Path(tmp)/'selected.txt'
            path.write_text(trace,encoding='utf8')
            counts = verify_selections(path,{0,17},1,1)
            self.assertEqual((counts['new_triples'],counts['column_checks']),(1,4))
            # No chosen rows are needed to assess all candidates. Include the last round.
            unselected = trace.split('PICK ')[0].replace('selected=1','selected=0')
            path.write_text(unselected*2,encoding='utf8')
            totals = verify_selections(path,{0,17},1,0,1e-6)
            self.assertEqual((totals['all_triples'],totals['all_definitions']),(8,32))
            for k,v in [('3,4]','3]'),('v=0.666666666666667','v=0.5'),('k17=2','k0=2'),
                        ('q=3','q=4'),('status=0','status=1')]:
                path.write_text(trace.replace(k,v),encoding='utf8')
                with self.assertRaises(ValueError):
                    verify_selections(path,{0,17},1,1)

    def test_sparse_conditional_extension(self):
        from itertools import permutations
        from audit_extensions import Extensions
        for seed in range(8):
            point = example(seed)
            cols = [(r,x,Counter(r.path)) for r,x in zip(point.routes,point.x) if x]
            for key,seq,x in [(5,(1,5,3,3),F(-1,10**8)),(3,(7,7,7,7,11),F(1,10**9))]:
                cols.append((Route(key,seq,1),x,Counter(seq)))
            ext = Extensions(point.customers,point.starts,cols,F(1,10**6))
            triple = (1,5,11)
            def value(row):
                return sum(brute(row,r)*x for r,x,a in cols)-row.rhs
            self.assertEqual(F(ext.best_three(triple),ext.unit),max(
                value(Row(triple,(start,),q,w)) for start in point.starts for q,w in plans(3,1)))
            for q,w in plans(3,2):
                two, one = ext.joint_maxima(triple,q,w)
                expected = min((-value(Row(triple,keys,q,w)),*keys) for keys in permutations(point.starts,2))
                self.assertEqual((-F(two[0],ext.unit),*two[1:]),expected)
                self.assertEqual(set(one),{3,7})
                for i,(gain,k) in one.items():
                    expected = min((-value(Row(triple+(i,),(s,),q,w)),s) for s in point.starts)
                    self.assertEqual((-F(gain,ext.unit),k),expected)

    def test_five_row_residual_cover(self):
        # Every simple degree-at-most-two support graph on five rows, with
        # no vehicle-vehicle edge. Complete all row sums with singletons.
        from audit_extensions import Extensions
        total = positive = 0
        for n in (3,4):
            c = tuple(range(1,n+1))
            starts = tuple(range(1,6-n))  # Numeric IDs overlap the customers.
            edges = [e for e in combinations(c+tuple(-k for k in starts),2) if e[0]>0]
            for mask in range(1<<len(edges)):
                active = [e for j,e in enumerate(edges) if mask & (1<<j)]
                degree = Counter(i for e in active for i in e)
                if max(degree.values(),default=0)>2:
                    continue
                patterns = list(active)
                for key in c+tuple(-k for k in starts):
                    patterns.extend([(key,)]*(2-degree[key]))
                cols = []
                for e in patterns:
                    path = tuple(i for i in e if i>0)
                    start = next((-i for i in e if i<0),0)
                    cols.append((Route(start,path,1),F(1,2),Counter(path)))
                ext = Extensions(c,starts,cols,F(1,10**6))
                if any(ext.screened(t) for t in combinations(c,3)):
                    continue
                eligible, upper = ext.residual(c)
                total += 1
                # Pair/singleton columns have coefficients at most one.
                scores = [sum(brute(Row(c,starts,q,w),r) for r,x,a in cols)-2*(sum(w)//q)
                          for q,w in plans(n,5-n)]
                self.assertEqual(max(0,F(max(scores),2)),max(0,F(upper,ext.unit)))
                if max(scores)>0:
                    self.assertTrue(eligible)
                    self.assertTrue(any(ext.residual_motifs(c,starts)))
                    positive += 1
        self.assertGreater(positive,0)
        self.assertGreater(total,positive)

    def test_residual_graph_structure(self):
        # Test the edge-cover equivalence for all admissible support graphs,
        # independently of the half-weight checks above.
        from audit_extensions import has_five_cycle
        for n in (3,4):
            c = tuple(range(1,n+1))
            starts = tuple(-i for i in range(1,6-n))
            rows = c+starts
            edges = [frozenset(e) for e in combinations(rows,2) if e[0]>0]
            for mask in range(1<<len(edges)):
                active = {e for j,e in enumerate(edges) if mask & (1<<j)}
                if any(all(frozenset(e) in active for e in combinations(t,2)) for t in combinations(c,3)):
                    continue
                objects = [{e for e in active if i in e} for i in rows]
                for i,j in combinations(c,2):
                    for k in starts:
                        triangle = {frozenset(e) for e in combinations((i,j,k),2)}
                        if triangle<=active:
                            objects.append(triangle)
                covered = any(a|b==active for a in objects for b in objects)
                self.assertEqual(covered,not has_five_cycle(rows,active))

    def test_residue_relation_across_supports(self):
        from audit_residues import BatchComparison, remainders
        small = Row((1,2),(17,),2,(1,1,1))
        big = Row((1,2,3),(17,42),2,(1,1,1,1,1))
        memory = {k:{1,2} for k in (0,17,42)}
        def col(k,p,x):
            return Route(k,p,0),x,Counter(p)
        pool = [col(0,(1,2),.5),col(17,(1,),.5),col(17,(2,),.5),col(42,(3,),1.)]
        def compare(first,second):
            batch = BatchComparison([(0,small,memory)], first, second, 1e-6)
            batch.classify(big)
            return batch.stats
        same = compare(pool,pool)
        self.assertEqual((same['residue_equal'],same['kept_limited'],same['old_limited']),(1,1,1))
        loss = [col(0,(1,4,2),.5),*pool[1:]]
        changed = compare(pool,loss)
        self.assertEqual((changed['broken_memory'],changed['old_full_only']),(1,1))
        self.assertEqual(compare(pool,[col(42,(1,),1.)])['broken_full'],1)
        self.assertEqual(compare(pool+[col(42,(),-.01)],pool)['residue_weaker'],1)
        self.assertEqual(compare(pool+[col(42,(1,),-.01)],pool)['residue_other'],1)
        # Nonzero signed weights are also part of the support test.
        repeat = Row((1,2,3),(17,),3,(2,1,1,1))
        support = [col(17,(1,1,4,1,2),1.)]
        self.assertEqual(remainders(repeat,support),((2,),2))
        self.assertEqual(remainders(repeat,support,{17:{1,2,3}}),((2,),2))
        with self.assertRaises(ValueError):
            compare(loss,pool)

    def test_minimal_memory_repair(self):
        from audit_residues import BatchComparison, repair_type
        row = Row((1,2),(17,),2,(1,1,1))
        memory = {k:{1,2} for k in (0,17,42)}
        def col(k,p,x):
            return Route(k,p,0),x,Counter(p)
        def diagnosis(support):
            full = list(row.coefficients(r for r,x,a in support))
            limited = list(row.coefficients((r for r,x,a in support),memory))
            return repair_type(row,memory,support,full,limited)
        # Customer 4 is shared by two lost columns but cannot also repair a gap at 5.
        self.assertEqual(diagnosis([col(0,(1,4,2),.5),col(0,(2,4,1),-.01)]),'single_entry')
        self.assertEqual(diagnosis([col(0,(1,4,5,2),.5)]),'multiple_entries')
        self.assertEqual(diagnosis([col(0,(1,4,2),.5),col(42,(1,4,2),.5)]),'multiple_starts')
        pool = [col(0,(1,2),.5),col(17,(1,),.5),col(17,(2,),.5)]
        changed = [col(0,(1,4,2),.5),*pool[1:]]
        for ident,expected in ((8,'one_update'),(0,'one_new'),(None,'one_absent')):
            batch = BatchComparison([(0,row,memory)],pool,changed,1e-6)
            batch.check_repairs([] if ident is None else [(ident,row,{**memory,0:{1,2,4}})])
            self.assertEqual(batch.stats[expected],1)
        shadow = Row((1,2,3),(17,42),2,(1,1,1,1,1))
        batch = BatchComparison([(0,row,memory)],pool,changed,1e-6)
        batch.check_repairs([(0,shadow,{k:{1,2,3,4} for k in memory})])
        self.assertEqual((batch.stats['one_distinct'],batch.stats['one_implied']),(1,1))
        self.assertEqual(memory[0],{1,2})

    def test_screening_guard(self):
        from audit_extensions import Extensions
        cols = [(Route(1,(),0),1.,Counter())]
        def accepted(k,path,x):
            it = cols+[(Route(k,path,0),x,Counter(path))]
            return Extensions((1,2,3),(1,),it,1e-6).screened((1,2,3))
        self.assertTrue(accepted(1,(),1e-6))
        self.assertTrue(accepted(0,(1,1),1e-12))
        self.assertTrue(accepted(0,(1,),1.+1e-6))
        self.assertFalse(accepted(1,(1,2,2),-1e-8))
        self.assertFalse(accepted(0,(1,2),.5))

    def test_previous_projection(self):
        from audit_transitions import reach, transition, best_projection, score
        groups = dict(S={(1,2)}, I={(1,2,3)}, T={(1,2,4)}, F={(1,2,3,5)})
        self.assertEqual(reach((3,4,5),groups),'seed')
        self.assertEqual(reach((1,2,4,5),groups),'middle')
        self.assertEqual(reach((1,2,3,4),groups),'final')
        self.assertEqual(reach((1,2,4),groups),'visited')
        self.assertEqual(reach((1,2,3,5),groups),'visited')
        cols = [(0,(1,2,3),2/3)]+[(5,(i,),1/3) for i in range(1,4)]
        support = [(Route(k,p,0),x,Counter(p)) for k,p,x in cols]
        win = Row((1,2,3),(5,),3,(1,1,1,2))
        lost = Row((1,2,3),(5,),3,(2,1,1,1))
        v, projection = score(win,support)
        self.assertEqual(best_projection(win,support,[5],projection,v),'unique')
        self.assertEqual(best_projection(lost,support,[5],score(lost,support)[1],0.),'lower')
        memory = {0:set(win.c),5:set(win.c)}
        after = ({},[],[(0,win,memory),(7,lost,memory)])
        seen = transition(({},support,[(0,win,memory)]),after,groups,[5],1e-6,2)
        self.assertEqual((seen['below'],seen['overlap'],seen['novel'],seen['updates']),(1,1,0,1))
        unseen = transition(({},support,[]),after,groups,[5],1e-6,2)
        self.assertEqual((unseen['novel'],unseen['distinct'],unseen['bases31']),(1,1,1))

    def test_memory_equivalence(self):
        from compare_memory import compare
        row = dict(case='r1',stage=2,updates=96,upper=10.,audit_rounds=1,audit_picks=1,
                   labels=100,root_memory_calls=17,run='a',log_sha256='left')
        new = dict(row, root_memory_calls=9, run='b', log_sha256='right')
        def record(r, trace='same'):
            return {('r1',2):(r,('state',),{'mixed_search':'triples'},trace)}
        pair, = compare(record(row),record(new))
        self.assertEqual(pair['saved'],8)
        for other in ({},record(new,'changed'),record(dict(new,labels=99)),
                      record(dict(new,root_memory_calls=18))):
            with self.assertRaises(ValueError):
                list(compare(record(row),other))

    def test_complete_only(self):
        def record(case,arm,quota,upper=20.):
            return dict(case=case,stage=1,arm=arm,updates=quota,upper=upper),case,(arm,quota)
        first = [record('a','lm',0),record('a','beam',24),record('a','triples',24)]
        self.assertEqual([r['arm'] for r in pair(first[:2])], ['lm','beam'])
        with self.assertRaises(ValueError):
            pair(first[1:2])
        with self.assertRaises(ValueError):
            pair(first[:2] + [record('b','lm',0),record('b','triples',24)])
        second = [record('b',r['arm'],r['updates']) for r,_,_ in first]
        self.assertEqual(len(pair(first+second)),6)
        contrast = first[:2]+[record('a','triples',96)]
        self.assertEqual(len(pair(contrast,(24,96))),3)
        for incomplete in (contrast[:2],first,contrast+[record('a','beam',96)]):
            with self.assertRaises(ValueError):
                pair(incomplete,(24,96))
        for invalid in (first+second[1:], first+first, first[:2]+[record('a','triples',24,21.)],
                        first+second+ [record('b','beam',96),record('b','triples',96)],
                        first+second[:2]+[(second[2][0],'wrong',second[2][2])],
                        first+second[:2]+[(second[2][0],'b','wrong')]):
            with self.assertRaises(ValueError):
                pair(invalid)

    def test_retired_search_cannot_run(self):
        from compare_stages import solve
        with self.assertRaisesRegex(ValueError, 'only lm and beam'):
            solve(None,None,[],['triples'],24,10)

    def test_replay_mode_isolation(self):
        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for kind in ('selection','replay'):
                (directory/'trace_kind.txt').write_text(kind,encoding='ascii')
                with self.assertRaisesRegex(ValueError,'compare_stages'):
                    run_trace(directory,directory)

    def test_pricing_groups(self):
        text = """ROOT_WORK stage=1 work=initial light=2 heavy=0 exact=1
ROOT_WORK stage=1 work=cut_rank1 light=3 heavy=2 exact=4
ROOT_WORK stage=1 work=ng_recovery light=0 heavy=1 exact=0
BP_PROGRESS stage=1 node=0 light=5 heavy=3 exact=5
BP_PROGRESS stage=1 node=2 light=0 heavy=0 exact=1
"""
        stats = dict(nodes=2,light_calls=5,heavy_calls=3,exact_calls=6)
        with TemporaryDirectory() as tmp:
            path = Path(tmp)/'solve.log'
            path.write_text(text,encoding='utf8')
            group = pricing_groups(path,1,stats)
            self.assertEqual(group['root_cut_rank1_calls'],9)
            self.assertEqual((group['nonroot_calls'],group['root_other_calls']),(1,1))
            with self.assertRaises(ValueError):
                pricing_groups(path,1,{**stats,'exact_calls':5})
            path.write_text(text.replace('heavy=3','heavy=4'),encoding='utf8')
            with self.assertRaises(ValueError):
                pricing_groups(path,1,stats)

    def test_replay_options(self):
        config = dict(profile='"aligned"',initial_cuts='lm',search_cutoff='NA',resource_mode='full',
                      lm_scope='per-start',options_id='abc')
        state = ['STAGE_CUTS stage=2 options_id=abc']
        verify_options(config,state,'lm',24)
        config.update(mixed_r1c='true',mixed_only='true',mixed_selection='compact',mixed_updates='96')
        verify_options(config,state,'beam',96)
        with self.assertRaises(ValueError):
            verify_options(config,state,'triples',96)
        config['mixed_search'] = 'triples'
        verify_options(config,state,'triples',96)
        for change in (dict(options_id='bad'),dict(search_cutoff='640'),dict(mixed_updates='24')):
            with self.assertRaises(ValueError):
                verify_options({**config,**change},state,'triples',96)
    def test_templates(self):
        self.assertEqual([len(plans(*key)) for key in MIXED],[1,4,46,4,87,87])
        self.assertEqual([len(plans(*key)) for key in ORDINARY],[1,1,4,87])
        for key in MIXED+ORDINARY:
            self.assertEqual(len(plans(*key)),len(set(plans(*key))))

    def test_exact_scan_vs_direct_floor(self):
        p = example(42)
        scanner = Scanner(p)
        self.assertEqual(scanner.scale,3)
        for c,d in MIXED+ORDINARY:
            for B,X,Y in scanner.batches(c,d,7):
                for i,base in enumerate(B):
                    for j,plan in enumerate(plans(c,d)):
                        row = make_row(p,base,c,plan)
                        v = [brute(row,r) for r in p.routes]
                        self.assertEqual(X[i,j],sum(v[:9])-3*row.rhs)
                        self.assertEqual(Y[i,j],sum(v[9:])-row.rhs)

    def test_ng_sparse_matches_all_four_choices(self):
        for seed in range(20):
            p = example(seed)
            expected = {}
            for c in combinations(p.customers,3):
                for k in p.starts:
                    for h in range(4):
                        row = Row(c,(k,),3,tuple(1+int(i==h) for i in range(4)))
                        v = sum(brute(row,r) for r in p.routes[:9])-3
                        if v>0:
                            expected[row] = v
            found,den,_ = triple_rows(p)
            self.assertEqual(den,3)
            self.assertEqual(found,expected)

    def test_direct_return_and_threshold(self):
        r = Row((1,2),(1,),2,(1,1,1))
        routes = (Route(1,(1,),1),Route(1,(2,),1),Route(0,(1,2),1),
                  Route(2,(),1),Route(0,(2,),5))
        p = Point((1,2),(1,2),routes,(F(1,2),)*3+(F(1),F(0)),(1,0,0,1,1))
        self.assertEqual(p.violations(r),(F(1,2),0))
        self.assertEqual(list(r.coefficients([Route(1,(),1)])),[0])
        stats,best = scan(p,[(2,1)],{((1,2),1)},chunk=1)
        self.assertEqual(stats['2+1']['threshold'],1)
        self.assertEqual(list(best.values()),[F(1,2)])
        self.assertEqual(F(stats['2+1']['max_threshold']['threshold']),F(1,2)*p.mix())

    def test_unavailable_and_invalid_points(self):
        p = example(3)
        self.assertEqual(rational('0.00735294117647051'),F(1,136))
        for bad in (replace(p,x=(F(-1),)+p.x[1:]),replace(p,x=(F(0),)+p.x[1:]),
                    replace(p,starts=(3,9)),replace(p,y=(1,)*len(p.routes))):
            with self.assertRaises(ValueError):
                bad.verify()
        with self.assertRaises(ValueError):
            replace(p,x=p.y).mix()
        ext = Point((3,),(),(Route(0,(3,),1),Route(0,(3,),5)),(F(1),F(0)),(0,1))
        self.assertEqual(scan(ext,MIXED),({},{}))
        self.assertEqual(triple_rows(ext)[0],{})

    def test_memory_keeps_inherited_and_support(self):
        p = example(77)
        for q,w in plans(3,2):
            row = Row((1,3,5),(3,9),q,w)
            old = {k:{1,3,5,11} for k in (0,)+p.starts}
            original = {k:set(v) for k,v in old.items()}
            m = memory(row,p.starts,p.routes[:9],old)
            self.assertEqual(original,old)
            self.assertTrue(all(old[k]<=m[k] for k in old))
            self.assertEqual(list(row.coefficients(p.routes[:9],m)),[brute(row,r) for r in p.routes[:9]])
            self.assertTrue(all(v<=brute(row,r) for v,r in zip(row.coefficients(p.routes,m),p.routes)))

    def test_price_repair(self):
        # The first three cheap routes form the half-integral odd cycle on
        # customers 1,2 and vehicle 1. Forgetting customer 3 on the first
        # route erases its coefficient. It has weight zero at the reference optimum.
        r = Row((1,2),(1,),2,(1,1,1))
        routes = (Route(1,(3,1),10),Route(1,(2,),10),Route(0,(1,2),10),
                  Route(0,(3,),0),Route(0,(1,),20),Route(0,(2,),20))
        p = Point((1,2,3),(1,),routes,(0,1,0,1,1,0),(0,1,0,1,1,0))
        p.verify()
        lp = FixedPool(p)
        selected = [(r,{0:{1,2},1:{1,2}})]
        full,prices = lp.solve([(r,None)])
        limited,_ = lp.solve(selected)
        fixed,info = repair(lp,[],selected,prices)
        new,_ = lp.solve(fixed)
        self.assertEqual(info['negative'],1)
        self.assertEqual(info['negative_x_zero'],1)
        self.assertEqual(entries(fixed),entries(selected)+1)
        self.assertEqual(fixed[0][1][1],{1,2,3})
        self.assertLess(F(limited['upper']),F(full['lower']))
        self.assertEqual(new['upper'],full['lower'])

    def test_three_triangle_bound_with_repetition(self):
        # Triple half-cut LHS = floor((h+sum(light)-light[i])/2).
        from itertools import product
        for h,a,b,c in product(range(8),repeat=4):
            light = (a,b,c)
            f = (2*h+sum(light))//3
            half = sum((h+sum(light)-v)//2 for v in light)
            self.assertLessEqual(3*f,h+half+int(max(light)>1))

    def test_seed_obstruction(self):
        # The two groups have IDs smaller than all three target customers.
        # A single external start is sufficient. The second case checks the
        # exact tie order and the rank of the tight rows on the vertex support.
        from audit_library import incidence
        import numpy as np
        for budget in (1,8,15):
            d,e = (1,),tuple(range(2,budget+2))
            T = tuple(range(budget+2,budget+5))
            for strict in (True,False):
                def pair(k,path,w):
                    return Route(k,path,1),w
                third = F(1,3)
                common = [pair(0,T,third)]+[pair(0,(i,),third) for i in T]
                if strict:
                    cols = [pair(1,(i,)+g,F(1,6)) for i in T for g in (d,e)]
                    cols += [pair(0,g,F(1,2)) for g in (d,e)]
                else:
                    cols = [pair(1,(i,)+g,third) for i,g in zip(T,(d,e,()))]
                    cols += [pair(0,g,2*third) for g in (d,e)]
                cols += common
                routes,x = zip(*cols)
                # Reference covers all customers with one route from k.
                p = Point(d+e+T,(1,),routes+(Route(1,d+e+T,100),),x+(F(0),),(0,)*len(x)+(1,))
                p.verify()
                def exclusive(i,j):
                    return sum(v for route,v in cols if route.start and i in route.path and j not in route.path)
                scores = sorted((-min(exclusive(i,j),exclusive(j,i)),i,j)
                                for i,j in combinations(p.customers,2))
                self.assertEqual([s[1:] for s in scores[:budget]],[(1,j) for j in e])
                self.assertEqual(scores[budget-1][0]<scores[budget][0],strict)
                heavy = Row(T,(1,),3,(1,1,1,2))
                self.assertEqual(p.violations(heavy)[0],third)
                hits,scale,_ = triple_rows(p)
                self.assertEqual(F(hits[heavy],scale),third)
                triangles = [Row(pair,(1,),2,(1,1,1)) for pair in combinations(T,2)]
                self.assertTrue(all(p.violations(row)[0]==0 for row in triangles))
                if not strict:
                    active = np.vstack([incidence(p)[:,:-1]]+
                                       [list(row.coefficients(routes)) for row in triangles])
                    self.assertEqual(np.linalg.matrix_rank(active),len(x))

    def test_price_correction(self):
        p = example(4)
        mins = {0:F(-1,5),3:F(2,5),5:F(-3,5),9:F(-4,5)}
        self.assertEqual(correction(p,mins),F(-12,5))
        mins[0] = None
        self.assertEqual(correction(p,mins),F(-7,5))
        r = Route(5,(),7)
        other = extend(p,[r])
        other.verify()
        self.assertEqual(other.cost(other.x),p.cost(p.x))
        self.assertEqual(other.routes[-1],r)

    def test_price_start_and_memory(self):
        row = Row((1,2,4),(3,),3,(1,1,1,2))
        route = Route(3,(7,1,1),50)
        dual,prices,starts = ((),(-6,),2),{7:3,1:7},{3:5}
        def value(r,mem):
            return reduced(r,[(row,mem)],dual,prices,starts)
        self.assertEqual(value(route,{3:{1,2,4}}),F(78,20))
        self.assertEqual(value(route,None),F(84,20))
        self.assertEqual(value(Route(3,(),10),None),F(15,20))
        price = Pricing.__new__(Pricing)
        price.ng = {1:{1},7:{7},2:{2}}
        with self.assertRaisesRegex(ValueError,'ng repetition'):
            price.check_ng(route)
        price.check_ng(Route(3,(1,7,1),50))
        price.check_ng(Route(3,(),10))
        with self.assertRaisesRegex(ValueError,'outside domain'):
            price.check_ng(Route(0,(),0))

    def test_basis_pivot(self):
        self.assertEqual(basis_solution([[0,2],[3,1]],[1,1]),[F(1,6),F(1,2)])

    def test_frozen_certificate_and_tampering(self):
        here = Path(__file__).resolve().parent
        data = json.loads((here/'rc103_stage2_witness.json').read_bytes())
        source = here.parents[2]/'instance/chen_xu_2006_event_v1/rc103_r01.txt'
        result = verify(data,source)
        self.assertEqual(result['cost'],'29964551/49660')
        self.assertEqual(result['domain'],588305)
        self.assertEqual(result['extra_active'],12)
        self.assertEqual(result['omitted_31'],1419)
        data['columns'][0][1] += 1
        with self.assertRaises(ValueError):
            verify(data,source)


if __name__=='__main__':
    unittest.main()
