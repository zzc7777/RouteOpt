"""Read-only preflight tests. The fixtures contain no evaluation cases."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
import cmd25 as cmd
from build25 import EXE


class Launcher(unittest.TestCase):
    def test_alias_is_not_provenance(self):
        method='Ntest'
        paths=[str(EXE),'dummy-model',str(cmd.HERE/'edit25.inc')]
        a=dict(candidate=method,arms={method:{'HP_MODEL25':'dummy-model'}},files={k:'one' for k in paths})
        cmd.cross_check(a,dict(a,files={**a['files'],'another':'ignored'}))
        for k in paths:
            with self.assertRaises(ValueError):
                cmd.cross_check(a,dict(a,files={**a['files'],k:'changed'}))
        with self.assertRaises(ValueError):cmd.cross_check(a,dict(a,arms={}))
        with self.assertRaises(ValueError):cmd.cross_check(a,dict(a,files={}))

    def test_projection_can_explain_most_of_the_saving(self):
        from screen25 import ai_majority
        plan=dict(arms=['A','R0b4p4P','R','N'],candidate='N',rule='R')
        data=dict(primary_pass=True,score45_s=dict(A=100,R0b4p4P=74,R=95,N=75))
        self.assertFalse(ai_majority(plan,data))
        data['score45_s']['R0b4p4P']=87.5
        self.assertTrue(ai_majority(plan,data))
        data['primary_pass']=False
        self.assertFalse(ai_majority(plan,data))

    def test_lower_level_external_locks_check_peers(self):
        import nds25
        paths=[str(EXE),'dummy-model',str(cmd.HERE/'edit25.inc')]
        plan=dict(mode='external',candidate='N',arms={'N':{'HP_MODEL25':'dummy-model'}},
                  files={k:'base' for k in paths})
        alien=dict(plan,files={**plan['files'],'dummy-model':'different'})
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp).resolve()
            (root/'lock.json').write_bytes(b'fixture')
            with patch.object(cmd,'home',return_value=root),patch.object(cmd,'checked_lock',return_value=(alien,'sha')):
                with self.assertRaises(ValueError):
                    nds25.write_lock(root/'unopened',plan)
                self.assertFalse((root/'unopened').exists())

    def test_cold_recording_is_not_an_external_panel_lock(self):
        import nds25
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp).resolve()
            with patch.object(cmd,'check_peers') as cross:
                tag=nds25.write_lock(root,dict(cases=[],source='record'))
                self.assertEqual(tag,nds25.write_lock(root,dict(cases=[],source='record'),True))
                cross.assert_not_called()

    def test_partial_lock_is_invisible_and_retryable(self):
        import nds25
        from build25 import f
        with tempfile.TemporaryDirectory() as tmp,patch.object(cmd,'check_peers'):
            root=Path(tmp).resolve()/'synthetic'
            plan=dict(mode='external',passes=2,limit=45,rule='R',candidate='N',
                      arms={k:{} for k in ['A','R0b4p4P','R','N']})
            publish=f.publish
            def failed(path,raw):
                if path.name=='lock.sha256':raise OSError('simulated interrupted write')
                publish(path,raw)
            with patch.object(f,'publish',side_effect=failed):
                with self.assertRaises(OSError):nds25.write_lock(root,plan)
            self.assertFalse(root.exists())
            expected=nds25.write_lock(root,plan)
            self.assertEqual(cmd.checked_lock(root),(plan,expected))
            self.assertEqual(nds25.write_lock(root,plan,True),expected)
            with self.assertRaises(ValueError):cmd.freeze_pair(root,plan)

    def test_report_scope_and_units(self):
        from contextlib import redirect_stdout
        from io import StringIO
        plan=dict(arms=['A','P','R','N'])
        data=dict(full_reach=False,dynamic_states=2,unreachable=1,initial_stops=1,
                  completed_cold_days=1,days=2,no_numerical_or_error=True,score45_s=dict(A=10,P=8,R=9,N=7),
                  lost_proofs_vs_A={k:0 for k in plan['arms']},incremental_share=2/3,candidate_vs_rule_pct=200/9,
                  saving_pct=dict(A=0,P=20,R=10,N=30),primary_pass=False,
                  robustness=dict(best_control='P',comparisons={'P':dict(saving_pct=12.5)}))
        buf=StringIO()
        with redirect_stdout(buf):cmd.present(data,plan,False)
        for word in ('仅为已到达','66.667%','12.500%','未通过'):self.assertIn(word,buf.getvalue())
        data.update(no_numerical_or_error=False,saving_pct=None)
        buf=StringIO()
        with redirect_stdout(buf):cmd.present(data,plan,False)
        self.assertNotIn('%',buf.getvalue())

    def test_no_caller_model_for_run(self):
        for command in (['freeze'],['run','gh','--candidate','Nother'],
                        ['preflight','windows','--candidate','Nother','--continuous']):
            with patch('sys.argv',['cmd25',*command]),patch('sys.stderr'):
                with self.assertRaises(SystemExit) as e:cmd.main()
                self.assertEqual(e.exception.code,2)

    def test_candidate_budget_can_change_columns(self):
        from holdout25 import matched
        def fake(m,trace,day):
            flags=dict(HP_METHOD='cold',HP_ARM10='A')
            if m!='A':
                flags.update(HP_METHOD='record',HP_EDIT25='rule',HP_FAN25='0',
                             HP_BATCH25=m[1:],HP_PASSES25='4')
            if m[1:]=='D':flags.update(HP_FAN25='1',HP_BATCH25='0',HP_ROWS25='D')
            if m.startswith('N'):flags.update(HP_EDIT25='net', HP_MODEL25='snapshot')
            return flags
        for invalid in ('N04','N0','ND'):
            with self.assertRaisesRegex(ValueError,'actionable'):matched(invalid,fake)
        self.assertEqual('R4',matched('N4',fake)[0])

    def test_pause_during_capacity_wait(self):
        import holdout25 as holdout
        from build25 import f, pr
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            sample=root/'sample.dat'
            sample.write_bytes(b'fixture')
            for dest in (root,root/'cold_recheck'):
                with patch.object(holdout,'HOME',dest), patch.object(pr,'trial') as trial, \
                     patch.object(pr,'available',side_effect=lambda:(root/'PAUSE').touch()):
                    task=holdout.Trials('fixture',dict(files=[]),False,None)
                    with self.assertRaises(f.Paused):
                        task.get('record/fake',sample,f.sha(sample),{},'record')
                    trial.assert_not_called()
                    self.assertEqual(task.launched,0)
                    (root/'PAUSE').unlink()

    def test_packed_work_counts_jobs(self):
        with tempfile.TemporaryDirectory() as folder:
            q=Path(folder)
            self.assertEqual(cmd.jobs_done(q,'windows',False),(0,None))
            (q/'schedule.json').write_text(json.dumps([[1,['i','j'],['A','N']],[2,['j','i'],['N','A']]]))
            u=q/'pair/g0/A'
            u.mkdir(parents=True)
            (u/'receipt.json').write_text('{}')
            self.assertEqual(cmd.jobs_done(q,'windows',False),(1,4))
            self.assertEqual(cmd.jobs_done(q,'gh',False),(0,2))
            self.assertEqual(cmd.jobs_done(q,'windows',True),(1,None))


if __name__=='__main__':unittest.main()
