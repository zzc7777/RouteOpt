"""Tool tests, not solver performance tests. Run this file with ordinary Python."""
import argparse
import copy
import importlib.util
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('routeopt_baseline', Path(__file__).with_name('run_routeopt_baseline.py'))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)

STAGE = dict(customers={1: [1, 0, 1, 0, 10, 0], 2: [2, 0, 1, 0, 10, 0]},
             starts={0: [0, 0, 0, 2]}, depot=[0, 0, 10])


def log(routes='1-2', ub='4', lb='4', case='c101'):
    return (f'node: LB=999\n\x1b[32m<Instance: {case}>\n<Solution>\n{routes}\n'
            f'<UB= {ub}>\n<LB= {lb}>\n<Elapsed Time= 0.123>\n'
            '<Nodes Explored= 3>\n<Global Gap= 0%>\x1b[0m\n')


class BaselineTest(unittest.TestCase):
    def setUp(self):
        folder = b.ROOT/'build'
        folder.mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix='基线 tool ', dir=folder)
        self.out = Path(self.temp.name)
        self.addCleanup(self.temp.cleanup)
        self.config = dict(cases=['c101'], repeats=3, seconds=300., memoryMiB=6144.)

    def assess(self, text=None, code=0, reason=None, reference=4., stage=None):
        return b.assess(text if text is not None else log(), code, reason, stage or STAGE, reference, 'c101')

    def record(self, rep=1, text=None, code=0, reason=None):
        row = self.assess(text, code, reason)
        row.update(case='c101', repeat=rep, attempt=f'runs/c101-r{rep}/a001',
                   wallSeconds=float(rep), peakMiB=10., evidence={})
        return row

    def test_optimal_and_global_block_only(self):
        r = self.assess()
        self.assertEqual(r['status'], 'Optimal')
        self.assertEqual(r['lb'], 4)
        self.assertTrue(r['validated'] and r['optimal'] and r['referenceMatch'])
        self.assertFalse(r['review'])

    def test_nonzero_exit_cannot_be_optimal(self):
        r = self.assess(code=1)
        self.assertEqual(r['status'], 'ProcessError')
        self.assertTrue(r['validated'] and r['review'])
        self.assertFalse(r['optimal'])

    def test_external_timeout_with_witness(self):
        r = self.assess(code=-1, reason='ExternalTimeLimit')
        self.assertTrue(r['validated'])
        self.assertFalse(r['optimal'] or r['review'])
        self.assertEqual(r['status'], 'ExternalTimeLimit')

    def test_external_timeout_without_output(self):
        r = self.assess('', -1, 'ExternalTimeLimit')
        self.assertIsNone(r['ub'])
        self.assertIsNone(r['lb'])
        self.assertIsNone(r['gap'])
        self.assertFalse(r['validated'] or r['review'])

    def test_internal_unfinished_is_not_infeasible(self):
        r = self.assess(log(lb='3'))
        self.assertEqual(r['status'], 'Incomplete')
        self.assertAlmostEqual(r['gap'], .25)
        self.assertFalse(r['review'])

    def test_missing_or_ambiguous_output(self):
        for text in ['', '<UB=4><LB=4>', log()+log(), log().replace('<Global Gap=', '<Other=')]:
            with self.subTest(text=text[:30]):
                r = self.assess(text)
                self.assertFalse(r['optimal'])
                self.assertTrue(r['review'])

    def test_nonfinite_and_invalid_numbers(self):
        for value in ['nan', 'inf', '-inf', 'bad', '-1']:
            for field in ['UB', 'LB', 'Elapsed Time', 'Nodes Explored']:
                with self.subTest(value=value, field=field):
                    text = b.re.sub('<'+field+r'= [^>]+>', '<'+field+'= '+value+'>', log())
                    r = self.assess(text)
                    self.assertTrue(r['review'])
                    json.dumps(r, allow_nan=False)

    def test_route_coverage_and_cost(self):
        for seq in ['1-1-2', '1', '1-3', '0-1-2', '1-x-2']:
            with self.subTest(seq=seq):
                self.assertTrue(self.assess(log(routes=seq))['review'])
        self.assertTrue(self.assess(log(ub='5', lb='5'))['review'])

    def test_capacity_time_and_return_audits(self):
        for kind in ('capacity', 'time', 'return'):
            stage = copy.deepcopy(STAGE)
            if kind == 'capacity': stage['starts'][0][3] = 1
            if kind == 'time': stage['customers'][2][4] = 1
            if kind == 'return': stage['depot'][2] = 3
            self.assertTrue(self.assess(stage=stage)['review'])

    def test_empty_solution_never_invents_incumbent(self):
        r = self.assess(log(routes='', ub='1000000', lb='0'))
        self.assertFalse(r['validated'] or r['optimal'])
        self.assertIsNone(r['ub'])
        self.assertIsNone(r['gap'])

    def test_wrong_instance_and_reversed_bounds(self):
        self.assertTrue(self.assess(log(case='rc201'))['review'])
        self.assertTrue(self.assess(log(lb='5'))['review'])

    def test_reference_review_separate_from_feasibility(self):
        r = self.assess(reference=3.)
        self.assertTrue(r['validated'] and r['review'])
        self.assertFalse(r['optimal'])
        r = self.assess(log(lb='2'), reference=3.)
        self.assertTrue(r['validated'])
        self.assertFalse(r['review'])  # unfinished, worse than reference is normal
        self.assertTrue(self.assess(log(lb='2'), reference=5.)['review'])

    def test_memory_reason_and_monitor_failure(self):
        self.assertFalse(self.assess('', -1, 'ExternalMemoryLimit')['review'])
        self.assertTrue(self.assess('', -1, 'MonitorError')['review'])

    def test_config_defaults_and_resume(self):
        args = argparse.Namespace(cases=None, seconds=None, repeats=None, memory_mib=None)
        c = b.configuration(args)
        self.assertEqual((len(c['cases']), c['repeats'], c['seconds']), (56, 3, 300))
        self.assertEqual(b.configuration(args, self.config), self.config)
        args.seconds = 30
        with self.assertRaises(ValueError): b.configuration(args, self.config)

    def test_invalid_config(self):
        for kwargs in [dict(cases='c101,c101'), dict(cases='c999'), dict(seconds=0),
                       dict(seconds=301), dict(seconds=math.nan), dict(memory_mib=math.inf), dict(repeats=0)]:
            args = argparse.Namespace(cases=None, seconds=None, repeats=None, memory_mib=None)
            args.__dict__.update(kwargs)
            with self.assertRaises(ValueError): b.configuration(args)

    def test_summary_no_survivor_only_median(self):
        rows = [self.record(1), self.record(2, '', -1, 'ExternalTimeLimit'), self.record(3)]
        s = b.summarize(rows, self.config)
        self.assertEqual(s['optimalRuns'], 2)
        self.assertTrue(s['complete'])  # batch finished, not all solved
        self.assertIsNone(s['cases'][0]['medianWallSeconds'])
        s = b.summarize([self.record(i) for i in (1, 2, 3)], self.config)
        self.assertEqual(s['cases'][0]['medianWallSeconds'], 2)

    def test_partial_and_interrupted_summary(self):
        rows = [self.record(1), self.record(2, '', -1, 'Interrupted')]
        s = b.summarize(rows, self.config)
        self.assertEqual(s['pending'], 2)
        self.assertEqual(s['interruptedAttempts'], 1)
        self.assertFalse(s['complete'])

    def test_checkpoint_roundtrip_and_tamper(self):
        rows = [self.record()]
        b.save_records(self.out, rows)
        self.assertEqual(b.load_records(self.out, self.config), rows)
        data = b.read_json(self.out/'checkpoint.json')
        data['rows'][0]['ub'] = 0
        b.dump(self.out/'checkpoint.json', data)
        with self.assertRaises(ValueError): b.load_records(self.out, self.config)

    def test_duplicate_and_unknown_results_rejected(self):
        for rows in [[self.record(), self.record()], [dict(self.record(), case='r101')],
                     [dict(self.record(), repeat=4)]]:
            b.save_records(self.out, rows)
            with self.assertRaises(ValueError): b.load_records(self.out, self.config)

    def test_interrupted_retry_and_review_gate(self):
        a, r = self.record(1, '', -1, 'Interrupted'), self.record()
        r['attempt'] = 'runs/c101-r1/a002'
        b.save_records(self.out, [a, r])
        self.assertEqual(len(b.load_records(self.out, self.config)), 2)
        r['review'] = True
        b.save_records(self.out, [a, r])
        with self.assertRaises(ValueError): b.load_records(self.out, self.config)

    def test_log_tamper_rejected(self):
        p = self.out/'test.log'
        p.write_text('original')
        row = self.record()
        row['evidence'] = {'test.log': b.digest(p)}
        b.save_records(self.out, [row])
        p.write_text('changed')
        with self.assertRaises(ValueError): b.load_records(self.out, self.config)

    def test_path_escape_and_hash_protection(self):
        with self.assertRaises(ValueError): b.child_path(self.out, '../escape')
        with self.assertRaises(ValueError): b.child_path(self.out, '.')
        p = self.out/'文件.txt'
        p.write_text('one')
        h = b.hashes(self.out, ['文件.txt'])
        self.assertEqual(b.changed(self.out, h), [])
        p.write_text('two')
        self.assertEqual(b.changed(self.out, h), ['文件.txt'])
        p.unlink()
        self.assertEqual(b.changed(self.out, h), ['文件.txt'])

    def test_lock_exclusion_and_release_after_failure(self):
        with self.assertRaisesRegex(ValueError, 'injected'):
            with b.run_lock(self.out):
                with self.assertRaises(ValueError):
                    with b.run_lock(self.out): pass
                raise ValueError('injected')
        self.assertFalse((self.out/'run.lock').exists())
        with b.run_lock(self.out): pass

    def test_atomic_old_file_survives_replace_failure(self):
        p = self.out/'result.json'
        b.dump(p, {'value': 1})
        with patch.object(Path, 'replace', side_effect=PermissionError('injected')):
            with self.assertRaises(PermissionError): b.dump(p, {'value': 2})
        self.assertEqual(b.read_json(p), {'value': 1})

    def test_json_nonfinite_rejected(self):
        p = self.out/'bad.json'
        p.write_text('{"value": NaN}')
        with self.assertRaises(ValueError): b.read_json(p)

    def test_input_and_all_reference_names(self):
        stage = b.load_input(b.ROOT/'reference/instance/solomon-100/In/c101.txt')
        self.assertEqual(len(stage['customers']), 100)
        ref = b.references(b.ROOT/'reference/benchmark-reference/benchmark-reference.csv')
        self.assertEqual(len(ref), 56)
        self.assertAlmostEqual(ref['rc201'], 1261.8)
        with self.assertRaises(ValueError): b.load_input(b.ROOT/'reference/instance/solomon-100/In/c101.txt', 5)

    def test_manifest_tamper_and_frozen_changes(self):
        (self.out/'frozen.txt').write_text('one')
        m = dict(schema=b.SCHEMA, frozen=b.hashes(self.out, ['frozen.txt']),
                 tools={}, externalDependencies={}, host=b.host_info())
        b.dump(self.out/'manifest.json', m)
        b.atomic_text(self.out/'manifest.sha256', b.digest(self.out/'manifest.json')+'\n')
        b.verify_manifest(self.out, m)
        (self.out/'frozen.txt').write_text('two')
        with self.assertRaises(ValueError): b.verify_manifest(self.out, m)
        b.dump(self.out/'manifest.json', dict(m, schema=999))
        with self.assertRaises(ValueError): b.verify_manifest(self.out, m)

    def test_real_fake_process_completion(self):
        r = b.run_process([sys.executable, '-c', "print('fake')"], self.out, 10, 1000, lambda p: 1.)
        self.assertEqual(r['exit'], 0)
        self.assertIsNone(r['stopReason'])
        self.assertIn('fake', (self.out/'stdout.log').read_text())

    def test_real_fake_process_timeout(self):
        r = b.run_process([sys.executable, '-c', 'import time; time.sleep(10)'], self.out, .05, 1000, lambda p: 1.)
        self.assertEqual(r['stopReason'], 'ExternalTimeLimit')
        self.assertIsNotNone(r['exit'])
        self.assertLess(r['wallSeconds'], 5)

    def test_memory_cancel_and_keyboard_interrupt(self):
        for kind in ('memory', 'interrupt', 'monitor'):
            with self.subTest(kind=kind):
                def memory(p):
                    if kind == 'interrupt': raise KeyboardInterrupt()
                    if kind == 'monitor': raise OSError('injected')
                    return 1001.
                r = b.run_process([sys.executable, '-c', 'import time; time.sleep(10)'], self.out, 5, 1000, memory)
                self.assertEqual(r['stopReason'], dict(memory='ExternalMemoryLimit', interrupt='Interrupted', monitor='MonitorError')[kind])
                self.assertIsNotNone(r['exit'])

    def test_runner_cleanup_on_unexpected_exception(self):
        def memory(p): raise RuntimeError('injected')
        with self.assertRaises(RuntimeError):
            b.run_process([sys.executable, '-c', 'import time; time.sleep(10)'], self.out, 5, 1000, memory)
        # On Windows the process handle has been waited; the child cannot hold the log open.
        (self.out/'stdout.log').unlink()

    def test_summary_files_and_resume_without_derived_jsonl(self):
        rows = [self.record(i) for i in (1, 2, 3)]
        b.save_records(self.out, rows)
        b.save_summary(self.out, rows, dict(config=self.config, created='test', head='test'))
        self.assertTrue((self.out/'summary.md').is_file())
        self.assertEqual(b.read_json(self.out/'summary.json')['allRepeatsOptimalCases'], 1)
        (self.out/'results.jsonl').unlink()
        self.assertEqual(b.load_records(self.out, self.config), rows)

    def test_integrity_failure_invalidates_complete_report(self):
        rows = [self.record(i) for i in (1, 2, 3)]
        b.dump(self.out/'integrity.json', dict(changed=['packages/fake.cpp'], frozenError=None))
        b.save_summary(self.out, rows, dict(config=self.config, created='test', head='test'))
        summary = b.read_json(self.out/'summary.json')
        self.assertFalse(summary['complete'])
        self.assertTrue(summary['review'])

    def test_host_change_rejects_resume(self):
        m = dict(schema=b.SCHEMA, frozen={}, tools={}, externalDependencies={}, host=b.host_info())
        b.dump(self.out/'manifest.json', m)
        b.atomic_text(self.out/'manifest.sha256', b.digest(self.out/'manifest.json')+'\n')
        host = dict(m['host'], powerPlan='different')
        with patch.object(b, 'host_info', return_value=host):
            with self.assertRaisesRegex(ValueError, 'Host environment'): b.verify_manifest(self.out, m)

    def test_build_failure_still_checks_originals_and_unlocks(self):
        protected = self.out/'protected.txt'
        protected.write_text('before')
        h = b.hashes(self.out, ['protected.txt'])
        def failed_build(*args):
            protected.write_text('after')
            raise ValueError('fake build failure')
        with patch.object(b, 'ROOT', self.out), patch.object(b, 'git', return_value='dvrp'), \
                patch.object(b, 'inventory', return_value=([], h)), \
                patch.object(b, 'freeze_build', side_effect=failed_build):
            with self.assertRaisesRegex(ValueError, 'Original or frozen'):
                b.main(['--output', 'build/fail', '--cases', 'c101', '--repeats', '1'])
        self.assertFalse((self.out/'build/fail/run.lock').exists())
        self.assertEqual(b.read_json(self.out/'build/fail/integrity.json')['changed'], ['protected.txt'])

    def test_profile_drift_is_rejected_not_patched(self):
        path = self.out/'packages/application/cvrp/src/main/include/cvrp_macro.hpp'
        path.parent.mkdir(parents=True)
        original = (b.ROOT/'packages/application/cvrp/src/main/include/cvrp_macro.hpp').read_text(encoding='utf-8')
        path.write_text(original, encoding='utf-8')
        b.check_profile(self.out)
        bad = original.replace('NUM_THREADS_LP = 1;', 'NUM_THREADS_LP = 2;')
        path.write_text(bad, encoding='utf-8')
        with self.assertRaises(ValueError): b.check_profile(self.out)
        self.assertEqual(path.read_text(encoding='utf-8'), bad)

    def test_all_56_inputs_are_complete_and_auditable(self):
        reference = b.references(b.ROOT/'reference/benchmark-reference/benchmark-reference.csv')
        self.assertEqual(len(set(b.CASES)), 56)
        for case in b.CASES:
            with self.subTest(case=case):
                stage = b.load_input(b.ROOT/f'reference/instance/solomon-100/In/{case}.txt')
                self.assertEqual(set(stage['customers']), set(range(1, 101)))
                self.assertEqual(set(stage['starts']), {0})
                self.assertGreater(reference[case], 0)


if __name__ == '__main__':
    unittest.main(verbosity=2)
