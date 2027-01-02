"""Unit checks for the isolated HEAVY / admission experiment. No solver launched."""
import unittest
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import sweep23 as sweep
import capacity23 as cap


class Design(unittest.TestCase):
    def test_render(self):
        base, new = cap.bound.render(), cap.render()
        self.assertEqual(set(base), set(new))
        self.assertEqual({p for p in new if new[p] != base[p]},
                         {'graph.inc','selection.inc','adaptive11.hpp','x/logic.hpp'})
        self.assertIn(b'firstClosed23=iter',new['x/logic.hpp'])
        self.assertIn(b'mask.heavy=maskHeavy23;',new['graph.inc'])
        self.assertIn(b'if(!mult23||batch.size()<=cap)return;',new['selection.inc'])

    def test_controls(self):
        lib = cap.methods()
        self.assertEqual(len(lib),14)
        self.assertEqual(lib['A'],cap.pr.arms()['A'])
        for prefix in ('H','M'):
            for k in ['1','2','4','ALL']:
                d = dict(lib[prefix+k])
                self.assertEqual(d.pop('HP_HEAVY23'), 'full' if prefix=='H' else 'masked')
                self.assertEqual(d.pop('HP_BATCH23'), k)
                self.assertEqual(d,cap.pr.arms()['Q12N'])
        self.assertEqual(lib['HRC'],dict(lib['H1'],HP_PACK22='rc'))
        for tag,original in [('RM1','M1'),('RH1','H1'),('RHALL','HALL')]:
            expected=dict(lib[original],HP_LINK22='rule')
            expected.pop('HP_MODEL22')
            self.assertEqual(lib[tag],expected)

    def test_caps(self):
        self.assertEqual([cap.accept(1000,35,k,4) for k in ('1','2','4','ALL')],[70,140,280,1000])
        self.assertEqual(cap.accept(30,35,'1',4),30)
        self.assertEqual(cap.accept(100,4,'1',19),19)
        self.assertEqual(cap.accept(300,3,'4',1),64)

    def test_interleaving(self):
        arms, states, seq = sweep.schedule()
        self.assertEqual(len(seq)*len(arms),39844)
        panel=[states[k] for k,_ in seq[:sweep.PILOT]]
        self.assertEqual(Counter(q['parent'] for q in panel),dict.fromkeys(cap.pr.MAIN,50))
        self.assertEqual(Counter(q['rep'] for q in panel),dict.fromkeys(range(12,17),60))
        self.assertEqual(set(q['split'] for q in panel),{'val'})

    def test_no_add_is_not_proof(self):
        q=dict(level='2',initial='1',add='0',soft='0',stab='0',relax='0',
               pricing='.12',objective='91.4',closed='0')
        with patch.object(cap.f,'rows',return_value=[q]):
            self.assertIsNone(sweep.report.progress(Path('.'),dict(status='Optimal'))['closed_lp'])
            q['closed']='1'
            self.assertEqual(sweep.report.progress(Path('.'),dict(status='Optimal'))['closed_lp'],91.4)

    def test_pause_then_resume_then_verify(self):
        # Simulate exactly one complete state and 3/14 of another before pause.
        arms,states,seq=sweep.schedule(True)
        spec=dict(arms=arms,states=states,sequence=seq,smoke=False)
        created=[]
        def observe(place,key,arm,sig,snap,mode,meta,refs,verify):
            receipt=place/'receipt.json'
            if not receipt.exists():
                self.assertFalse(verify)
                cap.f.publish(receipt,b'{}')
                created.append((key,arm))
                if len(created)==17:stop.touch()
            q=dict(block=key,stage=meta['stage'],rep=meta['rep'],parent=meta['parent'],arm=arm,
                   status='Optimal',input_sha=meta['sha'],closed_lp=None)
            q.update(dict.fromkeys('light_s heavy_s exact_s lp exact addH pre_light pre_heavy xadd eligible trimmed offered passed large_in large_out'.split(),0))
            q['score']=1 if arm=='A' else .8
            return q
        with TemporaryDirectory() as tmp:
            home=Path(tmp).resolve()
            stop=home/'pause'
            with (patch.object(sweep,'observe',side_effect=observe),patch.object(sweep,'emit'),
                  patch.object(cap.pr,'snapshot'),patch.object(sweep.night,'ready'),
                  patch.object(sweep.night,'STOP',stop),patch.object(sweep,'STOP',stop)):
                sweep.replay(home,spec,2,float('inf'))
                self.assertEqual(len(cap.f.rows(home/'trials.csv')),14)
                self.assertEqual(cap.f.read(home/'status.json')['receipts'],17)
                stop.unlink()
                sweep.replay(home,spec,2,0.,True)
                sweep.replay(home,spec,2,float('inf'))
                self.assertEqual(len(created),28)
                self.assertEqual(len(set(created)),28)
                self.assertEqual(len(cap.f.rows(home/'trials.csv')),28)
                self.assertIn('20.00%',(home/'report.md').read_text(encoding='utf8'))
                sweep.replay(home,spec,2,0.,True)
                (home/'trials.csv').write_text('bad')
                with self.assertRaises(ValueError):
                    sweep.replay(home,spec,2,0.,True)


if __name__=='__main__':
    unittest.main()
