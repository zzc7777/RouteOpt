"""Behavior checks for the isolated pivot. Run with Python -B in the research directory."""
import unittest
from pathlib import Path
import json,sys
import build19 as b

class Checks(unittest.TestCase):
    def source(self):
        return b.patches(b.source(b.root))
    def test_control(self):
        s=self.source()[b.CORE].decode()
        self.assertIn('!early19 && !post19 && lp.phase==RmpPhase::Cost && o.softBox',s)
        self.assertIn('if(early19||post19)level=PricingLevel::Exact;',s)
        self.assertIn('if(early19||post19)resetLevel();',s)
        self.assertLess(s.index('if(early19||post19)level'),s.index('po.level=level'))
        self.assertIn('if(!early19 && !post19 && MemoryExperiment::root && level==PricingLevel::Exact',s)
    def test_post(self):
        src=self.source()[b.CORE].decode()
        post=src[src.index('const bool post19='):src.index('if(early19||post19)level')]
        for s in ['Mode::Full','!ngProgress.saved','!cutAwaitingValidation','!afterRetirement',
                  '!box.initialized','!lp.softBoxActive','!lp.relaxCapacity','!lp.duals->heuristicOnly',
                  'RootPricingWork::CutRank1','RootPricingWork::CutArc','RootPricingWork::CutRcc']:
            self.assertIn(s,post)
        self.assertIn('if(post19)',src)
        self.assertIn('int rounds19=0;',src)
        self.assertIn('if(!early19 && !post19 && MemoryExperiment::root && lp.phase==RmpPhase::Cost',src)
    def test_cost_feedback(self):
        src=self.source()
        self.assertIn('Shift19::seen(p.candidates.size());',src[b.CORE].decode())
        self.assertIn('post.count<=3&&post.offered<=250',src['shift19.inc'].decode())
    def test_before_expansion(self):
        src=self.source()
        s=src['routes18.inc'].decode()
        self.assertIn('if(ancestor&&pos>=0)break;',s)
        self.assertIn('std::min(budget,2*d.n())',s)
        self.assertIn('!ancestor||draw==1',s)
        self.assertIn('repair&&mem.rounds>1',s)
        self.assertIn('ensure(validTrial(d,r)&&!hasRepeatedCustomers(r)',s)
        self.assertIn('mayRetry',src[b.CORE].decode())
    def test_scope(self):
        before=b.source(b.root);after=b.patches(dict(before))
        self.assertEqual({k for k in before if before[k]!=after[k]},{b.CORE,'x/ports.hpp','x/logic.hpp','routes18.inc'})
        s=after[b.CORE].decode()
        self.assertIn('!lp.softBoxActive && !lp.relaxCapacity',s)
        self.assertIn('!ngProgress.saved',s)
        self.assertIn('lp.duals->branches.empty()',s)
        self.assertIn('lp.duals->capacityDuals.empty()',s)
        self.assertIn('lp.duals->cutDuals.empty()',s)
        self.assertIn('workReason==RootPricingWork::Initial',s)
    def test_exact(self):
        a=b.source(b.root);p=b.patches(dict(a))
        for frag in ['RootCgDetail::validateExactOnCurrentLp(s,lp,p,o.pricing.backend);',
                     'auto bound=RootCgDetail::boundFromValidatedPricing(s,lp,p);',
                     'RootCgDetail::requireColumnProgress(log.columnsBefore,log.columnsAfter);',
                     'MemoryExperiment::closedTarget17(rmp,lp,static_cast<int>(log.iteration));']:
            self.assertEqual(a[b.CORE].decode().count(frag),1)
            self.assertEqual(p[b.CORE].decode().count(frag),1)
        for k in a:
            if '/pricing/' in k or '/branch_and_price/' in k:
                self.assertEqual(a[k],p[k])
if __name__=='__main__':unittest.main()
