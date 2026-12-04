"""Deterministic harness tests: no CPLEX, build, long solver run or source edit."""
import argparse
from contextlib import ExitStack, redirect_stderr, redirect_stdout
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_static_gap as h
import static_gap_baseline as original


HOST = dict(platform='test-windows', cpu='test', logicalCpus=1,
            powerPlan='fixed', python='test-python')


def args(**values):
    base = dict(cases=None, repeats=None, seconds=None, memory_mib=None)
    base.update(values)
    return argparse.Namespace(**base)


def stage():
    return dict(customers={i: [1, 0, 1, 0, 100, 0] for i in range(1, 101)},
                starts={0: [0, 0, 0, 1000]}, depot=[0, 0, 100])


def log(status='Optimal', witness=True, **overrides):
    values = dict(status=status, ub=2 if witness else 'null', lb=2 if status == 'Optimal' else 0,
                  seconds=1, nodes_solved=1, **h.ECHO)
    values.update(overrides)
    lines = ['PROFILE customers=100 strategy=2 backend=1 cuts=3 cut_scope=1 ng=1 ng_initial_size=8 layered=1 batch_size=16 '
             'backward_sharing=1 bucket_cache=1 inherit_routes=1 external_starts=0 meeting_fraction=0.5 internal_seconds=299',
             'STAGE time=0 external_starts=0',
             'SOLVE ' + ' '.join(f'{k}={v}' for k, v in values.items())]
    if witness:
        lines += ['ROUTE start=0 customers=[' + ','.join(str(i) for i in range(1, 101)) + ']']
    lines += ['SUMMARY solve_calls=1 complete=' + str(status == 'Optimal').lower()]
    return '\n'.join(lines) + '\n'


def metrics(code=0, reason=None):
    return dict(exit=code, stopReason=reason, wallSeconds=1., peakMiB=20.)


def assessed(text=None, code=0, reason=None, reference=2):
    return h.assess_dvrp(log() if text is None else text, metrics(code, reason), stage(), reference)


def row(engine='dvrp', repeat=1, optimal=True, case='c101'):
    return dict(key=f'{case}-{engine}-r{repeat}', case=case, engine=engine, repeat=repeat,
                status='Optimal' if optimal else 'TimeLimit', optimal=optimal,
                validated=optimal, review=False, ub=2. if optimal else None,
                lb=2. if optimal else 0., wallSeconds=10., nodes=1, peakMiB=10.,
                referenceMatch=optimal, errors=[], work=f'runs/{engine}-{repeat}', evidence={})


def publish_ready(out):
    sha = h.b.digest(out/'manifest.json')
    h.b.atomic_text(out/'manifest.sha256', sha+'\n')
    h.b.dump(out/'ready.json', dict(manifestSha256=sha))


class ConfigTests(unittest.TestCase):
    def test_defaults_are_36_unique_runs(self):
        cfg = h.config(args())
        jobs = list(h.schedule(cfg))
        self.assertEqual((cfg['repeats'], cfg['seconds'], cfg['memoryMiB']), (3, 300, 6144))
        self.assertEqual(len(jobs), 36)
        self.assertEqual(len({job[3] for job in jobs}), 36)
        self.assertEqual(jobs[0][1], 'routeopt')
        self.assertEqual(jobs[12][1], 'dvrp')

    def test_case_subset_and_normalization(self):
        self.assertEqual(h.config(args(cases=' C101,rc201 '))['cases'], ['c101', 'rc201'])
        for cases in ('', 'c101,c101', 'r208', '../c101', 'all'):
            with self.subTest(cases=cases), self.assertRaises(ValueError):
                h.config(args(cases=cases))

    def test_nonfinite_and_invalid_budgets(self):
        for key, values in [('seconds', [float('nan'), float('inf'), -1, 0, 1, 301]),
                            ('memory_mib', [float('nan'), float('inf'), -1, 127, 6145]),
                            ('repeats', [0, -1, 11])]:
            for value in values:
                with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                    h.config(args(**{key: value}))

    def test_resume_retains_saved_config_and_rejects_changes(self):
        saved = h.config(args(cases='c101', repeats=1, seconds=10))
        self.assertEqual(h.config(args(), saved), saved)
        self.assertEqual(h.config(args(cases='c101', seconds=10), saved), saved)
        for change in (dict(cases='c201'), dict(seconds=300), dict(repeats=2), dict(memory_mib=2048)):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, 'Resume configuration'):
                h.config(args(**change), saved)

    def test_command_has_all_overrides_and_no_known_ub(self):
        cmd = h.dvrp_command(Path('app.exe'), Path('data.txt'), 300)
        self.assertEqual(len(cmd), 24)
        self.assertEqual(cmd[3], '299')
        self.assertEqual(cmd[4:10], ['arc', 'bucket', 'both', 'tree', '4000000', 'bidirectional'])
        self.assertEqual(cmd[-7:], ['staboff', 'pooloff', 'safeoff', 'node', 'shrinkoff', 'branch-off', 'lp-off'])
        self.assertNotIn('-u', cmd)


class AssessmentTests(unittest.TestCase):
    def test_valid_solution_is_independently_checked(self):
        result = assessed()
        self.assertTrue(result['validated'])
        self.assertTrue(result['optimal'])
        self.assertFalse(result['review'])
        self.assertEqual(result['errors'], [])

    def test_internal_time_limit_with_and_without_witness(self):
        for witness in (True, False):
            with self.subTest(witness=witness):
                result = assessed(log('TimeLimit', witness=witness), code=4)
                self.assertFalse(result['optimal'])
                self.assertFalse(result['review'])
                self.assertEqual(result['validated'], witness)
                self.assertEqual(result['status'], 'TimeLimit')

    def test_external_limit_never_claims_optimal_even_with_final_output(self):
        result = assessed(log(), code=-9, reason='ExternalTimeLimit')
        self.assertFalse(result['optimal'])
        self.assertTrue(result['validated'])
        self.assertEqual(result['status'], 'ExternalTimeLimit')
        missing = assessed('PROFILE customers=100\n', code=-9, reason='ExternalTimeLimit')
        self.assertFalse(missing['validated'])
        self.assertFalse(missing['review'])
        self.assertIsNone(missing.get('ub'))
        self.assertIsNone(missing.get('exact_seconds'))

    def test_error_exit_and_monitor_failure_require_review(self):
        self.assertTrue(assessed('', code=1)['review'])
        self.assertTrue(assessed('', code=-9, reason='MonitorError')['review'])
        self.assertTrue(assessed(log('TimeLimit'), code=0)['review'])

    def test_wrong_or_repeated_customer_and_wrong_cost_fail(self):
        texts = [log().replace('1,2,3,', '1,1,3,'), log().replace(',100]', ']'), log(ub=3, lb=3)]
        for text in texts:
            with self.subTest(text=text[:80]):
                result = assessed(text)
                self.assertTrue(result['review'])
                self.assertFalse(result['validated'])
                self.assertFalse(result['optimal'])

    def test_reference_difference_is_review_not_new_truth(self):
        result = assessed(reference=3)
        self.assertTrue(result['validated'])
        self.assertTrue(result['review'])
        self.assertFalse(result['optimal'])
        self.assertFalse(result['referenceMatch'])

    def test_numeric_nan_and_invalid_bounds_are_rejected(self):
        for text in (log(exact_seconds='nan'), log(lb=3), log(ub='nan')):
            with self.subTest(text=text[:80]):
                self.assertTrue(assessed(text)['review'])

    def test_profile_controls_must_be_echoed(self):
        for key, value in h.ECHO.items():
            with self.subTest(field=key):
                result = assessed(log(**{key: value + 1}))
                self.assertTrue(result['review'])
                self.assertFalse(result['provenOptimal'])
        for field in ('strategy=2', 'backend=1', 'cuts=3', 'cut_scope=1',
                      'ng=1', 'ng_initial_size=8', 'layered=1', 'batch_size=16', 'customers=100',
                      'backward_sharing=1', 'bucket_cache=1', 'inherit_routes=1', 'external_starts=0', 'meeting_fraction=0.5'):
            with self.subTest(field=field):
                self.assertTrue(assessed(log().replace(field, field.split('=')[0]+'=99', 1))['review'])

    def test_ambiguous_or_missing_records_require_review(self):
        text = log()
        for changed in (text + text, text.replace('PROFILE ', 'OTHER ', 1),
                        text.replace('STAGE ', 'OTHER ', 1), text.replace('SUMMARY ', 'OTHER ', 1)):
            with self.subTest(text=changed[:80]):
                self.assertTrue(assessed(changed)['review'])

    def test_cross_program_bound_and_optimum_conflicts(self):
        good = row('routeopt')
        other = row('dvrp', optimal=False)
        other['lb'] = 3
        self.assertTrue(h.cross_errors([good, other]))
        other = row('dvrp')
        other.update(ub=3, lb=1)
        self.assertTrue(h.cross_errors([good, other]))
        other = row('dvrp', optimal=False)
        other.update(ub=4, lb=1, validated=True)
        self.assertEqual(h.cross_errors([good, other]), [])


class FilesAndReportsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def manifest(self, cfg=None):
        frozen = self.root/'frozen.txt'
        frozen.write_text('original', encoding='utf-8')
        manifest = dict(schema=h.SCHEMA, config=cfg or h.config(args(cases='c101', repeats=1)),
                        profile=h.PROFILE, frozen={'frozen.txt': h.b.digest(frozen)}, toolHashes={},
                        host=HOST, protected={})
        h.b.dump(self.root/'manifest.json', manifest)
        publish_ready(self.root)
        return manifest

    def test_freeze_rejects_modified_artifact_and_manifest(self):
        manifest = self.manifest()
        with mock.patch.object(h.b, 'host_info', return_value=HOST):
            h.verify(self.root, manifest)
            (self.root/'frozen.txt').write_text('changed', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'Frozen'):
                h.verify(self.root, manifest)
        manifest = self.manifest()
        (self.root/'manifest.json').write_text('{}', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'Manifest checksum'):
            h.verify(self.root, manifest)

    def test_power_plan_change_stops_resume(self):
        manifest = self.manifest()
        with mock.patch.object(h.b, 'host_info', return_value=dict(HOST, powerPlan='new')):
            with self.assertRaisesRegex(ValueError, 'Host setting changed'):
                h.verify(self.root, manifest)

    def test_invalid_completion_marker_stops_resume(self):
        manifest = self.manifest()
        h.b.dump(self.root/'ready.json', dict(manifestSha256='incorrect'))
        with self.assertRaisesRegex(ValueError, 'completion marker'):
            h.verify(self.root, manifest)

    def test_checkpoint_and_raw_log_integrity(self):
        value = row()
        work = self.root/value['work']
        work.mkdir(parents=True)
        (work/'stdout.log').write_text(log(), encoding='utf-8')
        value['evidence'] = {'stdout.log': h.b.digest(work/'stdout.log')}
        h.b.save_records(self.root, [value])
        self.assertEqual(h.load_rows(self.root), [value])
        (work/'stdout.log').write_text('changed', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'raw evidence'):
            h.load_rows(self.root)
        checkpoint = h.b.read_json(self.root/'checkpoint.json')
        checkpoint['rows'][0]['ub'] = 999
        h.b.dump(self.root/'checkpoint.json', checkpoint)
        with self.assertRaisesRegex(ValueError, 'checksum'):
            h.load_rows(self.root)

    def test_duplicate_checkpoint_and_escaping_path_rejected(self):
        value = row()
        h.b.save_records(self.root, [value, value])
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            h.load_rows(self.root)
        value['work'] = '../escape'
        h.b.save_records(self.root, [value])
        with self.assertRaises(ValueError):
            h.load_rows(self.root)
        for name in ('../escape', '.', str(self.root.parent/'escape')):
            with self.subTest(name=name), self.assertRaises(ValueError):
                original._child(self.root, name)

    def test_checkpoint_run_must_match_saved_schedule(self):
        manifest = self.manifest()
        h.validate_rows([row()], manifest)
        for field, value in [('case', 'c201'), ('repeat', 2), ('engine', 'other'), ('key', 'foreign')]:
            invalid = row()
            invalid[field] = value
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'does not belong'):
                h.validate_rows([invalid], manifest)

    def test_preparation_retry_preserves_previous_attempt(self):
        first = h.next_attempt(self.root, 'prepare')
        (first/'failure.log').write_text('failed', encoding='utf-8')
        second = h.next_attempt(self.root, 'prepare')
        self.assertEqual(first.name, 'prepare-001')
        self.assertEqual(second.name, 'prepare-002')
        self.assertEqual((first/'failure.log').read_text(), 'failed')

    def test_reports_do_not_turn_timeout_into_completed_median(self):
        cfg = h.config(args(cases='c101', repeats=3))
        manifest = self.manifest(cfg)
        rows = [row(engine, repeat, optimal=(engine != 'dvrp' or repeat != 3))
                for engine in ('routeopt', 'dvrp') for repeat in range(1, 4)]
        h.summary(self.root, rows, manifest, 'complete')
        result = h.b.read_json(self.root/'summary.json')
        pair = result['pairs'][0]
        self.assertEqual(pair['routeoptMedian'], 10.)
        self.assertIsNone(pair['dvrpMedian'])
        self.assertIsNone(pair['ratio'])
        self.assertEqual(pair['completed'], dict(routeopt=3, dvrp=2))
        self.assertIn('没有统一结构化统计', (self.root/'summary.md').read_text(encoding='utf-8'))
        rows[-1]['optimal'] = True
        rows[-1]['status'] = 'Optimal'
        rows[-1]['ub'] = rows[-1]['lb'] = 2.
        h.summary(self.root, rows, manifest, 'complete')
        self.assertEqual(h.b.read_json(self.root/'summary.json')['pairs'][0]['ratio'], 1.)

    def test_cli_rejects_unsafe_output_before_writes(self):
        for output in ('.', 'build', '../outside', str(self.root/'outside')):
            with self.subTest(output=output), mock.patch.object(h, 'ROOT', self.root), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit):
                    h.main(['--output', output])
        self.assertFalse((self.root/'preparation.json').exists())


class ResumeTests(unittest.TestCase):
    def test_completed_resume_never_builds_or_runs_solver(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            root = Path(tmp)
            out = root/'build/batch'
            out.mkdir(parents=True)
            cfg = h.config(args(cases='c101', repeats=1))
            manifest = dict(schema=h.SCHEMA, config=cfg, profile=h.PROFILE, protected={})
            h.b.dump(out/'manifest.json', manifest)
            publish_ready(out)
            h.b.dump(out/'preparation.json', dict(config=cfg))
            rows = [row('routeopt'), row('dvrp')]
            for value in rows:
                (out/value['work']).mkdir(parents=True)
            h.b.save_records(out, rows)
            stack.enter_context(mock.patch.object(h, 'ROOT', root))
            stack.enter_context(mock.patch.object(h, 'verify'))
            prepare = stack.enter_context(mock.patch.object(h, 'prepare', side_effect=AssertionError('must not build')))
            execute = stack.enter_context(mock.patch.object(h, 'execute', side_effect=AssertionError('must not rerun')))
            stack.enter_context(redirect_stdout(io.StringIO()))
            self.assertEqual(h.main(['--output', 'build/batch', '--resume']), 0)
            prepare.assert_not_called()
            execute.assert_not_called()
            self.assertEqual(h.b.read_json(out/'summary.json')['state'], 'complete')


class ExecutionTests(unittest.TestCase):
    def test_internal_time_echo_and_written_evidence(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            out = Path(tmp)
            (out/'prepare-001').mkdir()
            manifest = dict(attempt='prepare-001', config=h.config(args(cases='c101', repeats=1)))
            stack.enter_context(mock.patch.object(h.b, 'load_input', return_value=stage()))
            stack.enter_context(mock.patch.object(h.b, 'references', return_value={'c101': 2.}))
            def run(command, work, seconds, memory):
                (work/'stdout.log').write_text(log(), encoding='utf-8')
                (work/'stderr.log').write_text('', encoding='utf-8')
                h.b.dump(work/'process.json', dict(pid=1))
                return metrics()
            stack.enter_context(mock.patch.object(h.b, 'run_process', side_effect=run))
            value = h.execute(out, manifest, 'c101', 'dvrp', 1, 'c101-dvrp-r1')
            self.assertTrue(value['optimal'])
            self.assertFalse(value['review'])
            self.assertEqual(len(value['evidence']), 5)
            self.assertFalse((out/'active.json').exists())
            manifest['config']['seconds'] = 10
            value = h.execute(out, manifest, 'c101', 'dvrp', 1, 'c101-dvrp-r1')
            self.assertFalse(value['optimal'])
            self.assertTrue(value['review'])
            self.assertIn('Actual internal time budget differs from manifest', value['errors'])
            self.assertTrue((out/'runs/c101-dvrp-r1-001/stdout.log').exists())
            self.assertTrue((out/'runs/c101-dvrp-r1-002/stdout.log').exists())

    def test_interrupted_attempt_is_not_checkpointed_and_resume_only_runs_pending(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            root = Path(tmp)
            out = root/'build/batch'
            out.mkdir(parents=True)
            cfg = h.config(args(cases='c101', repeats=1))
            manifest = dict(schema=h.SCHEMA, config=cfg, profile=h.PROFILE, protected={})
            h.b.dump(out/'manifest.json', manifest)
            publish_ready(out)
            h.b.dump(out/'preparation.json', dict(config=cfg))
            value = row('routeopt')
            (out/value['work']).mkdir(parents=True)
            h.b.save_records(out, [value])
            stack.enter_context(mock.patch.object(h, 'ROOT', root))
            stack.enter_context(mock.patch.object(h, 'verify'))
            stack.enter_context(mock.patch.object(h, 'prepare', side_effect=AssertionError('must not rebuild')))
            stack.enter_context(redirect_stdout(io.StringIO()))
            with mock.patch.object(h, 'execute', return_value=None) as execute:
                self.assertEqual(h.main(['--output', 'build/batch', '--resume']), 130)
                self.assertEqual(execute.call_args.args[2:5], ('c101', 'dvrp', 1))
            self.assertEqual(len(h.load_rows(out)), 1)
            self.assertEqual(h.b.read_json(out/'summary.json')['state'], 'interrupted-resumable')
            other = row('dvrp')
            (out/other['work']).mkdir(parents=True)
            with mock.patch.object(h, 'execute', return_value=other) as execute:
                self.assertEqual(h.main(['--output', 'build/batch', '--resume']), 0)
                execute.assert_called_once()
            self.assertEqual(len(h.load_rows(out)), 2)

    def test_existing_review_is_not_silently_skipped(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            root = Path(tmp)
            out = root/'build/batch'
            out.mkdir(parents=True)
            cfg = h.config(args(cases='c101', repeats=1))
            manifest = dict(schema=h.SCHEMA, config=cfg, profile=h.PROFILE, protected={})
            h.b.dump(out/'manifest.json', manifest)
            publish_ready(out)
            h.b.dump(out/'preparation.json', dict(config=cfg))
            value = row('routeopt')
            value['review'] = True
            (out/value['work']).mkdir(parents=True)
            h.b.save_records(out, [value])
            stack.enter_context(mock.patch.object(h, 'ROOT', root))
            stack.enter_context(mock.patch.object(h, 'verify'))
            stack.enter_context(redirect_stdout(io.StringIO()))
            with self.assertRaisesRegex(ValueError, 'requires review'):
                h.main(['--output', 'build/batch', '--resume'])
            self.assertEqual(h.b.read_json(out/'summary.json')['state'], 'review-required')

    def test_unready_without_checkpoint_reprepares_and_preserves_old_manifest(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            root = Path(tmp)
            out = root/'build/batch'
            out.mkdir(parents=True)
            cfg = h.config(args(cases='c101', repeats=1))
            h.b.dump(out/'preparation.json', dict(config=cfg))
            h.b.dump(out/'manifest.json', dict(unfinished=True))
            original_manifest = (out/'manifest.json').read_bytes()
            manifest = dict(schema=h.SCHEMA, config=cfg, profile=h.PROFILE, protected={})
            def prepare(*unused):
                h.b.dump(out/'manifest.json', manifest)
                publish_ready(out)
                return manifest
            stack.enter_context(mock.patch.object(h, 'ROOT', root))
            stack.enter_context(mock.patch.object(h, 'verify'))
            mock_prepare = stack.enter_context(mock.patch.object(h, 'prepare', side_effect=prepare))
            mock_execute = stack.enter_context(mock.patch.object(h, 'execute', side_effect=AssertionError('prepare only')))
            stack.enter_context(redirect_stdout(io.StringIO()))
            self.assertEqual(h.main(['--output', 'build/batch', '--resume', '--prepare-only']), 0)
            mock_prepare.assert_called_once()
            mock_execute.assert_not_called()
            self.assertEqual((out/'unready-evidence-001/manifest.json').read_bytes(), original_manifest)
            self.assertEqual(h.b.read_json(out/'summary.json')['state'], 'prepared')

    def test_checkpoint_without_ready_marker_refuses_rebuild(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            root = Path(tmp)
            out = root/'build/batch'
            out.mkdir(parents=True)
            cfg = h.config(args(cases='c101', repeats=1))
            h.b.dump(out/'preparation.json', dict(config=cfg))
            h.b.save_records(out, [])
            stack.enter_context(mock.patch.object(h, 'ROOT', root))
            prepare = stack.enter_context(mock.patch.object(h, 'prepare', side_effect=AssertionError('must not build')))
            with self.assertRaisesRegex(ValueError, 'without preparation marker'):
                h.main(['--output', 'build/batch', '--resume'])
            prepare.assert_not_called()


if __name__ == '__main__':
    unittest.main()
