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

    def test_command_has_no_known_upper_bound(self):
        cfg=dict(seconds=1800)
        cmd=d.night.command_for('exe','instance',dict(variant='current'),cfg)
        self.assertNotIn('-u',cmd)
        self.assertIn('1795.0',cmd)
        self.assertIn('--exact-batch-size',cmd)

    def test_research_not_in_copy_scope(self):
        with mock.object(d.b,'git',return_value='packages_dvrp/application/dvrp/CMakeLists.txt\0'):
            names=d.source_names()
        self.assertTrue(names)
        self.assertFalse(any(x.startswith('reference/') for x in names))

    def test_private_patch_and_anchors(self):
        original={}
        ro=['main/src/cg.cpp','pricing/include/run_labeling.hpp','pricing/include/pricing_functors.hpp']
        dv=['pricing/src/pricing_controller.cpp','pricing/src/labeling_common.cpp',
            'column_generation/src/root_cg_controller.cpp']
        for engine,base,files in [('routeopt','packages/application/cvrp/src/',ro),
                                  ('dvrp','packages_dvrp/application/dvrp/src/',dv)]:
            with self.subTest(engine=engine),temporary() as temp:
                source=Path(temp)/'build/source';source.mkdir(parents=True)
                for name in files:
                    current=d.ROOT/(base+name);original[current]=d.b.digest(current)
                    target=source/(base+name);target.parent.mkdir(parents=True,exist_ok=True)
                    shutil.copy2(current,target)
                diff=p.patch_tree(source,engine)
                self.assertIn('pricing_begin',diff)
                self.assertIn('pricing_end',diff)
                if engine=='routeopt':
                    labeling=(source/(base+'pricing/include/run_labeling.hpp')).read_text(encoding='utf-8')
                    # Count starts AFTER initializeLabels resets the shared total.
                    self.assertLess(labeling.index('initializeLabels<dir'),
                                    labeling.index('traceDom=num_dominance_checks; //'))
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
