"""Offline checks for the three-way comparison. Does not need a solver."""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.dont_write_bytecode = True
import run_mixed_r1c_comparison as bench

LOG = """CONFIG profile="aligned" solver="CPLEX" options_id=123 stage_seconds=600 search_cutoff=NA resource_mode=full cut_mode=2 lm_scope=per-start mixed_r1c=true
STAGE id=0 time=0 customers=[] external_starts=0
START stage=0 key=0 remaining_capacity=3
SOLVE stage=0 status=Optimal executed=true ub=0
METRICS stage=0 nodes=1 elapsed_seconds=0.25 cut_lm=0 cut_rcc=0
ADVANCE stage=0 operation=event
STAGE id=1 time=5 customers=[1] external_starts=0
START stage=1 key=0 remaining_capacity=3
SOLVE stage=1 status=Optimal executed=true ub=20
METRICS stage=1 nodes=1 elapsed_seconds=0.75 cut_lm=0 cut_rcc=0
ADVANCE stage=1 operation=event
STAGE id=2 time=8 customers=[2,3] external_starts=1
START stage=2 key=0 remaining_capacity=3
START stage=2 key=1 remaining_capacity=2
SOLVE stage=2 status=Optimal executed=true ub=30
METRICS stage=2 nodes=1 elapsed_seconds=1.25 cut_lm=1 cut_rcc=0 mixed_selected=2 root_lower_bound=30
ROOT_PROGRESS stage=2 priced_lm=1 priced_mixed_r1c=1
ROOT_PROGRESS stage=2 priced_lm=1 priced_mixed_r1c=1
ADVANCE stage=2 operation=finish
SUMMARY status=Completed complete=true actual_distance=40 served=3 solve_calls=3
WALL seconds=2.35
"""

PURE_LOG = (LOG.replace('mixed_r1c=true', 'initial_cuts=lm mixed_r1c=true mixed_only=true')
            .replace('START stage=0', 'STAGE_CUTS stage=0 policy=lm options_id=500\nSTART stage=0')
            .replace('START stage=1', 'STAGE_CUTS stage=1 policy=off options_id=501\nSTART stage=1')
            .replace('START stage=2 key=0', 'STAGE_CUTS stage=2 policy=mixed_only options_id=502\nSTART stage=2 key=0')
            .replace('elapsed_seconds=0.25 cut_lm=0', 'elapsed_seconds=0.25 cut_lm=1')
            .replace('ADVANCE stage=0', 'ROOT_PROGRESS stage=0 priced_lm=1\nADVANCE stage=0'))


class Comparison(unittest.TestCase):
    def test_plan(self):
        samples = bench.samples(False)
        self.assertEqual(len(samples), 6)
        self.assertEqual({s.path.stem[:-6] for s in samples}, {'c1', 'c2', 'r1', 'r2', 'rc1', 'rc2'})
        self.assertEqual(len(set(bench.ORDERS)), 6)
        self.assertEqual(bench.time_limit(600, None, 18), 600)
        self.assertEqual(bench.time_limit(600, 600, 18), 33)
        self.assertLess(bench.time_limit(600, 180, 18) * 18, 180)
        for mode in bench.MODES:
            cmd = bench.command(Path('solver'), samples[0], mode, 600)
            opts = dict(zip(cmd[2::2], cmd[3::2]))
            self.assertEqual(opts['--resource-mode'], 'full')
            self.assertEqual(opts['--lm-scope'], 'per-start')
            self.assertEqual(opts['--cuts'], 'off' if mode == 'off' else 'lm')
            self.assertEqual(opts['--initial-cuts'], 'lm')
            self.assertEqual(opts['--mixed-r1c'], 'only' if mode == 'mixed_only' else 'off')
        self.assertIn('mixed_only', bench.MODES)
        for mode in bench.COMBINED_MODES:
            cmd = bench.command(Path('solver'), samples[0], mode, 600, combined=True)
            self.assertNotIn('--initial-cuts', cmd)
            self.assertEqual(cmd[cmd.index('--mixed-r1c') + 1], 'on' if mode == 'mixed' else 'off')

    def test_only_overrides(self):
        sample = bench.samples(True)[0]
        for mode in bench.MODES:
            cmd = bench.command('solver', sample, mode, 600)
            self.assertNotIn('--mixed-selection', cmd)
            self.assertNotIn('--mixed-updates', cmd)
            self.assertNotIn('--mixed-search', cmd)
            for options, extra in [
                    (dict(mixed_selection='compact'), ['--mixed-selection', 'compact']),
                    (dict(mixed_updates=2), ['--mixed-updates', '2']),
                    (dict(mixed_selection='compact', mixed_updates=2), ['--mixed-selection', 'compact', '--mixed-updates', '2'])]:
                with self.subTest(mode=mode, options=options):
                    changed = bench.command('solver', sample, mode, 600, **options)
                    self.assertEqual(changed, cmd + extra if mode == 'mixed_only' else cmd)

    def test_only_cli(self):
        base = ['--smoke', '--dry-run']
        with redirect_stdout(io.StringIO()) as out:
            self.assertEqual(bench.main(base + ['--mixed-selection', 'compact', '--mixed-updates', '2']), 0)
        self.assertIn('mixed_only mixed_selection=compact mixed_updates=2', out.getvalue())
        for args in [['--combined', '--mixed-selection', 'compact'], ['--combined', '--mixed-updates', '2'],
                     ['--mixed-search', 'triples'],
                     ['--mixed-selection', 'unknown'], ['--mixed-updates', '0'], ['--mixed-updates', '-1'],
                     ['--mixed-updates', '1.5']]:
            with self.subTest(args=args), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                bench.main(base + args)
            self.assertEqual(error.exception.code, 2)

    def parse(self, text=LOG, code=0, timeout=False, mode='mixed', initial_id=None, **overrides):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'case.log'
            path.write_text(text, encoding='utf-8')
            return bench.read_run(path, bench.Sample(path, 3, 3, 0), mode, 600, code, timeout, 2.4,
                                  combined=(mode == 'mixed'), initial_id=initial_id, **overrides)

    def test_only_config_and_report(self):
        options = dict(mixed_selection='compact', mixed_updates=2)
        text = PURE_LOG.replace('mixed_only=true', 'mixed_only=true mixed_selection=compact mixed_updates=2')
        row, stages = self.parse(text, mode='mixed_only', **options)
        self.assertEqual(row['status'], 'Completed')
        for key, wrong in [('mixed_selection=compact', 'mixed_selection=other'), ('mixed_updates=2', 'mixed_updates=8')]:
            for replacement in ('', wrong):
                with self.subTest(key=key, replacement=replacement):
                    run, _ = self.parse(text.replace(key, replacement), mode='mixed_only', **options)
                    self.assertEqual(run['status'], 'ConfigError')
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            bench.report(out, [row], stages, 3, 600, False, **options)
            report = (out / 'summary.md').read_text(encoding='utf-8')
            self.assertIn('mixed_selection=compact', report)
            self.assertIn('mixed_updates=2', report)

    def test_reject_other_search_logs(self):
        changed = PURE_LOG.replace('mixed_only=true', 'mixed_only=true mixed_search=triples')
        self.assertEqual(self.parse(changed, mode='mixed_only')[0]['status'], 'ConfigError')

    def test_dynamic_work_excludes_static_and_incomplete(self):
        log = PURE_LOG.replace('METRICS stage=0 ', 'ROOT_CUT stage=0 updates=9 memory_calls=90\n'
                               'METRICS stage=0 dominance_checks=200 lp_total_seconds=0.1 cut_seconds=0.1 ')
        log = log.replace('METRICS stage=1 ', 'METRICS stage=1 dominance_checks=4 labels=11 light_seconds=0.1 ')
        log = log.replace('METRICS stage=2 ', 'ROOT_CUT stage=2 updates=4 memory_calls=6 memory_seconds=0.01\n'
                          'ROOT_CUT stage=2 updates=0 memory_calls=2 memory_seconds=0.02\n'
                          'METRICS stage=2 dominance_checks=5 labels=12 exact_seconds=0.2 '
                          'cut_seconds=0.05 lp_total_seconds=0.6 join_checks=4 ')
        log += ('ROOT_WORK stage=0 work=cut_rank1 light=1 heavy=1 exact=1\n'
                'ROOT_WORK stage=2 work=initial light=9 heavy=2 exact=2\n'
                'ROOT_WORK stage=2 work=cut_rank1 light=1 heavy=2 exact=5\n')
        run, stages = self.parse(log, mode='mixed_only')
        self.assertEqual(run['status'], 'Completed')
        self.assertEqual(run['dynamic_dominance_checks'], 9)
        self.assertEqual(run['dynamic_labels'], 23)
        self.assertEqual(run['dynamic_root_memory_calls'], 8)
        self.assertEqual(run['dynamic_root_cut_rank1_calls'], 8)
        self.assertEqual((run['dynamic_root_updates'], run['dynamic_root_batches']), (4, 1))
        self.assertAlmostEqual(run['dynamic_root_memory_seconds'], 0.03)
        self.assertAlmostEqual(run['dynamic_pricing_seconds'], 0.3)
        self.assertAlmostEqual(run['dynamic_cut_seconds'], 0.05)
        self.assertAlmostEqual(run['dynamic_lp_total_seconds'], 0.6)
        self.assertEqual(stages[-1]['join_checks'], 4)
        partial, _ = self.parse(log.replace('SOLVE stage=2 status=Optimal', 'SOLVE stage=2 status=TimeLimit'),
                                mode='mixed_only')
        self.assertEqual(partial['dynamic_labels'], 11)
        self.assertEqual(partial['dynamic_root_memory_calls'], 0)

    def test_only_mixed_after_initial(self):
        run, stages = self.parse(PURE_LOG, mode='mixed_only')
        self.assertEqual(run['status'], 'Completed')
        self.assertEqual(run['initial_options_id'], '500')
        self.assertEqual([s['policy'] for s in stages], ['lm', 'off', 'mixed_only'])
        self.assertEqual([s['priced_customer_peak'] for s in stages], [1, 0, 0])
        self.assertEqual(self.parse(PURE_LOG, mode='mixed_only', initial_id='111')[0]['status'], 'ConfigError')
        for old, new in [('mixed_only=true', ''), ('initial_cuts=lm', ''), ('policy=lm', 'policy=off'),
                         ('policy=off', 'policy=lm'), ('policy=mixed_only', 'policy=lm'),
                         ('STAGE_CUTS stage=1 policy=off options_id=501\n', ''),
                         ('priced_lm=1 priced_mixed_r1c=1', 'priced_lm=2 priced_mixed_r1c=1'),
                         ('priced_lm=1 priced_mixed_r1c=1', 'priced_lm=1'),
                         ('priced_lm=1 priced_mixed_r1c=1', 'priced_lm=1 priced_mixed_r1c=1 priced_rcc=1')]:
            with self.subTest(replacement=new):
                trial = PURE_LOG.replace(old, new, 1)
                self.assertEqual(self.parse(trial, mode='mixed_only')[0]['status'], 'ConfigError')
        partial = PURE_LOG.split('STAGE_CUTS stage=2')[0]
        timeout, _ = self.parse(partial, -1, True, mode='mixed_only')
        self.assertEqual((timeout['status'], timeout['completed_dynamic_stages']), ('Timeout', 1))

    def test_common_initial_in_baselines(self):
        for mode in ('lm', 'off'):
            text = PURE_LOG.replace('mixed_r1c=true mixed_only=true', '').replace('policy=mixed_only', f'policy={mode}')
            text = text.replace(' mixed_selected=2', '').replace('priced_lm=1 priced_mixed_r1c=1', 'priced_lm=NA')
            if mode == 'off':
                text = text.replace('cut_mode=2', 'cut_mode=0').replace('1.25 cut_lm=1', '1.25 cut_lm=0')
            else:
                text = text.replace('policy=off', 'policy=lm')
            self.assertEqual(self.parse(text, mode=mode)[0]['status'], 'Completed')
            self.assertEqual(self.parse(text, mode=mode, mixed_selection='compact', mixed_updates=2)[0]['status'],
                             'Completed')
            wrong = text.replace('priced_lm=NA', 'priced_lm=1 priced_mixed_r1c=1')
            self.assertEqual(self.parse(wrong, mode=mode)[0]['status'], 'ConfigError')

    def test_mixed_and_state(self):
        run, stages = self.parse()
        self.assertEqual(run['status'], 'Completed')
        self.assertEqual(run['mixed_selected'], 2)
        self.assertEqual(run['priced_mixed_stages'], 1)
        changed = self.parse(LOG.replace('capacity=2', 'capacity=1'))[1]
        self.assertNotEqual(stages[-1]['state'], changed[-1]['state'])

    def test_phase_times(self):
        run, stages = self.parse()
        self.assertEqual([s['phase'] for s in stages], ['static', 'dynamic', 'dynamic'])
        self.assertEqual((run['static_s'], run['dynamic_s'], run['solve_s'], run['wall_s']), (0.25, 2, 2.25, 2.4))
        self.assertEqual(run['completed_dynamic_stages'], 2)
        for bad in ('time=1 ', 'time=-1 '):
            self.assertNotEqual(self.parse(LOG.replace('time=0 ', bad))[0]['status'], 'Completed')
        self.assertNotEqual(self.parse(LOG.replace('elapsed_seconds=0.75', 'elapsed_seconds=nan'))[0]['status'], 'Completed')

    def test_unfinished(self):
        partial = LOG.split('SOLVE stage=2')[0]
        run, stages = self.parse(partial, -1, True)
        self.assertEqual(run['status'], 'Timeout')
        self.assertEqual(run['completed_stages'], 2)
        self.assertEqual(len(stages), 3)
        self.assertFalse(stages[2]['accepted'])
        self.assertEqual((run['static_s'], run['dynamic_s'], run['solve_s']), (0.25, '', ''))
        self.assertEqual(run['completed_dynamic_s'], 0.75)
        self.assertEqual(self.parse(LOG.split('SOLVE stage=0')[0], -1, True)[0]['static_s'], '')
        self.assertEqual(self.parse('', -1, True)[0]['status'], 'Timeout')
        self.assertNotEqual(self.parse(LOG, 1)[0]['status'], 'Completed')
        self.assertNotEqual(self.parse(LOG.split('SUMMARY')[0])[0]['status'], 'Completed')
        self.assertNotEqual(self.parse(LOG.replace('served=3', 'served=1'))[0]['status'], 'Completed')
        self.assertNotEqual(self.parse(LOG.replace('mixed_r1c=true', ''))[0]['status'], 'Completed')
        self.assertNotEqual(self.parse(LOG.replace('cut_rcc=0', 'cut_rcc=1'))[0]['status'], 'Completed')

    def test_speedup_only_for_finished_pairs(self):
        row, _ = self.parse()
        runs = [dict(row, case='a', mode='lm', wall_s=6, dynamic_s=4),
                dict(row, case='a', mode='mixed', wall_s=8, dynamic_s=2),
                dict(row, case='b', mode='lm', wall_s=600, status='Timeout'),
                dict(row, case='b', mode='mixed', wall_s=2)]
        self.assertEqual(bench.ratios(runs, 'lm', 'mixed'), [2.0])
        self.assertEqual(bench.ratios(runs, 'lm', 'mixed', 'wall_s'), [0.75])
        self.assertEqual(bench.ratios(runs, 'lm', 'mixed', 'static_s'), [])
        populated = [dict(r, initial_customers=1) for r in runs]
        self.assertEqual(bench.ratios(populated, 'lm', 'mixed', 'static_s'), [1.0])
        self.assertEqual(bench.ratios(runs, 'off', 'mixed'), [])
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            bench.report(out, runs, [], 4, 600, False, combined=True)
            report = (out / 'summary.md').read_text(encoding='utf-8')
            self.assertIn('2.000×', report)
            self.assertIn('0.750×', report)
            self.assertIn('动态求解时间', report)

    def test_process_deadline(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'time.log'
            _, timeout, elapsed = bench.execute([sys.executable, '-c', 'import time; time.sleep(15)'], path, 0.2)
            self.assertTrue(timeout)
            self.assertLess(elapsed, 5)

    def test_stopped_inside_solver_and_summary(self):
        text = LOG.replace('status=Completed complete=true', 'status=StoppedTimeLimit complete=false')
        text = text.replace('stage=2 status=Optimal executed=true', 'stage=2 status=TimeLimit executed=false')
        run, records = self.parse(text, 4)
        self.assertEqual(run['status'], 'Timeout')
        self.assertEqual(run['completed_dynamic_s'], 0.75)
        self.assertEqual(run['dynamic_s'], '')
        self.assertEqual(run['actual_distance'], '')
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            bench.report(out, [run], records, 3, 600, False, combined=True)
            report = (out / 'summary.md').read_text(encoding='utf-8')
            self.assertIn('1/3', report)
            self.assertIn('无完整配对', report)
            self.assertIn('Timeout', report)


if __name__ == '__main__':
    unittest.main()
