"""Regression checks for the external runner, no solver and no task output."""
import copy
import unittest
from unittest.mock import patch
import confirm19 as c


def mock_summary():
    seconds=dict(A=100.,G=92.,V=82.,FG=75.,FH=90.,FU=80.,FC=95.,FQ=60.)
    return dict(mode='external', candidate='FU', matched_rule='FH', lock='test',
                score45_s=seconds, no_numerical_or_error=True, initial_stops=0, unreachable=0,
                completed_cold_days=24,days=24,parents_reached=24,parents_planned=24,
                dynamic_states=1790, lost_proofs_vs_A={k:0 for k in seconds},
                meets_external_project_screen=True)


class Protocol(unittest.TestCase):
    def test_primary(self):
        s=mock_summary()
        r=c.comparison(s)
        self.assertTrue(r['primary_pass'])
        self.assertAlmostEqual(r['primary']['incremental_share'], .5)
        self.assertLess(r['primary']['vs_FG_pct'], 0)
        self.assertEqual(r['secondary_only']['method'],'FQ')

    def test_screen(self):
        for key, value in [('initial_stops',1),('unreachable',1),('completed_cold_days',23),
                           ('parents_reached',23),('dynamic_states',1789),('mode','smoke'),
                           ('no_numerical_or_error',False),('meets_external_project_screen',False)]:
            s=mock_summary()
            s[key]=value
            self.assertFalse(c.comparison(s)['primary_pass'])
        s=mock_summary()
        s['lost_proofs_vs_A']['FU']=1
        self.assertFalse(c.comparison(s)['primary_pass'])

    def test_secondary_not_promoted(self):
        s=mock_summary()
        s['score45_s']['FU']=104.
        s['meets_external_project_screen']=False
        r=c.comparison(s)
        self.assertFalse(r['primary_pass'])
        self.assertIsNone(r['primary']['incremental_share'])
        s['no_numerical_or_error']=False
        self.assertNotIn('vs_A_pct',c.comparison(s)['secondary_only'])

    def test_holdout(self):
        cases,_=c.f.panel(c.SimpleNamespace(project=c.root, mode='external', declare_unseen=True,
                                          replicate=None, manifest=c.DATA))
        c.validate_external(cases,unused=False)
        for key in ('sha','parent','layout_id','coordinates'):
            tampered=copy.deepcopy(cases)
            tampered[0][key]='redacted'
            with self.assertRaises((ValueError,RuntimeError,AssertionError)):
                c.validate_external(tampered,unused=False)

    def test_method_match(self):
        conf=c.methods()
        self.assertEqual(tuple(conf['arms']),c.ARMS)
        self.assertEqual(conf['candidate'],'FU')
        self.assertEqual(conf['rule'],'FH')
        for p in conf['artifacts']:
            self.assertTrue(c.f.Path(p).is_file(),p)
        arms=c.f.read(c.here/'arms19.json')
        arms['FC']['HP_K18']='5'
        with patch.object(c.f,'read',return_value=arms):
            with self.assertRaises((ValueError,RuntimeError,AssertionError)):
                c.methods()


if __name__ == '__main__':
    unittest.main()
