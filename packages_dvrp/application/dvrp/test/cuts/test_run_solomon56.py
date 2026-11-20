"""Run with python test_run_solomon56.py; no solver required."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
import run_solomon56 as batch

STAGE = dict(customers={1: [1, 0, 1, 0, 20, 0], 2: [2, 0, 1, 0, 20, 0]},
             starts={0: [0, 0, 0, 2]}, depot=[0, 0, 30])
GOOD = 'SOLVE status=Optimal ub=4 lb=4 seconds=.01\nROUTE start=0 customers=[1,2]\n'


class BenchmarkTests(unittest.TestCase):
    def assess(self, log=GOOD, code=0, reference=4, reason=None):
        return batch.assess(batch.parse_result(log, code, reason), log, STAGE, reference)

    def test_all_56_inputs_and_references(self):
        self.assertEqual(len(batch.CASES), 56)
        refs = batch.references(batch.ROOT/'reference/benchmark-reference/benchmark-reference.csv')
        self.assertEqual(refs['rc201'], 1261.8)
        for name in batch.CASES:
            source = batch.ROOT/f'reference/instance/solomon-100/In/{name}.txt'
            text, stage = batch.input_data(source)
            original = [line.split() for line in source.read_text().splitlines()
                        if len(line.split()) == 7 and line.split()[0].isdigit()]
            generated = [line.split() for line in text.splitlines()
                         if len(line.split()) == 8 and line.split()[0].isdigit()]
            self.assertEqual([r[:7] for r in generated], original)
            self.assertTrue(all(r[7] == '0' for r in generated))
            self.assertEqual(len(stage['customers']), 100)
            self.assertIn('DISCLOSURE_TIME', text)

    def test_optimal_independently_valid(self):
        r = self.assess()
        self.assertEqual(r['errors'], [])
        self.assertTrue(r['provenOptimal'] and r['validated'] and r['benchmarkMatch'])

    def test_feasible_timeout_not_solved_even_if_reference_matches(self):
        r = self.assess(GOOD.replace('Optimal', 'TimeLimit').replace('lb=4', 'lb=3'), 4)
        self.assertTrue(r['validated'] and r['benchmarkMatch'])
        self.assertFalse(r['provenOptimal'])
        self.assertEqual(batch.totals([r], 56)['unfinishedWithIncumbent'], 1)

    def test_resource_and_external_limits_not_infeasible(self):
        for log, code, reason in [('', -1, 'ExternalTimeLimit'), ('', -1, 'ExternalMemoryLimit'),
                                 ('SOLVE status=ResourceLimit ub=null lb=0', 4, None)]:
            r = self.assess(log, code, reason=reason)
            self.assertFalse(r['provenOptimal'])
            self.assertEqual(r['errors'], [])

    def test_invalid_witnesses(self):
        for sequence in ('[1,1,2]', '[1]', '[1,3]', '[]'):
            r = self.assess(GOOD.replace('[1,2]', sequence))
            self.assertTrue(r['errors'])
            self.assertFalse(r['provenOptimal'])

    def test_invalid_resource_or_cost(self):
        for log in (GOOD.replace('ub=4', 'ub=3'), GOOD.replace('start=0', 'start=9')):
            self.assertTrue(self.assess(log)['errors'])
        stage = dict(STAGE, starts={0: [0, 0, 0, 1]})
        r = batch.assess(batch.parse_result(GOOD, 0), GOOD, stage, 4)
        self.assertTrue(r['errors'])
        stage = dict(STAGE, depot=[0, 0, 3])
        self.assertTrue(batch.assess(batch.parse_result(GOOD, 0), GOOD, stage, 4)['errors'])
        stage = dict(STAGE, customers={**STAGE['customers'], 2: [2, 0, 1, 0, 1, 0]})
        self.assertTrue(batch.assess(batch.parse_result(GOOD, 0), GOOD, stage, 4)['errors'])

    def test_no_false_optimal(self):
        for log, code in [(GOOD.replace('lb=4', 'lb=3'), 0), (GOOD, 4),
                          (GOOD.replace('lb=4', 'lb=5'), 0), (GOOD.split('ROUTE')[0], 0),
                          (GOOD.replace('ub=4', 'ub=nan'), 0), (GOOD.replace('lb=4', 'lb=inf'), 0),
                          (GOOD.replace('seconds=.01', 'seconds=bad'), 0)]:
            self.assertFalse(self.assess(log, code)['provenOptimal'])

    def test_reference_is_separate_from_bp(self):
        for reference in (3, 5):
            r = self.assess(reference=reference)
            self.assertTrue(r['provenOptimal'] and r['referenceReview'])
            self.assertFalse(r['benchmarkMatch'])
        r = self.assess(GOOD.replace('Optimal', 'TimeLimit').replace('lb=4', 'lb=2'), 4, 3)
        self.assertFalse(r['referenceReview'])  # A worse incomplete incumbent is ordinary.

    def test_missing_or_multiple_status_is_an_error(self):
        self.assertTrue(self.assess('', 1)['errors'])
        self.assertTrue(self.assess(GOOD + GOOD.split('ROUTE')[0])['errors'])
        self.assertTrue(self.assess(GOOD.replace('Optimal', 'Infeasible'), 4)['errors'])

    def test_resume_and_tamper_detection(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            self.assertEqual(batch.load_results(out, ['c101']), [])
            r = self.assess(); r.update(case='c101', log='c101.log', stderr='c101.err')
            for key in ('log', 'stderr'):
                (out/r[key]).write_text(GOOD if key == 'log' else '')
                r[key+'Hash'] = batch.digest(out/r[key])
            results = out/'results.jsonl'
            results.write_text(json.dumps(r)+'\n', encoding='utf-8')
            self.assertEqual(len(batch.load_results(out, ['c101'])), 1)
            with self.assertRaises(ValueError):
                batch.load_results(out, ['r101'])
            results.write_text((json.dumps(r)+'\n')*2, encoding='utf-8')
            with self.assertRaises(ValueError):
                batch.load_results(out, ['c101'])
            results.write_text(json.dumps(r)+'\n', encoding='utf-8')
            (out/r['log']).write_text('changed')
            with self.assertRaises(ValueError):
                batch.load_results(out, ['c101'])

    def test_reports_and_counts(self):
        rows = [self.assess(), self.assess(GOOD.replace('Optimal', 'TimeLimit').replace('lb=4', 'lb=2'), 4)]
        for n, r in enumerate(rows):
            r.update(case=str(n), wallSeconds=.02)
        s = batch.totals(rows, 56)
        self.assertEqual((s['provenOptimal'], s['verifiedIncumbents'], s['pending']), (1, 2, 54))
        with tempfile.TemporaryDirectory() as tmp:
            batch.save_summary(Path(tmp), rows, dict(cases=batch.CASES, cuts='off', backend='plain', scope='root', seconds=300, maxLabels=4000000))
            self.assertEqual(json.loads((Path(tmp)/'summary.json').read_text())['provenOptimal'], 1)
            self.assertTrue((Path(tmp)/'results.csv').read_bytes().startswith(b'\xef\xbb\xbf'))
            self.assertIn('4000000', (Path(tmp)/'summary.md').read_text(encoding='utf-8'))

    def test_actual_process_success_and_hard_timeout(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            r, log = batch.run_process([sys.executable, '-c', f'print({GOOD!r})'], out, 'ok', 5, 6144)
            self.assertTrue(batch.assess(r, log, STAGE, 4)['provenOptimal'])
            r, _ = batch.run_process([sys.executable, '-c', 'import time; time.sleep(10)'], out, 'timeout', .15, 6144)
            self.assertEqual(r['status'], 'ExternalTimeLimit')
            self.assertLess(r['wallSeconds'], 3)
            self.assertFalse((out/'active.json').exists())

    def test_keyboard_interrupt_reaps_only_own_child(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            spawned = []
            popen = subprocess.Popen
            def capture(*args, **kwargs):
                p = popen(*args, **kwargs); spawned.append(p); return p
            with patch.object(batch.subprocess, 'Popen', side_effect=capture), \
                    patch.object(batch.time, 'sleep', side_effect=KeyboardInterrupt):
                with self.assertRaises(KeyboardInterrupt):
                    batch.run_process([sys.executable, '-c', 'import time; time.sleep(10)'], out, 'interrupt', 5, 6144)
            self.assertIsNotNone(spawned[0].poll())
            self.assertFalse((out/'active.json').exists())

    def test_optimized_python_refused(self):
        result = subprocess.run([sys.executable, '-O', str(Path(batch.__file__)), '--cases', 'c101'],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn('Do not use python -O', result.stderr)

    def test_partial_resume_skips_finished_and_checks_configuration(self):
        # Exercise the real main/resume/report path without spending BP minutes.
        with tempfile.TemporaryDirectory(dir=batch.ROOT/'build') as tmp:
            out = Path(tmp)/'run'
            config = dict(cases=['c101', 'c102'], backend='plain', cuts='off', scope='root',
                          seconds=3., memoryMiB=6144.)
            def build(args, directory):
                binary = directory/'bin'; binary.mkdir()
                exe = binary/'fake.exe'; exe.write_bytes(b'fake-for-unit-test')
                return exe
            calls = []
            def run(command, directory, name, seconds, memory):
                self.assertEqual(command[-1], '4000000')
                calls.append(name)
                if name == 'c102' and calls.count('c102') == 1:
                    raise KeyboardInterrupt
                log = GOOD.replace('seconds=', 'max_labels=4000000 seconds=')
                (directory/f'{name}.log').write_text(log)
                (directory/f'{name}.err').write_text('')
                row = batch.parse_result(log, 0)
                row.update(wallSeconds=.01, log=f'{name}.log', stderr=f'{name}.err')
                return row, log
            argv = [batch.__file__, '--cases', 'c101,c102', '--seconds', '3', '--output', str(out)]
            with patch.object(batch, 'build_program', side_effect=build), \
                    patch.object(batch, 'input_data', return_value=('fixture\n', STAGE)), \
                    patch.object(batch, 'references', return_value={n: 4 for n in batch.CASES}), \
                    patch.object(batch, 'evidence_hashes', return_value={}), \
                    patch.object(batch, 'run_process', side_effect=run), \
                    patch('sys.stdout', new_callable=__import__('io').StringIO):
                with patch.object(sys, 'argv', argv):
                    self.assertEqual(batch.main(), 130)
                self.assertFalse((out/'run.lock').exists())
                self.assertEqual(len(batch.load_results(out, config['cases'])), 1)
                metadata = json.loads((out/'metadata.json').read_text())
                self.assertEqual(metadata['maxLabels'], 4000000)
                self.assertEqual(metadata['config']['maxLabels'], 4000000)
                with patch.object(sys, 'argv', argv+['--resume', '--cuts', 'lm']):
                    with self.assertRaisesRegex(ValueError, 'Configuration/source/input changed'):
                        batch.main()
                with patch.object(sys, 'argv', argv+['--resume', '--max-labels', '200000']):
                    with self.assertRaisesRegex(ValueError, 'Configuration/source/input changed'):
                        batch.main()
                with patch.object(sys, 'argv', argv+['--resume']):
                    self.assertEqual(batch.main(), 0)
                self.assertEqual(calls, ['c101', 'c102', 'c102'])
                self.assertEqual(len(batch.load_results(out, config['cases'])), 2)

    def test_invalid_label_budget_refused_before_build(self):
        for value in ('0', '-1', '4000001', '1.5', 'abc'):
            with self.subTest(value=value), patch.object(batch, 'build_program') as build, \
                    patch.object(sys, 'argv', [batch.__file__, '--max-labels', value]), \
                    patch('sys.stderr', new_callable=__import__('io').StringIO):
                with self.assertRaises(SystemExit) as error:
                    batch.main()
                self.assertEqual(error.exception.code, 2)
                build.assert_not_called()

    def test_explicit_budget_and_runtime_mismatch(self):
        for reported in (200000, 4000000, None):
            with self.subTest(reported=reported), tempfile.TemporaryDirectory(dir=batch.ROOT/'build') as tmp:
                out = Path(tmp)/'run'
                def build(args, directory):
                    self.assertEqual(args.max_labels, 200000)
                    binary = directory/'bin'; binary.mkdir()
                    exe = binary/'fake.exe'; exe.write_bytes(b'fake'); return exe
                def run(command, directory, name, seconds, memory):
                    self.assertEqual(command[-1], '200000')
                    log = GOOD if reported is None else GOOD.replace('seconds=', f'max_labels={reported} seconds=')
                    (directory/f'{name}.log').write_text(log); (directory/f'{name}.err').write_text('')
                    row = batch.parse_result(log, 0)
                    row.update(wallSeconds=.01, log=f'{name}.log', stderr=f'{name}.err')
                    return row, log
                with patch.object(batch, 'build_program', side_effect=build), \
                        patch.object(batch, 'run_process', side_effect=run), \
                        patch.object(batch, 'input_data', return_value=('fixture\n', STAGE)), \
                        patch.object(batch, 'references', return_value={n: 4 for n in batch.CASES}), \
                        patch.object(batch, 'evidence_hashes', return_value={}), \
                        patch.object(sys, 'argv', [batch.__file__, '--cases', 'c101', '--max-labels', '200000', '--output', str(out)]), \
                        patch('sys.stdout', new_callable=__import__('io').StringIO):
                    self.assertEqual(batch.main(), 0 if reported == 200000 else 2)
                self.assertEqual(json.loads((out/'metadata.json').read_text())['maxLabels'], 200000)


if __name__ == '__main__':
    unittest.main(verbosity=2)
