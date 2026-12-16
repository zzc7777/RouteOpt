"""Small tests of isolation and evidence, no solver or long benchmark."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch as mock

import run_c203_diagnostic as d
import c203_trace_patch as p

def temporary():
    return tempfile.TemporaryDirectory(dir=d.ROOT/'build')


class DiagnosticTests(unittest.TestCase):
    def test_defaults_and_resume(self):
        args=argparse.Namespace(case=None,seconds=None,memory_mib=None)
        cfg=d.configuration(args)
        self.assertEqual((cfg['case'],cfg['seconds']),('c203',1800))
        self.assertEqual(d.configuration(args,cfg),cfg)
        args.seconds=300
        with self.assertRaisesRegex(ValueError,'differs'):d.configuration(args,cfg)

    def test_limits(self):
        for seconds in (0,1801,float('nan'),float('inf')):
            with self.subTest(seconds=seconds),self.assertRaises(ValueError):
                d.configuration(argparse.Namespace(case=None,seconds=seconds,memory_mib=None))

    def test_r211_case_keeps_no_u_and_half_hour_budget(self):
        cfg=d.configuration(argparse.Namespace(case='r211',seconds=1800,memory_mib=None,validation='none'))
        self.assertEqual((cfg['case'],cfg['validation']),('r211','none'))
        self.assertEqual(d.configuration(argparse.Namespace(),cfg),cfg)
        with self.assertRaisesRegex(ValueError,'Only'):
            d.configuration(argparse.Namespace(case='r104'))

    def test_command_has_no_known_upper_bound(self):
        cfg=dict(seconds=1800)
        cmd=d.night.command_for('exe','instance',dict(variant='current'),cfg)
        self.assertNotIn('-u',cmd)
        self.assertIn('1795.0',cmd)
        self.assertIn('--exact-batch-size',cmd)
        self.assertEqual(cmd[cmd.index('--pool-mip')+1],'off')
        self.assertEqual(d.night.expected_echo('current')['profile_revision'],'10')
        self.assertEqual(d.night.expected_echo('current')['rank1_search'],'adaptive')

    def test_research_not_in_copy_scope(self):
        with mock.object(d.b,'git',return_value='packages_dvrp/application/dvrp/CMakeLists.txt\0'):
            names=d.source_names()
        self.assertTrue(names)
        self.assertFalse(any(x.startswith('reference/') for x in names))

    def test_full_validation_copies_both_reader_corpora(self):
        fixtures = d.reader_fixtures()
        root = 'packages_dvrp/application/dvrp/instance/'
        self.assertEqual(sum(p.startswith(root + 'legacy_java/') for p in fixtures), 434)
        self.assertEqual(sum(p.startswith(root + 'chen_xu_2006_event_v1/') for p in fixtures), 1120)
        self.assertEqual(len(fixtures), 434 + 1120)

    def test_private_patch_and_anchors(self):
        original={}
        ro=['packages/application/cvrp/src/'+n for n in ('main.cpp','main/src/cg.cpp','main/src/call_pricing.cpp',
            'main/src/solve_mip.cpp','pricing/include/run_labeling.hpp','pricing/include/pricing_functors.hpp')]
        ro+=['packages/branching/bbt/include/workflow.hpp']
        dv=['packages_dvrp/application/dvrp/src/'+n for n in ('pricing/src/pricing_controller.cpp',
            'pricing/src/labeling_common.cpp','column_generation/src/root_cg_controller.cpp',
            'branch_and_price/src/bp_controller.cpp','cuts/src/cut_controller.cpp','node/src/rmp_controller.cpp')]
        for engine,files in [('routeopt',ro),('dvrp',dv)]:
            with self.subTest(engine=engine),temporary() as temp:
                source=Path(temp)/'build/source';source.mkdir(parents=True)
                for name in files:
                    current=d.ROOT/name;original[current]=d.b.digest(current)
                    target=source/name;target.parent.mkdir(parents=True,exist_ok=True)
                    shutil.copy2(current,target)
                diff=p.patch_tree(source,engine)
                self.assertIn('pricing_begin',diff)
                self.assertIn('pricing_end',diff)
                self.assertIn('incumbent',diff)
                self.assertIn('node_begin',diff)
                if engine=='routeopt':
                    self.assertNotIn('DVRP_REPLAY_CALLS',(source/'c203_trace.hpp').read_text(encoding='utf-8'))
                    labeling=(source/'packages/application/cvrp/src/pricing/include/run_labeling.hpp').read_text(encoding='utf-8')
                    # Count starts AFTER initializeLabels resets the shared total.
                    self.assertLess(labeling.index('initializeLabels<dir'),
                                    labeling.index('traceDom=num_dominance_checks; //'))
                else:
                    trace=(source/'c203_trace.hpp').read_text(encoding='utf-8')
                    self.assertIn('std::getenv("DVRP_REPLAY_CALLS")',trace)
                    self.assertIn('if(!text||!*text)return ids;',trace)
                    self.assertIn('pricing_capture_unsupported',trace)
                    self.assertIn('replayInput(f,5,s,d,effective)',trace)
                    self.assertIn('f<<"ORDER "<<int(forward->topology)',trace)
                    self.assertIn('forward->topology!=backward->topology',trace)
                    self.assertIn('f<<"SLOTS "',trace)
                    self.assertIn('const auto replaySlots=bi.frontierSlots;',diff)
                    self.assertIn('bi.alignedBalance==o.routeoptSupply',diff)
                    self.assertIn('o.level==PricingLevel::Exact || o.routeoptSupply',diff)
                    self.assertIn('replayOptions,replaySlots,r',diff)
                    self.assertIn('int(forward->axis)',trace)
                    self.assertIn('o.cutDirectionSeconds.value_or(0.)',trace)
                    self.assertIn('int(o.splitResource)==1 && !d.relaxCapacity',trace)
                    self.assertIn('int(o.splitResource)==0 && d.relaxCapacity',trace)
                    self.assertIn('!supportedResources || !d.ng',trace)
                    self.assertIn('C203Trace::selectedReplay() && C203Trace::capturePrice',diff)
                    self.assertIn('C203Trace::rawDual=p.rawDualBuffer',diff)
                    self.assertIn('C203Trace::captureModel(rmp,lp',diff)
                    bp=(source/'packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp').read_text(encoding='utf-8')
                    # cgStatus can be empty on pruning, interruption or before CG.
                    self.assertIn('"has_cg_status",double(bool(log.cgStatus))',bp)
                    self.assertIn('log.cgStatus?double(int(*log.cgStatus)):-1.',bp)
                    self.assertNotIn('int(log.cgStatus)',bp)
                self.assertTrue((source/'c203_trace.hpp').is_file())
                with self.assertRaisesRegex(ValueError,'anchor'):p.patch_tree(source,engine)
        self.assertTrue(all(d.b.digest(file)==sha for file,sha in original.items()))

    def test_outside_build_rejected(self):
        with self.assertRaises(ValueError):
            p.patch_tree(d.ROOT,'routeopt')

    def test_trace_keeps_interrupted_call(self):
        events=d.parse_trace('irrelevant\nDIAG engine=dvrp event=pricing_begin t=1 call=1 level=2\n'
            'DIAG engine=dvrp event=pricing_progress t=6 call=1 labels=100 dominance=1000\n')
        summary=d.trace_summary(events)
        self.assertEqual(summary['completedCalls'],0)
        self.assertEqual(summary['unfinished'][0]['level'],2)
        self.assertEqual(summary['lastEvent']['labels'],100)
        self.assertEqual(summary['pricingSeconds'],0) # no invented completed duration

    def test_completed_trace(self):
        e=d.parse_trace('DIAG engine=routeopt event=pricing_begin t=1 call=2 level=2\n'
                        'DIAG engine=routeopt event=pricing_end t=4 call=2 seconds=3 level=2 candidates=6\n')
        r=d.trace_summary(e)
        self.assertEqual((r['pricingCalls'],r['completedCalls'],r['pricingSeconds']),(1,1,3))
        self.assertFalse(r['unfinished'])

    def test_node_identity_and_probe_tree_context(self):
        e=d.parse_trace('DIAG engine=routeopt event=node_begin t=1 call=0 node=0 depth=0\n'
            'DIAG engine=routeopt event=pricing_begin t=2 call=1 node=99 tree_node=0 level=2\n'
            'DIAG engine=routeopt event=pricing_end t=3 call=1 seconds=1 level=2\n'
            'DIAG engine=routeopt event=node_end t=4 call=1 node=0 seconds=3\n')
        r=d.trace_summary(e)
        self.assertEqual(r['expensiveCalls'][0]['node'],99)
        self.assertEqual(r['expensiveCalls'][0]['tree_node'],0)
        self.assertTrue(r['nodes'][0]['ended'])
        self.assertEqual(r['nodes'][0]['beginTime'],1)
        self.assertEqual(r['pricingByLevel']['2']['seconds'],1)
        with self.assertRaisesRegex(ValueError,'node end'):
            d.trace_summary(d.parse_trace('DIAG engine=dvrp event=node_end t=1 call=0 node=0\n'))

    def test_missing_cg_status_reported_as_unknown(self):
        events=d.parse_trace('DIAG engine=dvrp event=node_begin t=1 call=0 node=0 depth=0\n'
            'DIAG engine=dvrp event=node_end t=2 call=0 node=0 seconds=1 has_cg_status=0 cg_status=-1\n')
        with temporary() as temp:
            out=Path(temp)
            row=dict(engine='dvrp',status='TimeLimit',ub=None,lb=None,validated=False,
                execution=dict(wallSeconds=2,stopReason=None),trace=d.trace_summary(events))
            d.report(out,dict(config=dict(case='r211',seconds=1800)),[row])
            text=(out/'summary.md').read_text(encoding='utf-8')
            self.assertIn('| 0.0 | True | 1.0 | NA |',text)

    def test_physical_witness_local_discovery_and_global_adoption(self):
        stage=dict(customers={1:[10,0,1,0,90,0]},starts={0:[0,0,0,2]},depot=[0,0,100])
        with temporary() as temp:
            work=Path(temp);events=[dict(event='solve_begin',engine='dvrp',t=.5,call=0)]
            for wid,scope,source,t in ((1,1,1,1.),(2,0,3,2.)):
                obj=dict(engine='dvrp',t=t,node=0,scope=scope,source=source,upper=20.,
                         routes=[dict(start=0,customers=[1])])
                d.b.dump(work/f'incumbent-{wid}.json',obj)
                events.append(dict(event='incumbent',engine='dvrp',call=0,t=t+.1,witness=wid,
                    node=0,scope=scope,source=source,upper=20.))
            result=d.audit_incumbents(work,events,stage,20.,'dvrp')
            self.assertEqual(result['errors'],[])
            self.assertEqual(result['validated'],2)
            self.assertEqual(result['records'][0]['scopeName'],'node-CG')
            self.assertEqual(result['records'][1]['scopeName'],'tree')
            self.assertEqual(result['firstFeasible'],.5)
            self.assertEqual(result['bestAdopted'],20.)
            obj=d.b.read_json(work/'incumbent-1.json');obj['routes'][0]['customers']=[1,1]
            d.b.dump(work/'incumbent-1.json',obj)
            self.assertTrue(d.audit_incumbents(work,events,stage,20.,'dvrp')['errors'])

    def test_preparation_resume_keeps_r211_instead_of_falling_back_to_c203(self):
        with temporary() as temp:
            out=Path(temp);cfg=d.configuration(argparse.Namespace(case='r211',validation='none'))
            d.b.dump(out/'request.json',dict(schema=d.SCHEMA,config=cfg))
            args=argparse.Namespace(resume=True,case=None,seconds=None,memory_mib=None,
                validation=None,cplex_root=None,prepare_only=True)
            with mock.object(d,'prepare',return_value={'config':cfg}) as prepare,\
                 mock.object(d,'verify'),mock.object(d.night,'load_rows',return_value=[]),mock.object(d,'report'):
                self.assertEqual(d.run_batch(out,args),0)
                self.assertEqual(prepare.call_args.args[1]['case'],'r211')

    def test_ansi_prefix(self):
        e=d.parse_trace('\x1b[0mDIAG engine=routeopt event=pricing_begin t=1 call=1 level=2\n')
        self.assertEqual(e[0]['level'],2)

    def test_external_cutoff_truncated_tail(self):
        text=('DIAG engine=dvrp event=pricing_begin t=1 call=1 level=2\n'
              'DIAG engine=dvrp event=pricing_progress t=5 call=')
        with self.assertRaises(ValueError):d.parse_trace(text)
        events=d.parse_trace(text,allow_truncated_tail=True)
        self.assertEqual(len(events),1)
        self.assertEqual(len(d.trace_summary(events)['unfinished']),1)

    def test_truncation_does_not_hide_earlier_corruption(self):
        text=('DIAG engine=dvrp event=x t=nan call=1\n'
              'DIAG engine=dvrp event=pricing_progress t=5 call=')
        with self.assertRaises(ValueError):d.parse_trace(text,allow_truncated_tail=True)

    def test_bad_trace_rejected(self):
        for text in ('DIAG engine=dvrp event=x call=1 t=nan', 'DIAG event=x t=1 call=1'):
            with self.assertRaises(ValueError):d.parse_trace(text)
        with self.assertRaises(ValueError):
            d.trace_summary(d.parse_trace('DIAG engine=dvrp event=pricing_end t=1 call=1 seconds=0'))

    def test_localized_power_scheme(self):
        guid='381b4222-f694-41f0-9685-ff5bb260df2e'
        self.assertEqual(d.power_id('电源方案 GUID: '+guid+' (平衡)'),d.power_id('Power Scheme GUID: '+guid))

    def test_report_does_not_count_retried_attempt_twice(self):
        with temporary() as temp:
            out=Path(temp)
            row=dict(engine='routeopt',status='ExternalTimeLimit',ub=None,lb=None,validated=False,
                execution=dict(wallSeconds=1800,stopReason='ExternalTimeLimit'),trace=d.trace_summary([]))
            d.report(out,dict(config=dict(case='c203',seconds=1800)),[row,row])
            summary=json.loads((out/'summary.json').read_text(encoding='utf-8'))
            self.assertFalse(summary['complete'])
            self.assertEqual(len(summary['rows']),1)


if __name__=='__main__':unittest.main()
