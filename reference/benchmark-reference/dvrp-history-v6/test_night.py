"""Regression tests for overnight queue, window, locks and partial results. No solves."""
import contextlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import night as n


class QueueTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='night-clock-')
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name).resolve()
        self.scope = contextlib.ExitStack()
        self.addCleanup(self.scope.close)
        self.scope.enter_context(patch.multiple(n, HOME=self.home, STOP=self.home/'pause.request'))
        self.scope.enter_context(patch.object(n,'emit'))

    def test_timed_stop_before_launch_and_between_whole_days(self):
        with patch.object(n.time, 'monotonic', return_value=100):
            n.budget(101)
            n.budget(401, True)
            for cutoff, whole in [(100, False), (399, True)]:
                with self.assertRaises(n.Finish):
                    n.budget(cutoff, whole)
        with n.f.exclusive(self.home):
            with patch('builtins.print'):
                n.control('stop')
            self.assertEqual(n.STOP.read_bytes(), n.MARK)
            with self.assertRaises(n.Finish):
                n.budget(float('inf'))
        n.release()
        self.assertFalse(n.STOP.exists())

    def test_cli_waits_and_keeps_clock_cap(self):
        for wait, target in ((0,8.5*3600), (3600,9*3600)):
            with patch.object(n,'design',return_value={}), patch.object(n,'Study') as run, \
                 patch.object(n,'ORIGINAL', self.home), patch.object(n.time,'sleep'), \
                 patch.object(n.launch09,'busy',side_effect=[True,False,False]), \
                 patch.object(n.time,'monotonic',side_effect=[0,0,0,0,wait]):
                run.return_value.execute.return_value = 0
                n.night('run')
                run.assert_called_once_with({},False,target)

    def test_unrelated_pause_is_preserved(self):
        n.STOP.write_bytes(b'foreign')
        n.release()
        self.assertEqual(n.STOP.read_bytes(), b'foreign')
        with self.assertRaises(n.Finish):
            n.budget(float('inf'))

    def test_receipts_can_be_audited_past_deadline(self):
        run = n.Study({}, True, 0)
        with patch.object(n,'ready') as launch:
            with self.assertRaises(n.Finish):
                run.before(self.home, False)
            (self.home/'receipt.json').write_text('{}', encoding='utf-8')
            self.assertFalse(run.before(self.home, True))
            launch.assert_not_called()

    def test_missing_verified_receipt_is_not_an_early_success(self):
        orphan = self.home/'r12'/'x'/'receipt.json'
        orphan.parent.mkdir(parents=True)
        orphan.write_text('{}', encoding='utf-8')
        with self.assertRaisesRegex(ValueError,'gap'):
            n.Study({'rounds':[]},True,0).execute()


if __name__ == '__main__':
    unittest.main()
