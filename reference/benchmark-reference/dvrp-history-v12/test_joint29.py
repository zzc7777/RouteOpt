"""Offline checks. No solver or production files required."""
import unittest
import joint29 as j


def fixture():
    rows = []
    for p in (1,2):
        for a,seconds in zip(j.PANELS['main'],(12,10,9,8,11,8.5),strict=True):
            t = dict.fromkeys(j.FIELDS+j.EXTRA,0)
            t.update(status='Optimal',ub=10,score=seconds+(1 if p==1 else -1),pass_id=p,
                     block='m_r13_20',parent='m',input_sha='frozen',arm=a,stage=20,ext=1)
            rows.append(t)
    return rows


class Design(unittest.TestCase):
    def test_single_switch(self):
        for a,b in [('A','C'),('R','RC'),('AI','AC')]:
            self.assertEqual(j.arguments(a)[:-1],j.arguments(b)[:-1])
            self.assertEqual(j.arguments(a)[-2:],['--mixed-r1c','off'])
            self.assertEqual(j.arguments(b)[-2:],['--mixed-r1c','on'])
            self.assertEqual(j.METHOD[a],j.METHOD[b])
        self.assertEqual(j.arguments('oldAI'),j.PARAMS)

    def test_denominators(self):
        stats, cs = j.summarize(fixture(),'main')
        self.assertEqual(stats[0]['seconds'],12)
        self.assertAlmostEqual(cs[0]['enable_saving_pct'],100/3)
        self.assertAlmostEqual(cs[0]['remove_overhead_pct'],50)
        self.assertEqual(cs[0]['interaction_s'],-1)
        self.assertAlmostEqual(cs[1]['remove_overhead_pct'],12.5)
        self.assertAlmostEqual(cs[2]['remove_overhead_pct'],25)

    def test_timeout(self):
        rows = fixture()
        rows[3].update(status='TimeLimit',score=45)
        _,cs = j.summarize(rows,'main')
        self.assertEqual(cs[0]['lost_proofs'],1)
        self.assertEqual(cs[0]['full_s'],26)

    def test_invalid_pairs(self):
        for change in [dict(input_sha='other'),dict(ub=10.00001),dict(pass_id=2),dict(kept=2)]:
            rows = fixture()
            rows[1].update(change)
            with self.assertRaises(ValueError):
                j.summarize(rows,'main')
        with self.assertRaises(ValueError):
            j.summarize(fixture()[:-1],'main')


if __name__=='__main__':
    unittest.main()
