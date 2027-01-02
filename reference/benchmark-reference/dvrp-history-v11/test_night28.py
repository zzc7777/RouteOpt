"""Offline tests of the overnight schedule, clock and comparison sets."""
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import unittest

import night28 as n


class NightTest(unittest.TestCase):
    def test_balanced(self):
        g=n.agenda()
        self.assertEqual(g,n.agenda())
        expected={(p,r) for p in n.fixed.ORDER for r in range(1,21)}|{(p,12) for p in n.HALF}
        self.assertEqual({(p,r) for p,r,_ in g},expected)
        self.assertEqual(len(g),122)
        self.assertEqual({p for p,_,_ in g[:8]},set(n.PARENTS))
        self.assertEqual({r for p,r,_ in g[:32]},set(range(12,17)))
        primary=[x for x in g if x[0] not in n.HALF]
        for i in range(0,120,6):
            block=primary[i:i+6]
            self.assertEqual({p for p,_,_ in block},set(n.fixed.ORDER))
            self.assertGreaterEqual(len({r for p,r,_ in block}),5)
            positions=[Counter(order[k] for _,_,order in block)for k in range(3)]
            for c in positions:self.assertEqual(sorted(c.values()),[2,2,2])
        self.assertTrue(all(set(o)==set(n.ARMS) for p,r,o in g))
        for p in n.fixed.ORDER:
            first=Counter(o[0]for q,_,o in g if q==p)
            self.assertLessEqual(max(first.values())-min(first.values()),1)

    def test_wall_and_resume(self):
        with TemporaryDirectory()as d,patch.object(n.time,'time',return_value=1000)as wall,\
                patch.object(n.time,'monotonic',return_value=10)as mono:
            flag=Path(d)/'pause'
            w=n.Window(flag)
            self.assertEqual(w.end,37000)
            w.check()
            flag.write_bytes(b'request')
            self.assertRaises(n.Pause,w.check)
            w=n.Window(flag)
            w.check()
            wall.return_value=36700
            self.assertRaises(n.Pause,w.check)
            wall.return_value=1000
            mono.return_value=35711
            self.assertRaises(n.Pause,w.check)

    def test_matched_denominator(self):
        def row(tag,m,t,ok=1):
            return dict(case=tag,parent=tag.split('_')[0],rep=12,arm=m,dyn_s=t,total_s=t+2,
                        distance=100 if ok else '',complete=ok)
        logs=[row('c107_r12',a,t)for a,t in zip(n.ARMS,(10,9,8))]
        logs+=[row('r107_r12',a,t,t>1)for a,t in zip(n.ARMS,(20,16,1))]
        logs+=[row('r209_r12','A',1,0)]
        info=n.summary(logs)
        self.assertEqual(info['all']['paired'],2)
        self.assertEqual(info['matched']['paired'],1)
        self.assertEqual(info['all']['common'],1)
        self.assertEqual(info['all']['arms']['mix']['lost'],1)
        self.assertAlmostEqual(info['all']['arms']['mix']['saving_dyn_s'],.2)
        self.assertAlmostEqual(info['all']['arms']['mix']['saving_total_s'],1/6)
        self.assertIsNone(info['half_disclosure']['arms']['A']['dyn_s'])
        self.assertRaises(ValueError,n.stats,logs+[logs[0]])


if __name__=='__main__':
    unittest.main()
