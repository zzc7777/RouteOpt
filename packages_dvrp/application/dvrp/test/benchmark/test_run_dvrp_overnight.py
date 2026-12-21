"""Portable overnight-driver tests; no solver, compilation or long experiments."""
import argparse
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_dvrp_overnight as n


def args(**values):
    return argparse.Namespace(**values)


def execution(**changes):
    return dict(dict(exit=0, stopReason=None, wallSeconds=1., peakMiB=20.), **changes)


def make_row(case='c101', variant='current', **changes):
    row = dict(case=case, variant=variant, status='Optimal', optimal=True, validated=True,
               ub=20., lb=20., errors=[], fatal=False, execution=execution(),
               metrics={}, diagnosis='test', attempt='runs/test/attempt-001', evidence={})
    row.update(changes)
    return row


class ConfigurationTests(unittest.TestCase):
    def test_build_path_independent_of_long_batch_and_preserves_attempts(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            attempt = root/'build'/('long-batch-' + 'x'*70)/'prepare-002'
            attempt.mkdir(parents=True)
            with patch.object(n, 'ROOT', root):
                first = n.candidate_directory(attempt)
                second = n.candidate_directory(attempt)
            self.assertEqual(first.parent, root/'build')
            self.assertEqual(second.parent, root/'build')
            self.assertNotEqual(first, second)
            self.assertTrue(first.is_dir())
            self.assertTrue(second.is_dir())
            self.assertLess(len(first.name), 16)
            self.assertEqual(n.b.read_json(attempt/'build-location.json')['buildRoot'], str(second))

    def test_static_routeopt_policy_is_opt_in_and_fixed_per_family(self):
        with self.assertRaisesRegex(ValueError, 'no-controls'):
            n.configuration(args(routeopt_policy=True))
        cfg=n.configuration(args(cases='c104,r101,rc101,c203,r211,rc201',routeopt_policy=True,no_controls=True))
        self.assertEqual(n.configuration(args(),cfg),cfg)
        self.assertFalse(n.configuration(args())['routeoptPolicy'])
        with self.assertRaisesRegex(ValueError, 'routeoptPolicy'):
            n.configuration(args(routeopt_policy=False),cfg)
        for task in n.tasks(cfg):
            case=task['case']
            cmd=n.command_for(Path('solver.exe'),Path('input.txt'),task,cfg)
            opts=dict(zip(cmd[2::2],cmd[3::2]))
            self.assertEqual(len(opts)*2,len(cmd)-2)
            self.assertEqual(opts['--branching'],'arc-undirected-aggregate')
            self.assertEqual(opts['--branch-testing'],'bkf')
            short=case in ('c104','r101','rc101')
            self.assertEqual(opts['--resource-mode'],'full' if short else 'single')
            self.assertEqual(opts['--split-resource'],'capacity' if short else 'time')
            echo=n.expected_echo('current')
            echo.update(n.policy_fields(case),stage_seconds='295')
            row=dict(profile=echo,errors=[])
            n.check_echo(row,'current',cfg,case)
            self.assertFalse(row['errors'])
            echo['branch_bkf']='false'
            n.check_echo(row,'current',cfg,case)
            self.assertTrue(row['errors'])
            for field, limit in [('branch_lp_population', '100'), ('branch_heuristic_population', '4'),
                                 ('branch_lp_candidates', '60'), ('branch_heuristic_candidates', '3'),
                                 ('branch_exact_candidates', '1'), ('lp_reuse', '1')]:
                self.assertEqual(echo[field], limit)
                wrong = dict(profile=dict(echo, branch_bkf='true'), errors=[])
                wrong['profile'][field] = '0'
                n.check_echo(wrong, 'current', cfg, case)
                self.assertEqual(len(wrong['errors']), 1)
                self.assertIn(field, wrong['errors'][0])

    def test_default_55_plus_12_unique_tasks(self):
        cfg = n.configuration(args())
        self.assertEqual(len(cfg['cases']), 55)
        self.assertNotIn('r208', cfg['cases'])
        queue = n.tasks(cfg)
        self.assertEqual(len(queue), 67)
        self.assertEqual(len({n.key(t) for t in queue}), 67)
        self.assertEqual(sum(t['variant'] == 'current' for t in queue), 55)

    def test_representative_controls_adjacent_and_first(self):
        queue = n.tasks(n.configuration(args()))
        for i, case in enumerate(n.REPRESENTATIVES):
            self.assertEqual(queue[3*i:3*i+3],
                             [dict(case=case, variant=v) for v in ('core', 'current', 'plain')])

    def test_subset_no_controls_and_explicit_r208(self):
        cfg = n.configuration(args(cases='R208, C103', no_controls=True))
        self.assertEqual(n.tasks(cfg), [dict(case=c, variant='current') for c in ('r208', 'c103')])

    def test_rmp_gate_is_opt_in_and_saved(self):
        self.assertEqual(n.configuration(args())['validation'],'none')
        saved=n.configuration(args(cases='r103',no_controls=True,validation='rmp'))
        self.assertEqual(n.configuration(args(),saved)['validation'],'rmp')
        with self.assertRaises(ValueError):n.configuration(args(validation='none'),saved)
        with self.assertRaises(ValueError):n.configuration(args(validation='unknown'))

    def test_all56_current_only(self):
        cfg=n.configuration(args(cases='all56',no_controls=True))
        self.assertEqual(len(cfg['cases']),56)
        self.assertIn('r208',cfg['cases'])
        queue=n.tasks(cfg)
        self.assertEqual(len(queue),56)
        self.assertTrue(all(t['variant']=='current' for t in queue))

    def test_invalid_names_duplicates_and_limits(self):
        for override in (dict(cases=''), dict(cases='c101,c101'), dict(cases='unknown'),
                         dict(seconds=2), dict(seconds=1801), dict(seconds=float('nan')),
                         dict(seconds=float('inf')),
                         dict(memory_mib=127), dict(memory_mib=6145),
                         dict(cpu_affinity_mask=0), dict(cpu_affinity_mask=3)):
            with self.subTest(override=override), self.assertRaises(ValueError):
                n.configuration(args(**override))

    def test_resume_keeps_saved_values(self):
        saved = n.configuration(args(cases='c103', seconds=11, no_controls=True))
        self.assertEqual(n.configuration(args(), saved), saved)
        self.assertEqual(n.configuration(args(cases='c103', seconds=11, no_controls=True), saved), saved)

    def test_resume_rejects_changed_configuration(self):
        saved = n.configuration(args())
        for override in (dict(seconds=100), dict(cases='c101'), dict(memory_mib=2048),
                         dict(cpu_affinity_mask=2), dict(no_controls=True)):
            with self.subTest(override=override), self.assertRaisesRegex(ValueError, 'Resume configuration differs'):
                n.configuration(args(**override), saved)

    def test_commands_no_known_bound_and_variant_options(self):
        cfg = n.configuration(args())
        for variant in n.VARIANTS:
            command = n.command_for(Path('solver.exe'), Path('input.txt'), dict(variant=variant), cfg)
            self.assertEqual(command[:4], ['solver.exe', 'input.txt', '--profile', 'aligned'])
            self.assertEqual(float(command[5]), 295.)
            self.assertNotIn('--search-cutoff', command)
            self.assertNotIn('-u', command)
            self.assertEqual(command[command.index('--exact-batch-size') + 1], '16' if variant=='core' else '1000')
            if variant == 'plain':
                self.assertEqual(command[-2:], ['--pricing', 'plain'])

    def test_half_hour_budget_command_echo_and_resume(self):
        self.assertEqual(n.configuration(args())['seconds'],300.)
        self.assertEqual(n.configuration(args(seconds=301))['seconds'],301.)
        cfg=n.configuration(args(cases='r103',no_controls=True,seconds=1800,validation='rmp'))
        self.assertEqual(n.internal_seconds(cfg),1795.)
        command=n.command_for(Path('solver.exe'),Path('input.txt'),dict(variant='current'),cfg)
        self.assertEqual(float(command[command.index('--stage-seconds')+1]),1795.)
        row=dict(profile=dict(n.expected_echo('current'),stage_seconds='1795'),errors=[])
        n.check_echo(row,'current',cfg)
        self.assertEqual(row['errors'],[])
        self.assertEqual(n.configuration(args(),cfg),cfg)
        with self.assertRaisesRegex(ValueError,'Resume configuration differs'):
            n.configuration(args(seconds=300),cfg)

    def test_echo_accepts_numeric_time_and_rejects_changed_flags(self):
        cfg = n.configuration(args())
        row = dict(profile=dict(n.expected_echo('current'), stage_seconds='295'), errors=[])
        n.check_echo(row, 'current', cfg)
        self.assertEqual(row['errors'], [])
        row['profile']['enumeration'] = 'false'
        n.check_echo(row, 'current', cfg)
        self.assertTrue(any('enumeration' in error for error in row['errors']))


class DiagnosisTests(unittest.TestCase):
    def test_integer_gap_closed_is_not_an_incomplete_root(self):
        text=n.diagnosis(make_row(metrics=dict(elapsed_seconds='88',exact_seconds='44',
                    root_lp_closed='false',root_status='IntegerGapClosed')))
        self.assertIn('根整数gap已闭合',text)
        self.assertNotIn('根未闭合',text)

    def test_power_plan_description_does_not_change_identity(self):
        a='电源方案 GUID: 85D583C5-CF2E-4197-80FD-3789A227A72C (均衡模式)'
        b='Power Scheme GUID: 85d583c5-cf2e-4197-80fd-3789a227a72c (Balanced)'
        self.assertEqual(n.power_id(a),n.power_id(b))

    def test_missing_metrics_is_unknown_not_zero_search(self):
        self.assertIn('缺少最终指标', n.diagnosis(make_row(metrics=None)))

    def test_lp_nested_detail_not_double_counted(self):
        row = make_row(metrics=dict(elapsed_seconds='100', lp_total_seconds='35',
                                    lp_optimize_seconds='30', lp_read_seconds='5',
                                    exact_seconds='10', root_lp_closed='true'))
        self.assertIn('耗时分散', n.diagnosis(row))
        self.assertNotIn('LP计时较高', n.diagnosis(row))

    def test_exact_root_incomplete_and_missing_incumbent(self):
        row = make_row(ub=None, metrics=dict(elapsed_seconds='100', exact_seconds='91', root_lp_closed='false'))
        result = n.diagnosis(row)
        for expected in ('根未闭合', 'EXACT定价', '无整数见证'):
            self.assertIn(expected, result)

    def test_join_and_tree_hints(self):
        row = make_row(metrics=dict(elapsed_seconds='100', join_seconds='30', nodes='150', root_lp_closed='true'))
        result = n.diagnosis(row)
        self.assertIn('拼接开销', result)
        self.assertIn('搜索树', result)


class AuditTests(unittest.TestCase):
    stage = dict(customers={1: [10, 0, 1, 0, 90, 0]}, starts={0: [0, 0, 0, 2]}, depot=[0, 0, 100])

    def log(self):
        # Independent one-client feasible route: 0 -> (10,0) -> 0, cost 20.
        profile = ('CONFIG schema=1 profile="aligned" profile_revision=11 rank1_search=adaptive solver="CPLEX" branching=arc pricing=bucket '
                   'pricing_direction=bidirectional ng=true ng_initial_size=8 max_labels_per_start=4000000 '
                   'cut_mode=3 root_cuts=false cut_schedule=routeopt domain_updates=true search_cutoff=NA effective_exact_batch=1000 '
                   'routeopt_schedule=true softbox=true resource_mode=single column_lifecycle=true '
                   'routeopt_supply=true frontier_joins=true batch_size=30 '
                   'bidirectional_heuristics=true ng_adaptive=true enumeration=true enumeration_ng_completion=true '
                   'pool_mip=false stage_seconds=295')
        return profile + '''
STAGE id=0 time=0 external_starts=0 customers=[1]
SOLVE stage=0 status=Optimal ub=20 lb=20 executed=true
ROUTE stage=0 start=0 customers=[1] executed=true
SUMMARY complete=true solve_calls=1 actual_distance=20
METRICS schema=1 root_lp_closed=true elapsed_seconds=1 exact_seconds=0.4 nodes=1
'''

    def evaluate(self, log=None, run=None, rows=None):
        return n.evaluate(self.log() if log is None else log,
                          execution() if run is None else run, self.stage, 20.,
                          dict(case='c101', variant='current'), n.configuration(args()), rows or [])

    def test_valid_optimum_independently_audited(self):
        row = self.evaluate()
        self.assertTrue(row['validated'])
        self.assertTrue(row['optimal'])
        self.assertFalse(row['fatal'])
        self.assertEqual(row['errors'], [])

    def test_table_profile_echo_is_effective_and_required(self):
        self.assertEqual(n.expected_echo('core')['enumeration_ng_completion'], 'false')
        self.assertEqual(n.expected_echo('plain')['enumeration_ng_completion'], 'true')
        for flag in ('', 'enumeration_ng_completion=false'):
            self.assertTrue(self.evaluate(self.log().replace('enumeration_ng_completion=true', flag))['fatal'])

    def test_probe_reports_not_counted_as_formal_prices(self):
        log = self.log().replace('METRICS schema=1', 'METRICS schema=1 stage=0 light_calls=0 heavy_calls=0 exact_calls=0 '
                                 'enumeration_calls=0 enumeration_labels=0 enumeration_join_checks=0 '
                                 'enumeration_complete=0 enumeration_routes=0')
        log += ('BP_PROGRESS schema=1 stage=0 node=0 depth=0 parent=NA side=NA choice=0:S0-C40 flow=0.4 '
                'light=0 heavy=0 exact=0 entry_lb=0 entry_ub=NA probe_seconds=0.2 probe_cg=17 '
                'seed_before=19 seed_after=13 probe_lp=3/5/2 probe_heur=2/4/1 probe_exact=0/0/0\n')
        self.assertTrue(self.evaluate(log)['optimal'])
        for fields in ('', 'seed_after=1', 'seed_before=2 seed_after=3', 'seed_before=12 seed_after=-1'):
            self.assertTrue(self.evaluate(log.replace('seed_before=19 seed_after=13',fields))['fatal'])
        for old, new in [('3/5/2', '3/5/3'), ('3/5/2', '1/5/2'), ('probe_cg=17', 'probe_cg=-3'),
                         ('2/4/1', '2/1'), ('probe_seconds=0.2', 'probe_seconds=nan')]:
            with self.subTest(old=old, new=new):
                self.assertTrue(self.evaluate(log.replace(old, new))['fatal'])
        for parts, valid in [('0.01/0.18/0',True),('0/-1/0',False),('0/0/0.3',False),
                             ('0.01/0.18',False),('nan/0/0',False),('0.12/NA/0',False)]:
            with self.subTest(parts=parts):
                record=log.rstrip()+' probe_side_seconds='+parts+'\n'
                self.assertEqual(bool(self.evaluate(record)['fatal']),not valid)

    def test_branch_trace_checks_parent_direction_and_incomplete_enumeration(self):
        log = self.log().replace('METRICS schema=1', 'METRICS schema=1 stage=0 light_calls=0 heavy_calls=0 exact_calls=0 '
                                 'enumeration_calls=1 enumeration_labels=78 enumeration_join_checks=10 '
                                 'enumeration_complete=0 enumeration_routes=0')
        log += ('BP_PROGRESS schema=1 stage=0 node=0 depth=0 parent=NA side=NA choice=0:S0-C40 flow=0.4 '
                'light=0 heavy=0 exact=0 entry_lb=0 entry_ub=NA\n'
                'BP_PROGRESS schema=1 stage=0 node=1 depth=1 parent=0 side=plus light=0 heavy=0 exact=0 '
                'entry_lb=19 entry_ub=21 enum_status=TimeLimit enum_threshold=1.2 enum_labels=78 '
                'enum_joins=10 enum_candidates=4 enum_routes=0 support_labels=12 support_reused=6 '
                'support_checks=25 support_prunes=14 support_step=joins enum_search_seconds=0.125 '
                'enum_final_seconds=0 enum_solver_seconds=0 enum_recovered_rows=0\n'
                'BP_PROGRESS schema=1 stage=0 node=2 depth=1 parent=0 side=minus light=0 heavy=0 exact=0 '
                'entry_lb=19 entry_ub=20\n')
        self.assertTrue(self.evaluate(log)['optimal'])
        for old, new in [('support_labels=12', 'support_labels=-1'), ('support_reused=6', 'support_reused=13'),
                         ('support_reused=6', ''), ('support_checks=25', ''), ('support_prunes=14', 'support_prunes=-1'),
                         ('support_step=joins', 'support_step=done'), ('support_step=joins', 'support_step=bad')]:
            with self.subTest(old=old, new=new):
                self.assertTrue(self.evaluate(log.replace(old, new))['fatal'])
        completed=log.replace('TimeLimit','Complete').replace('enumeration_complete=0','enumeration_complete=1')
        self.assertTrue(self.evaluate(completed)['fatal'])
        completed = completed.replace('support_step=joins','support_step=done')
        ok = completed.replace('enum_final_seconds=0 enum_solver_seconds=0 enum_recovered_rows=0',
                               'enum_final_seconds=0.2 enum_solver_seconds=0.125 enum_recovered_rows=7')
        self.assertTrue(self.evaluate(ok)['optimal'])
        for bad in (log.replace('enum_final_seconds=0','enum_final_seconds=1'),
                    log.replace('enum_recovered_rows=0','enum_recovered_rows=3'),
                    ok.replace('enum_search_seconds=0.125',''), ok.replace('enum_recovered_rows=7','enum_recovered_rows=-1'),
                    ok.replace('enum_solver_seconds=0.125','enum_solver_seconds=0.3'),
                    ok.replace('enum_solver_seconds=0.125','enum_solver_seconds=nan'),
                    ok.replace('enum_final_seconds=0.2','enum_final_seconds=-1')):
            self.assertTrue(self.evaluate(bad)['fatal'])
        for old, new in [('side=minus', 'side=plus'), ('parent=0', 'parent=9'), ('flow=0.4', 'flow=1'),
                         ('enum_routes=0', 'enum_routes=1'), ('TimeLimit', 'Complete'), ('enum_labels=78', 'enum_labels=77')]:
            with self.subTest(old=old):
                self.assertTrue(self.evaluate(log.replace(old, new))['fatal'])

    def test_root_work_separates_ng_and_cut_repricing(self):
        log = self.log().replace('METRICS schema=1', 'METRICS schema=1 stage=0 light_calls=3 heavy_calls=1 exact_calls=2')
        log += ('ROOT_PROGRESS schema=1 stage=0 light=3 heavy=0 exact=1 phase=cost level=exact '
                'work=ng_recovery priced_lb=17 integer_proposal=NA\n'
                'ROOT_PROGRESS schema=1 stage=0 light=3 heavy=1 exact=2 phase=cost level=exact '
                'work=cut_rank1 priced_lb=20 integer_proposal=NA\n'
                'ROOT_WORK schema=1 stage=0 work=ng_recovery light=3 heavy=0 exact=1\n'
                'ROOT_WORK schema=1 stage=0 work=cut_rank1 light=0 heavy=1 exact=1\n'
                'BP_PROGRESS schema=1 stage=0 node=0 light=3 heavy=1 exact=2 entry_lb=0 entry_ub=NA work_groups=2\n')
        row = self.evaluate(log)
        self.assertTrue(row['optimal'], row['errors'])
        self.assertEqual([s['work'] for s in row['rootWork']], ['ng_recovery','cut_rank1'])
        for src, dst in [('work_groups=2','work_groups=1'), ('work=ng_recovery','work=cut_rank1'),
                         ('work=cut_rank1 light=0','work=cut_rank1 light=1'),
                         ('work=cut_rank1 priced_lb','work=ng_recovery priced_lb'),
                         ('work=ng_recovery','work=unknown')]:
            with self.subTest(src=src):
                self.assertTrue(self.evaluate(log.replace(src,dst))['fatal'])

    def test_upper_progress_requires_verified_history_and_correct_node(self):
        log = self.log().replace('METRICS schema=1', 'METRICS schema=1 stage=0 light_calls=0 heavy_calls=0 exact_calls=0')
        log += ('UB_PROGRESS schema=1 stage=0 node=0 seconds=0.1 route_ub=25 source=cg_session\n'
                'BP_PROGRESS schema=1 stage=0 node=0 light=0 heavy=0 exact=0 entry_lb=0 entry_ub=NA ub_updates=1\n'
                'UB_PROGRESS schema=1 stage=0 node=2 seconds=0.2 route_ub=20 source=branch_probe\n'
                'BP_PROGRESS schema=1 stage=0 node=2 light=0 heavy=0 exact=0 entry_lb=19 entry_ub=25 ub_updates=1\n')
        row = self.evaluate(log)
        self.assertTrue(row['optimal'], row['errors'])
        self.assertEqual([e['route_ub'] for e in row['upperProgress']], ['25', '20'])
        for old, new in [('ub_updates=1', 'ub_updates=0'), ('ub_updates=1', 'ub_updates=-1'),
                         ('entry_ub=25', 'entry_ub=20'), ('seconds=0.2', 'seconds=0.01'),
                         ('seconds=0.2', 'seconds=1.1'), ('source=branch_probe', 'source=cutoff'),
                         ('node=2 seconds', 'node=0 seconds'), ('route_ub=20', 'route_ub=19'),
                         ('route_ub=20', 'route_ub=21'), ('route_ub=20', 'route_ub=26'),
                         ('route_ub=25', 'route_ub=nan')]:
            with self.subTest(old=old, new=new):
                bad = self.evaluate(log.replace(old, new))
                self.assertTrue(bad['fatal'])
                self.assertFalse(bad['optimal'])

    def test_progress_distinguishes_pricing_global_and_local_bounds(self):
        log = self.log().replace('METRICS schema=1', 'METRICS schema=1 stage=0 light_calls=4 heavy_calls=1 exact_calls=2')
        log += ('ROOT_PROGRESS schema=1 stage=0 light=4 heavy=1 exact=1 phase=cost level=exact '
                'lp=100 priced_lb=19 integer_proposal=21\n'
                'BP_PROGRESS schema=1 stage=0 node=0 light=4 heavy=1 exact=1 entry_lb=0 entry_ub=NA\n'
                'BP_PROGRESS schema=1 stage=0 node=2 light=0 heavy=0 exact=1 entry_lb=19 entry_ub=21 node_lb=25\n')
        row = self.evaluate(log)
        self.assertTrue(row['optimal'], row['errors'])
        self.assertEqual(len(row['nodeProgress']), 2)
        self.assertEqual(row['rootProgress'][0]['priced_lb'], '19')
        for old, new in [('entry_lb=19', 'entry_lb=21'), ('entry_ub=21', 'entry_ub=18'),
                         ('phase=cost','phase=cost softbox=true'), ('stage=0 light=4','stage=1 light=4'),
                         ('level=exact', 'level=light'), ('exact_calls=2', 'exact_calls=3'),
                         ('priced_lb=19', 'priced_lb=21'), ('node=2', 'node=0'),
                         ('integer_proposal=21', 'integer_proposal=nan')]:
            with self.subTest(old=old):
                bad = self.evaluate(log.replace(old, new))
                self.assertTrue(bad['fatal'])
                self.assertFalse(bad['optimal'])
                self.assertNotIn('rootProgress', bad)
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            n.report(target, dict(tasks=[row],config={}), [row])
            self.assertIn('4/1/1 | 4/1/2 | 19.0 | 21', (target/'summary.md').read_text(encoding='utf-8'))

    def test_no_route_or_wrong_cost_rejected(self):
        for log in (self.log().replace('ROUTE stage=0 start=0 customers=[1] executed=true\n', ''),
                    self.log().replace('ub=20', 'ub=19')):
            with self.subTest(log=log):
                row = self.evaluate(log)
                self.assertTrue(row['fatal'])
                self.assertFalse(row['optimal'])

    def test_wrong_echo_and_missing_metrics_rejected(self):
        for log in (self.log().replace('pool_mip=false', 'pool_mip=true'),
                    self.log().split('METRICS')[0]):
            with self.subTest(log=log):
                row = self.evaluate(log)
                self.assertTrue(row['fatal'])
                self.assertFalse(row['optimal'])

    def test_timeout_has_witness_but_must_not_dispatch(self):
        log = self.log().replace('status=Optimal', 'status=TimeLimit').replace('executed=true', 'executed=false')
        log = log.replace('complete=true', 'complete=false').replace('actual_distance=20', 'actual_distance=0')
        row = self.evaluate(log, execution(exit=4))
        self.assertTrue(row['validated'])
        self.assertFalse(row['optimal'])
        self.assertFalse(row['fatal'])
        bad = self.evaluate(log.replace('actual_distance=0', 'actual_distance=20'), execution(exit=4))
        self.assertTrue(bad['fatal'])

    def test_error_preserves_metrics_and_root_cuts_without_false_missing_message(self):
        for status in ('Error','NumericalUnresolved'):
            with self.subTest(status=status):
                log=self.log().replace('status=Optimal','status='+status).replace('executed=true','executed=false')
                log=log.replace('complete=true','complete=false').replace('actual_distance=20','actual_distance=0')
                log+='ROOT_CUT schema=1 round=1\n'
                row=self.evaluate(log,execution(exit=1))
                self.assertTrue(row['fatal'])
                self.assertTrue(row['validated'])
                self.assertFalse(row['optimal'])
                self.assertEqual(row['metrics']['schema'],'1')
                self.assertEqual(len(row['rootCuts']),1)
                self.assertTrue(any('requires review' in e for e in row['errors']))
                self.assertNotIn('Missing final METRICS record',row['errors'])
                self.assertIn('校验报错',row['diagnosis'])
                self.assertNotIn('缺少最终指标',row['diagnosis'])

    def test_error_really_missing_or_duplicate_metrics_still_rejected(self):
        log=self.log().replace('status=Optimal','status=Error').replace('executed=true','executed=false')
        log=log.replace('complete=true','complete=false').replace('actual_distance=20','actual_distance=0')
        for broken in (log.split('METRICS')[0],log+'METRICS schema=1\n'):
            row=self.evaluate(broken,execution(exit=1))
            self.assertTrue(row['fatal'])
            self.assertIn('Missing final METRICS record',row['errors'])

    def test_external_kill_missing_output_is_incomplete(self):
        row = self.evaluate('', execution(exit=1, stopReason='ExternalTimeLimit'))
        self.assertEqual(row['status'], 'ExternalTimeLimit')
        self.assertFalse(row['optimal'])
        self.assertFalse(row['fatal'])
        self.assertIn('缺少最终指标', row['diagnosis'])

    def test_process_crash_recorded_monitor_failure_fatal(self):
        row = self.evaluate('', execution(exit=-1))
        self.assertEqual(row['status'], 'ProcessError')
        self.assertFalse(row['fatal'])
        self.assertTrue(row['errors'])
        for reason in ('MonitorError', 'CleanupError'):
            with self.subTest(reason=reason):
                self.assertTrue(self.evaluate('', execution(exit=1, stopReason=reason))['fatal'])

    def test_cross_configuration_bounds_checked_both_directions(self):
        for current, previous in ((make_row(lb=21), make_row()), (make_row(), make_row(lb=21))):
            n.compare(current, [previous])
            self.assertTrue(any('lower bound' in error for error in current['errors']))

    def test_cross_configuration_optima_conflict(self):
        row = make_row(ub=21, lb=19)
        n.compare(row, [make_row(variant='core')])
        self.assertTrue(any('optimum mismatch' in error for error in row['errors']))
        unrelated = make_row(case='c102', ub=99, lb=99)
        n.compare(unrelated, [make_row()])
        self.assertEqual(unrelated['errors'], [])


class CheckpointTests(unittest.TestCase):
    def test_checkpoint_roundtrip_and_digest_tamper(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            rows = [make_row()]
            n.b.save_records(out, rows)
            self.assertEqual(n.load_rows(out), rows)
            saved = n.b.read_json(out/'checkpoint.json')
            saved['rows'][0]['ub'] = 1
            n.b.dump(out/'checkpoint.json', saved)
            with self.assertRaisesRegex(ValueError, 'digest'):
                n.load_rows(out)

    def test_past_evidence_tamper_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            n.b.atomic_text(out/'stdout.log', 'before')
            row = make_row(evidence={'stdout.log': n.b.digest(out/'stdout.log')})
            n.b.save_records(out, [row])
            self.assertEqual(n.load_rows(out), [row])
            n.b.atomic_text(out/'stdout.log', 'after')
            with self.assertRaisesRegex(ValueError, 'evidence changed'):
                n.load_rows(out)

    def test_interrupted_retried_timeout_not_repeated(self):
        interrupted = make_row(execution=execution(stopReason='Interrupted'), status='Interrupted', optimal=False)
        timeout = make_row(case='c201', execution=execution(exit=4), status='TimeLimit', optimal=False)
        self.assertEqual(n.done_keys([interrupted, timeout]), {'c201-current'})

    def test_queue_rejects_unknown_and_duplicate_completed(self):
        row = make_row()
        queue = [dict(case=row['case'], variant=row['variant'])]
        with self.assertRaisesRegex(ValueError, 'unknown/duplicate'):
            n.validate_queue([row, row], queue)
        with self.assertRaisesRegex(ValueError, 'unknown/duplicate'):
            n.validate_queue([row], [])

    def test_queue_accepts_interrupted_then_completed(self):
        row = make_row()
        interrupted = make_row(execution=execution(stopReason='Interrupted'))
        n.validate_queue([interrupted, row], [dict(case=row['case'], variant=row['variant'])])

    def test_report_preserves_failures_and_interrupted_attempts(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            interrupted = make_row(execution=execution(stopReason='Interrupted'), status='Interrupted', optimal=False)
            failed = make_row(case='c201', status='TimeLimit', optimal=False, ub=None, lb=0,
                              validated=False, diagnosis='根未闭合', errors=['retained diagnostic'])
            manifest = dict(tasks=[dict(case=c, variant='current') for c in ('c101', 'c201')],
                            config=n.configuration(args(cases='c101,c201')))
            n.report(out, manifest, [interrupted, failed])
            report = n.b.read_json(out/'summary.json')
            self.assertEqual(report['completed'], 1)
            self.assertEqual(report['attempts'], 2)
            self.assertFalse(report['complete'])
            self.assertTrue(report['needsReview'])
            text = (out/'summary.md').read_text(encoding='utf-8')
            self.assertIn('TimeLimit', text)
            self.assertIn('retained diagnostic', text)
            self.assertIn('不可直接相加', text)

    def test_verify_rejects_frozen_file_change(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            n.b.dump(out/'manifest.json', {})
            n.b.dump(out/'ready.json', dict(manifestHash=n.b.digest(out/'manifest.json')))
            n.b.atomic_text(out/'solver.exe', 'original')
            manifest = dict(schema=n.SCHEMA,variants=n.VARIANTS,frozen={'solver.exe': n.b.digest(out/'solver.exe')})
            n.b.atomic_text(out/'solver.exe', 'changed')
            with self.assertRaisesRegex(ValueError, 'Frozen runtime'):
                n.verify(out, manifest)


if __name__ == '__main__':
    unittest.main()
