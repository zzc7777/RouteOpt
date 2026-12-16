"""python -m unittest discover -s .../mixed_src -p test_large.py -v"""
import copy
from itertools import combinations
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
import numpy as np
from run_strength import hand_cases, enumerate_routes, matrices, solve_master
import run_large as m


def snapshot(stage):
    routes,*_=enumerate_routes(stage)
    A,_,_,_=matrices(stage,routes)
    from scipy.sparse import csc_matrix
    lp=solve_master(np.array([r['cost10'] for r in routes]),A,csc_matrix((0,len(routes))))
    return dict(columns=[dict(start=r['start'],seq=r['seq'],cost=r['cost10']/10,**{'lambda':x})
                         for r,x in zip(routes,lp['x'])],objective=lp['value'])


class LargeTests(unittest.TestCase):
    def setUp(self):
        self.stage=next(hand_cases())[1]

    def test_hand_and_integer(self):
        with tempfile.TemporaryDirectory() as tmp:
            result=m.compare(self.stage,snapshot(self.stage),Path(tmp))
            self.assertTrue(result['allProfilesClosed'])
            self.assertAlmostEqual(result['profiles']['none']['poolObjective'],22)
            self.assertAlmostEqual(result['profiles']['mixed21']['poolObjective'],30)
            self.assertAlmostEqual(result['mixedBeyondCustomerPool'],8)
            m.dump(Path(tmp)/'analysis.json',result)
            witness=m.integer_check(self.stage,snapshot(self.stage),Path(tmp),3)
            self.assertTrue(witness['cutAudit']);self.assertEqual(witness['cost'],30)
            self.assertFalse(witness['globalOptimality'])
            self.assertIsNone(result['profiles']['both']['fullProblemLowerBound'])

    def test_old_full_models_agree(self):
        for name,s in list(hand_cases())[:2]:
            routes,*_=enumerate_routes(s);A,C,M,_=matrices(s,routes)
            from scipy.sparse import vstack,csc_matrix
            with tempfile.TemporaryDirectory() as tmp:
                r=m.compare(s,snapshot(s),Path(tmp))
                for key,B in [('none',csc_matrix((0,len(routes)))),('customer3',C),('mixed21',M),('both',vstack([C,M]))]:
                    v=solve_master(np.array([c['cost10'] for c in routes]),A,B)['value']
                    self.assertAlmostEqual(r['profiles'][key]['poolObjective'],v,msg=name+key)

    def test_zero_external(self):
        s=copy.deepcopy(self.stage);s['starts']=s['starts'][:1]
        with tempfile.TemporaryDirectory() as tmp:
            r=m.compare(s,snapshot(s),Path(tmp))
            self.assertEqual(r['profiles']['mixed21']['addedCuts'],0)
            self.assertAlmostEqual(r['profiles']['none']['poolObjective'],r['profiles']['mixed21']['poolObjective'])

    def test_counts_not_boolean(self):
        c=np.array([[2,1,0],[1,1,2]]);e=np.array([[1,0,1]])
        np.testing.assert_array_equal(m.coefficient(('mixed21',(0,1),0),c,e),[2,1,1])

    def test_scan_matches_direct(self):
        rng=np.random.default_rng(20261127)
        for _ in range(40):
            c=rng.integers(0,3,size=(5,10));e=np.zeros((2,10),dtype=int)
            for j,k in enumerate(rng.integers(0,3,10)):
                if k:e[k-1,j]=1
            x=rng.random(10);x[0]=0;x[1]=1e-12
            cuts=[('customer3',i,-1) for i in combinations(range(5),3)]+[('mixed21',i,k) for i in combinations(range(5),2) for k in range(2)]
            direct={cut for cut in cuts if sum(((sum(c[i,j] for i in cut[1])+(e[cut[2],j] if cut[0]=='mixed21' else 0))//2)*x[j] for j in range(10))>1+m.TOL}
            got,_=m.scan('both',c,e,x,set(),100,time.perf_counter()+10)
            self.assertEqual(set(got),direct)

    def test_cut_limit_not_closed(self):
        s=list(hand_cases())[1][1]
        with tempfile.TemporaryDirectory() as tmp:
            r=m.compare(s,snapshot(s),Path(tmp),maxcuts=0)
            self.assertFalse(r['allProfilesClosed']);self.assertIsNone(r['mixedBeyondCustomerPool'])

    def test_timeout_not_no_violation(self):
        c=np.ones((20,1),dtype=int)
        with self.assertRaises(TimeoutError):m.scan('customer3',c,np.zeros((0,1)),np.ones(1),set(),16,time.perf_counter()-1)

    def test_bad_route_rejected(self):
        s=snapshot(self.stage);s['columns'][0]['cost']+=1
        with self.assertRaises(ValueError):m.pool_matrix(self.stage,s['columns'])

    def test_lambda_mapping_rejected(self):
        s=snapshot(self.stage);s['columns'][0]['lambda']+=1
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(ValueError):m.compare(self.stage,s,Path(tmp))

    def test_customer_start_same_key(self):
        self.assertEqual(self.stage['customers'][0][0],self.stage['starts'][1][0])
        m.pool_matrix(self.stage,snapshot(self.stage)['columns'])

    def test_constructed_stage(self):
        p=m.ROOT/'packages_dvrp/application/dvrp/instance/legacy_java/c101_D_25_E_25.txt'
        for n,k in [(20,3),(40,6),(60,3),(10,0)]:
            s=m.controlled_stage(p,n,k);m.validate_stage(s)
            self.assertEqual(len(s['customers']),n);self.assertEqual(len(s['starts']),k+1)
            self.assertFalse({c[0] for c in s['committed']}&{c[0] for c in s['customers']})
            self.assertIn('NOT original',s['provenance']);self.assertTrue(m.stage_text(s))

    def test_resource_process(self):
        with tempfile.TemporaryDirectory() as tmp:
            r=m.run_child([sys.executable,'-c','import time; time.sleep(10)'],Path(tmp),'timeout',.1,6144)
            self.assertEqual(r['status'],'ExternalTimeLimit')

    def test_process_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            r=m.run_child([sys.executable,'-c','raise RuntimeError("test")'],Path(tmp),'failure',10,6144)
            self.assertEqual(r['status'],'ProcessFailure')

    def test_summary_incomplete_not_zero(self):
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp);m.summary(path,[dict(name='x',n=30,k=3,status='NoCostSnapshot')])
            r=json.loads((path/'summary.json').read_text())
            self.assertEqual(r['allProfilesClosed'],0)

    def test_resume_per_case(self):
        with tempfile.TemporaryDirectory() as tmp:
            out=Path(tmp);stages={'a':{},'b':{}}
            self.assertEqual(m.completed_records(out,stages),[])
            for name in stages:m.dump(out/name/'result.json',dict(name=name,status='Compared'))
            self.assertEqual([r['name'] for r in m.completed_records(out,stages)],['a','b'])
            m.dump(out/'a/result.json',dict(name='b'))
            with self.assertRaises(ValueError):m.completed_records(out,stages)

    def test_arguments_reject_invalid(self):
        r=subprocess.run([sys.executable,str(m.HERE/'run_large.py'),'--seconds','0'],capture_output=True)
        self.assertEqual(r.returncode,2)

    @unittest.skipUnless(sys.platform=='win32','Windows memory protection')
    def test_memory_process(self):
        with tempfile.TemporaryDirectory() as tmp:
            r=m.run_child([sys.executable,'-c','import time; x=bytearray(20000000); time.sleep(10)'],Path(tmp),'memory',5,1)
            self.assertEqual(r['status'],'MemoryLimit')


if __name__=='__main__':unittest.main()
