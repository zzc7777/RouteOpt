import copy
import math
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import alignment_harness as h
import run_alignment as experiment


class AlignmentBudgetTests(unittest.TestCase):
    def setUp(self):
        self.ledger = dict(totalSeconds=h.TOTAL, developmentSeconds=h.DEVELOPMENT, entries=[])

    def entry(self, phase, actual, state='finished'):
        return dict(phase=phase, actualSeconds=actual, reservedSeconds=302, state=state)

    def test_development_reserves_final_half(self):
        self.ledger['entries'] = [self.entry('development', 14300)]
        with self.assertRaisesRegex(ValueError, 'Development'):
            h.check_budget(self.ledger, 'development', 100)
        self.assertEqual(h.check_budget(self.ledger, 'final', 300), 302)

    def test_final_and_failed_runs_count(self):
        self.ledger['entries'] = [self.entry('development', 10000), self.entry('final', 18500)]
        self.ledger['entries'][1]['result'] = {'exit': 1}
        with self.assertRaisesRegex(ValueError, 'Total'):
            h.check_budget(self.ledger, 'final', 300)

    def test_actual_not_limit_is_charged(self):
        e = self.entry('development', 1.25)
        self.assertEqual(h.charge(e), 1.25)
        del e['actualSeconds']
        self.assertEqual(h.charge(e), 302)

    def test_unknown_interruption_blocks(self):
        self.ledger['entries'] = [self.entry('development', 0, 'running')]
        with self.assertRaisesRegex(ValueError, 'Unresolved'):
            h.check_budget(self.ledger, 'final', 1)

    def test_invalid_time(self):
        for value in (0, -1, 301, math.inf, math.nan):
            with self.subTest(value=value), self.assertRaises(ValueError):
                h.check_budget(self.ledger, 'development', value)

    def test_success_does_not_mutate_budget_check(self):
        before = copy.deepcopy(self.ledger)
        self.assertEqual(h.check_budget(self.ledger, 'development', 0.1), 2.1)
        self.assertEqual(before, self.ledger)

    def test_safe_name_rejected_before_process(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(ValueError):
                h.run(folder, 'development', '../escape', ['not-used'])

    def test_multicore_affinity_rejected_before_process(self):
        with tempfile.TemporaryDirectory() as folder:
            exe=Path(folder)/'test.exe';exe.write_bytes(b'not executed')
            with self.assertRaisesRegex(ValueError,'single logical CPU'):
                h.run(folder,'development','affinity',[str(exe)],cpu_affinity_mask=3)

    def test_verify_deleted_or_changed_protection(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root/'source').mkdir()
            (root/'source/a').write_text('snapshot', encoding='utf-8')
            (root/'p').write_text('protected', encoding='utf-8')
            h.base.dump(root/'freeze.json', dict(sourceHashes={'a': h.base.digest(root/'source/a')},
                       protectedHashes={'p': h.base.digest(root/'p')}))
            with patch.object(h, 'ROOT', root), patch.object(h, 'inventory', return_value=['p']):
                h.verify(root)
                (root/'p').write_text('changed', encoding='utf-8')
                with self.assertRaisesRegex(ValueError, 'changed'):
                    h.verify(root)

    def test_candidate_provenance_includes_source_and_runtime(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);(root/'source').mkdir();(root/'runtime').mkdir()
            (root/'source/a.cpp').write_text('source',encoding='utf-8')
            exe=root/'runtime/dvrp_solve.exe';exe.write_bytes(b'exe')
            (root/'build.log').write_text('build',encoding='utf-8')
            h.base.dump(root/'runtime/build-manifest.json',dict(buildRoot=str(root),
                sourceHashes={'a.cpp':h.base.digest(root/'source/a.cpp')},
                runtimeHashes={'dvrp_solve.exe':h.base.digest(exe)},
                logHashes={'build.log':h.base.digest(root/'build.log')}))
            h.verify_candidate(exe)
            (root/'source/a.cpp').write_text('modified',encoding='utf-8')
            with self.assertRaisesRegex(ValueError,'provenance'):
                h.verify_candidate(exe)


class ProductionAuditTests(unittest.TestCase):
    stage=dict(customers={1:[10,0,1,0,90,0]},starts={0:[0,0,0,2]},depot=[0,0,100])
    execution=dict(exit=0,stopReason=None,wallSeconds=1,peakMiB=20)
    log='''CONFIG schema=1 profile="baseline" solver="CPLEX"
STAGE id=0 time=0 external_starts=0 customers=[1]
SOLVE stage=0 status=Optimal ub=20 lb=20 executed=true
ROUTE stage=0 start=0 customers=[1] executed=true
SUMMARY complete=true solve_calls=1 actual_distance=20
METRICS schema=1 root_lp_closed=true
'''

    def test_verified_optimum(self):
        r=experiment.assess(self.log,self.execution,self.stage,20,'baseline')
        self.assertTrue(r['optimal']);self.assertTrue(r['validated']);self.assertFalse(r['errors'])

    def test_scalar_without_witness_rejected(self):
        log=self.log.replace('ROUTE stage=0 start=0 customers=[1] executed=true\n','')
        r=experiment.assess(log,self.execution,self.stage,20,'baseline')
        self.assertFalse(r['optimal']);self.assertTrue(r['errors'])

    def test_cutoff_not_optimum(self):
        log=self.log.replace('status=Optimal ub=20 lb=20','status=CutoffReached ub=NA lb=0')
        log=log.replace('ROUTE stage=0 start=0 customers=[1] executed=true\n','')
        log=log.replace('executed=true','executed=false').replace('complete=true','complete=false').replace('actual_distance=20','actual_distance=0')
        r=experiment.assess(log,dict(self.execution,exit=1),self.stage,20,'baseline')
        self.assertEqual(r['status'],'CutoffReached');self.assertFalse(r['optimal'])
        self.assertFalse(r['validated']);self.assertFalse(r['errors'])

    def test_cutoff_or_timeout_cannot_dispatch(self):
        for status, code in [('CutoffReached',1), ('TimeLimit',4), ('ResourceLimit',5)]:
            stopped=self.log.replace('status=Optimal', 'status='+status).replace('executed=true','executed=false')
            stopped=stopped.replace('complete=true','complete=false').replace('actual_distance=20','actual_distance=0')
            valid=experiment.assess(stopped,dict(self.execution,exit=code),self.stage,20,'baseline')
            self.assertTrue(valid['validated']);self.assertFalse(valid['optimal']);self.assertFalse(valid['errors'])
            for altered in (stopped.replace('complete=false','complete=true'),
                            stopped.replace('actual_distance=0','actual_distance=20'),
                            stopped.replace('executed=false','executed=true',1),
                            stopped.replace('customers=[1] executed=false','customers=[1] executed=true'),
                            stopped.replace('SUMMARY complete=false solve_calls=1 actual_distance=0\n','')):
                with self.subTest(status=status, altered=altered):
                    result=experiment.assess(altered,dict(self.execution,exit=code),self.stage,20,'baseline')
                    self.assertTrue(result['errors']);self.assertFalse(result['optimal'])

    def test_old_false_completion_fixture_now_rejected(self):
        # Preserve the formerly accepted malformed example as a rejection test.
        log=self.log.replace('status=Optimal ub=20 lb=20','status=CutoffReached ub=NA lb=0')
        log=log.replace('ROUTE stage=0 start=0 customers=[1] executed=true\n','')
        result=experiment.assess(log,dict(self.execution,exit=1),self.stage,20,'baseline')
        self.assertTrue(result['errors']);self.assertFalse(result['optimal'])

    def test_cleanup_failure_cannot_claim_success(self):
        result=experiment.assess(self.log,dict(self.execution,stopReason='CleanupError',
            cleanupWarnings=['taskkill timeout']),self.stage,20,'baseline')
        self.assertTrue(result['errors']);self.assertFalse(result['optimal'])

    def test_wrong_cost_and_bound_fail(self):
        for log in (self.log.replace('ub=20','ub=19'),self.log.replace('lb=20','lb=21')):
            r=experiment.assess(log,self.execution,self.stage,20,'baseline')
            self.assertTrue(r['errors']);self.assertFalse(r['optimal'])

    def test_changed_profile_or_stage_fail(self):
        for log in (self.log.replace('"baseline"','"aligned"'),self.log.replace('time=0','time=1'),
                    self.log.replace('customers=[1]','customers=[2]',1)):
            r=experiment.assess(log,self.execution,self.stage,20,'baseline')
            self.assertTrue(r['errors'])

    def test_external_kill_before_final_record(self):
        r=experiment.assess('',dict(self.execution,exit=1,stopReason='ExternalTimeLimit'),self.stage,20,'baseline')
        self.assertFalse(r['optimal']);self.assertFalse(r['errors']);self.assertIsNone(r['ub'])

    def test_all_approved_original_families(self):
        for case in experiment.PRIMARY:
            expected='type1' if case[-3]=='1' else 'type2'
            self.assertEqual(experiment.family(case),expected)


class ProvenanceTests(unittest.TestCase):
    def test_audit_tools_copy_live_and_frozen_tamper(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);out=root/'batch';out.mkdir();tool=root/'audit.py';tool.write_text('# audit')
            hashes={str(tool):h.base.digest(tool)}
            with patch.object(h,'ROOT',root):
                record=experiment.freeze_audit_tools(out,hashes)
                experiment.verify_audit_tools(out,record)
                tool.write_text('# edited')
                with self.assertRaisesRegex(ValueError,'provenance'):
                    experiment.verify_audit_tools(out,record)
                with self.assertRaisesRegex(ValueError,'after import'):
                    experiment.freeze_audit_tools(root/'other',hashes)
                tool.write_text('# audit')
                (out/'audit-tools/audit.py').write_text('# edited frozen')
                with self.assertRaisesRegex(ValueError,'provenance'):
                    experiment.verify_audit_tools(out,record)

    def test_input_hashes_precede_execution_and_detect_all_changes(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);out=root/'batch';out.mkdir()
            source=root/'reference/instance/solomon-100/In/c101.txt';source.parent.mkdir(parents=True)
            source.write_text('original seven-column data')
            with patch.object(h,'ROOT',root), patch.object(experiment.solomon,'input_data',return_value=('eight-column data',{'test':True})) as convert:
                records,stages=experiment.freeze_inputs(out,['c101']);record=records['c101']
                self.assertEqual(stages['c101'],{'test':True})
                convert.assert_called_once_with(out/'original-inputs/c101.txt')
                self.assertEqual(record['sourceHash'],record['originalHash'])
                experiment.verify_input(out,record)
                for path in (source,out/record['original'],out/record['dvrp']):
                    before=path.read_bytes();path.write_bytes(b'changed')
                    with self.assertRaisesRegex(ValueError,'Frozen input'):
                        experiment.verify_input(out,record)
                    path.write_bytes(before)
                experiment.verify_input(out,record)


class CleanupTests(unittest.TestCase):
    class Child:
        pid=123
        def __init__(self):self.alive=True;self.kills=0;self.waits=0
        def poll(self):return None if self.alive else -9
        def kill(self):self.kills+=1;self.alive=False
        def wait(self,timeout):
            self.waits+=1
            if self.alive:raise subprocess.TimeoutExpired('child',timeout)
            return -9

    def test_taskkill_timeout_or_launch_failure_still_reaps_child(self):
        for failure in (subprocess.TimeoutExpired('taskkill',15),OSError('launch failed')):
            child=self.Child()
            with patch.object(h.base.os,'name','nt'),patch.object(h.base.subprocess,'run',side_effect=failure):
                warnings=h.base.stop_process(child)
            self.assertFalse(child.alive);self.assertEqual((child.kills,child.waits),(1,1))
            self.assertTrue(warnings)

    def test_second_interrupt_still_reaps_child(self):
        child=self.Child()
        with patch.object(h.base.os,'name','nt'),patch.object(h.base.subprocess,'run',side_effect=KeyboardInterrupt()):
            with self.assertRaises(KeyboardInterrupt):h.base.stop_process(child)
        self.assertFalse(child.alive);self.assertEqual((child.kills,child.waits),(1,1))

    def test_finished_process_is_waited_without_killing(self):
        child=self.Child();child.alive=False
        with patch.object(h.base.subprocess,'run') as taskkill:
            self.assertEqual(h.base.stop_process(child),[])
            taskkill.assert_not_called()
        self.assertEqual((child.kills,child.waits),(0,1))


if __name__ == '__main__':
    unittest.main()
