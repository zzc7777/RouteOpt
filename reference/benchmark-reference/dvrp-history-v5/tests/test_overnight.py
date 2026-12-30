"""Small checks of pairing, budget boundaries and scored denominators. No solver required."""
from pathlib import Path
import sys,tempfile,unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'src'))
import core21 as c

class OvernightTests(unittest.TestCase):
    def test_plan(self):
        p=c.make_plan()
        self.assertEqual(c.ARMS,('A','FH','FU','FG'))
        self.assertEqual(set(p['replay']),set(c.ARMS)|{'FX'})
        self.assertTrue(all('HP_DAY20' in e and set(e).isdisjoint({'HP_TEACH','HP_REPLAY'}) for e in p['day'].values()))
        self.assertTrue(all('HP_DAY20' not in e for e in p['replay'].values()))
        self.assertTrue(all('gh-reserve' not in a['file'] for b in p['panels'].values() for a in b))
        for rep in c.DISC:
            test,dev=[p['panels'][k+str(rep)] for k in ('prior','dev')]
            self.assertEqual([len(test),len(dev)],[24,8])
            self.assertEqual(len({a['static_id'] for a in test+dev}),32)
            self.assertTrue(set(p['train']).isdisjoint(a['parent'] for a in test+dev))
            for cases in (test,dev):
                one,two=[c.order(cases,n) for n in (1,2)]
                self.assertEqual(two,one[::-1])
                self.assertEqual(len(set(one)),len(cases)*4)
                for arm in c.ARMS:
                    self.assertEqual(sum(m==arm for _,m in one[::4]),len(cases)//4)
        rows=c.design21.export(p)
        self.assertEqual(len(rows),640)
        for i in range(len(rows)-7):
            self.assertEqual({r['family'] for r in rows[i:i+8]},c.design21.FAM)
        for i in range(0,len(rows),8):
            g=rows[i:i+8]
            x=[r['initial'] for r in g]
            self.assertEqual((x.count(0),x.count(50),x.count(25)+x.count(75)),(5,2,1))
            self.assertEqual(sum(r['panel'].startswith('dev') for r in g),2)
            for m in c.ARMS:self.assertEqual(sum(z['order'].split()[0]==m for z in g),2)
        by={(r['panel'],r['parent'],r['pass_number']):r for r in rows}
        self.assertEqual(len(by),len(rows))
        for z in rows:
            first=by[z['panel'],z['parent'],1]['order'].split()
            last=by[z['panel'],z['parent'],2]['order'].split()
            self.assertEqual(first,last[::-1])
        self.assertEqual(len({r['parent'] for r in rows[:32]}),32)
    def test_time_and_interruption(self):
        self.assertTrue(c.may_launch(1000,1800,'day'))
        self.assertFalse(c.may_launch(1800,1800,'day'))
        self.assertFalse(c.may_launch(1800,1800,'replay'))
        self.assertTrue(c.may_launch(1000,1800,'replay'))
        self.assertFalse(c.may_launch(1805,1800,'record'))
    def test_hash_guard(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'fingerprint.json'
            c.f.publish(p,b'1')
            self.assertRaises(ValueError,c.f.publish,p,b'2')
            self.assertEqual(p.read_bytes(),b'1')
    def test_common(self):
        from report21 import comparison
        trials=[]
        for parent in ('a','b'):
            for m,t in zip(c.ARMS,(10.,9.,8.,7.)):
                stop=parent=='b' and m=='FU'
                trials.append(dict(parent=parent,arm=m,repeat=1,complete=int(not stop),
                  distance='' if stop else 120.,dyn_s=.1 if stop else t,outer_s=.2 if stop else t+1,
                  t0_s=.5,positive_optimal=1,positive_planned=2 if stop else 1,status='TimeLimit' if stop else 'Optimal'))
        z=comparison(trials,1,c.ARMS)
        self.assertEqual(z['common'],['a'])
        self.assertEqual(z['seconds']['FU']['dynamic'],8.)
        self.assertAlmostEqual(z['save_dynamic_pct'],20.)
        self.assertAlmostEqual(z['increment_share_pct'],50.)
        self.assertEqual(z['completion']['FU'],1)
        self.assertEqual(z['completion']['A'],2)
        self.assertEqual(comparison(trials[:-1],1,c.ARMS)['paired'],1)
if __name__=='__main__':unittest.main()
