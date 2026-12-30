"""A stopped run is never a zero-second success. Repeats share a denominator."""
from pathlib import Path
import unittest,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'src'))
from review21 import METHODS,tally

def case(parent, passes):
    for repeat in range(1, passes+1):
        for arm, seconds in zip(METHODS, [10.,9.,7.,8.]):
            yield dict(parent=parent, arm=arm, repeat=repeat, complete=1, reached=100,
                       dyn_s=seconds*repeat, t0_s=1., outer_s=1.1+seconds*repeat, distance=950.)

class TestReview(unittest.TestCase):
    def test_coverage(self):
        r = list(case('c1',2)) + list(case('c2',2)) + list(case('c3',2)) + list(case('c4',1))[:2]
        r[13].update(complete=0, reached=0, distance='', dyn_s=0)
        r[18].update(complete=0, reached=32, distance='', dyn_s=45.)
        items, z = tally(r,(1,2),4)
        self.assertEqual((z['tried'],z['common'],z['incomplete_groups']), (3,1,1))
        self.assertEqual((z['FH_initial_stop'],z['FU_dynamic_stop']), (1,1))
        self.assertEqual(z['A_dynamic'], 15.)
        self.assertEqual(z['FU_dynamic'], 10.5)
        self.assertAlmostEqual(z['FU_vs_A_pct'], 30.)
        self.assertAlmostEqual(z['increment_share_pct'], 200/3)
        self.assertIsNone(z['omit_one_min_pct'])
        self.assertIsNone(items[1]['A_dynamic'])
        self.assertEqual(tally(r,(1,),4)[1]['common'],2)
        self.assertEqual(tally(r,(2,),4)[1]['common'],2)

    def test_denominators(self):
        r = list(case('c1',1))
        r[0].update(complete=0, reached=0, distance='', dyn_s=0)
        z = tally(r,(1,),1)[1]
        self.assertEqual(z['common'],0)
        self.assertIsNone(z['FU_vs_A_pct'])
        self.assertIsNone(z['FU_median_wall_s'])
        self.assertRaises(ValueError,tally,r+[r[1]],(1,),1)

if __name__=='__main__':
    unittest.main()
