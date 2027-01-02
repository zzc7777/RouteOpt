"""Synthetic chronological receipts only. No solver starts or project results."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import night_day as nd


class NightDayTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix='night-history-')
        self.addCleanup(scratch.cleanup)
        self.place = Path(scratch.name).resolve()/'case'
        self.case = dict(file=str(self.place.parent/'toy.txt'), parent='c107', replicate=3,
                         planned=2, known_layout=True, case='c107_r03')
        points = {0:(0,0,0,0,10,0,0), 1:(1,0,1,0,10,0,1), 2:(2,0,1,0,10,0,2)}
        self.status, self.code, self.message = nd.STOP, 1, nd.MESSAGE
        for context in (patch.object(nd.pr, 'WORK', self.place.parent),
                        patch.object(nd.f, 'instance', return_value=(3, points, [0.,1.,2.])),
                        patch.object(nd.pr, 'child', side_effect=self.child)):
            self.solver = context.start()
            self.addCleanup(context.stop)

    def child(self, exe, source, flags, folder, kind):
        folder.mkdir(parents=True)
        recording = kind == 'record'
        if recording:
            (folder/'states.dat').write_text(
                '1 1 0 0 0 10 1 0 0 0 0 0 0 -1\n1 1 0 1 0 10 0\n0 0 0 0 1 3\n\n', encoding='ascii')
        initial = dict(method=flags['HP_METHOD'], chosen='cold', stage=0, t=0, n=0, ext=0,
                       fresh=0, status='Optimal', signature='', lb=0, ub=0, total=0, bp=0,
                       copy=0, seconds=0, d6_on=0, touched=0, oldpool=0, newpool=0,
                       prior_t20=0, prior_n20=0, prior_routes20=0, actions20=0, early20=0,
                       later20=0, network20=0, nodes=0, it=0, lp=0, exact=0, light_s=0,
                       heavy_s=0, exact_s=0, addH=0, addD=0)
        stop = dict(initial, stage=1, t=1, n=1, fresh=1, status=self.status, ub=-1)
        (folder/'stages.csv').write_bytes(nd.f.table([initial, stop]))
        (folder/'log.txt').write_text(
            'CONFIG solver="CPLEX" profile="aligned"\nRUN search_cutoff=NA stage_seconds=45\n'
            'STAGE id=0 time=0 external_starts=0 customers=[] fixed_cost=0 next_event=1\n'
            'START stage=0 key=0 customer=0 x=0 y=0 time=0 remaining_capacity=3\n'
            'SOLVE stage=0 status=Optimal executed=true\n'
            'ADVANCE stage=0 operation=event from=0 to=1 distance=0 cumulative=0\n'
            'STAGE id=1 time=1 external_starts=0 customers=[1] fixed_cost=0 next_event=2\n'
            'START stage=1 key=0 customer=0 x=0 y=0 time=1 remaining_capacity=3\n'
            f'SOLVE stage=1 status={self.status} executed=false message="{self.message}"\n'
            'SUMMARY status=StoppedError complete=false stage=1 solve_calls=2 served=0 '
            f'actual_distance=0 seconds=0 bp_status={self.status} message="BP {self.status}: {self.message}"\n'
            'WALL seconds=0\n', encoding='utf-8')
        if self.code == 1:
            raise ValueError(([str(exe), str(source), *nd.pr.PARAMS], 1))
        return .01, self.code

    def invoke(self, verify=False, recording=False):
        if recording:
            return nd.capture_run(self.place, [3, 'c107', 'record'], 'spec', self.case,
                                  dict(nd.f.CONTROL, HP_METHOD='record'), verify)
        return nd.day_run(self.place, [3, 'c107', 'A'], 'spec', self.case,
                          dict(HP_METHOD='cold', HP_DAY20='1'), verify)

    def test_numerical_day_is_incomplete_and_receipt_is_checked(self):
        with self.assertRaises(ValueError):
            self.invoke(True)
        self.solver.assert_not_called()
        result, states = self.invoke()
        self.assertEqual((result['status'], result['complete'], result['rep']), (nd.STOP, 0, 3))
        self.assertEqual(result['audit'], 'numerical-prefix')
        self.assertEqual(len(states), 2)
        self.assertEqual(self.invoke(True), (result, states))
        self.assertEqual(self.invoke(), (result, states))
        self.assertEqual(self.solver.call_count, 1)
        saved = nd.f.read(self.place/'receipt.json')
        self.assertEqual(saved['code'], 1)
        (self.place/saved['folder']/'log.txt').write_text('altered', encoding='utf-8')
        with self.assertRaises(ValueError):
            self.invoke(True)

    def test_recorded_stop_includes_terminal_input_without_an_answer(self):
        result, blocks, baseline = self.invoke(recording=True)
        self.assertEqual((result['reached'], result['not_reached'], result['rep']), (1,1,3))
        self.assertEqual(result['end'], nd.STOP)
        self.assertEqual(len(blocks), 1)
        self.assertFalse(baseline)
        self.assertEqual(self.invoke(True, True), (result, blocks, baseline))

    def test_unrecognized_diagnostic_is_not_recoverable(self):
        self.message = 'unrelated solver error'
        with self.assertRaises(ValueError):
            self.invoke()
        self.assertFalse((self.place/'receipt.json').exists())

    def test_timeout_uses_original_audit(self):
        self.status, self.code, self.message = 'TimeLimit', 4, 'time limit'
        result, _ = self.invoke()
        self.assertEqual(result['audit'], 'day.verify')
        self.assertEqual(result['status'], 'TimeLimit')
        self.assertFalse(result['complete'])


if __name__ == '__main__':
    unittest.main()
