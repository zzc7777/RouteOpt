"""Offline tests for run-ai.cmd's helper. No solver or user experiment files."""
import contextlib
import io
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import launch09 as cli
import recover09 as recovery


class LauncherTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='r09-launch-')
        self.addCleanup(tmp.cleanup)
        work = Path(tmp.name).resolve()
        ctl = work / 'cmd09'
        run = work / 'fixed' / 'paired09'
        ctl.mkdir()
        run.mkdir(parents=True)
        self.enter(patch.multiple(cli, CONTROL=ctl, OUT=run, LOG=ctl/'run.log', STOP=work/'STOP'))
        self.enter(contextlib.redirect_stdout(io.StringIO()))

    def enter(self, context):
        value = context.__enter__()
        self.addCleanup(context.__exit__, None, None, None)
        return value

    def test_pause_requires_active_runner_and_preserves_other_stop(self):
        cli.request_stop()
        self.assertFalse(cli.STOP.exists())
        with cli.job.f.exclusive(cli.CONTROL), cli.job.f.exclusive(cli.OUT):
            cli.request_stop()
            self.assertEqual(cli.STOP.read_bytes(), cli.REQUEST)
        cli.release_request()
        self.assertFalse(cli.STOP.exists())
        cli.STOP.write_bytes(b'other research run')
        with patch.object(cli, 'stage') as stage:
            self.assertEqual(cli.launch('run'), 1)
            stage.assert_not_called()
        self.assertEqual(cli.STOP.read_bytes(), b'other research run')

    def test_resume_verifies_before_publishing_and_preserves_logs(self):
        (cli.OUT / 'plan.json').write_text('{}', encoding='utf-8')
        with patch.object(cli, 'stage', side_effect=InterruptedError('pause')):
            self.assertEqual(cli.launch('run'), 2)
        with patch.object(cli, 'stage', side_effect=[None, ValueError('bad receipt')]):
            self.assertEqual(cli.launch('resume'), 1)
        self.assertFalse((cli.OUT / 'report.md').exists())
        with patch.object(cli, 'stage') as stage, patch.object(cli, 'report', return_value='OK'):
            self.assertEqual(cli.launch('resume'), 0)
            self.assertEqual(cli.launch('run'), 0)
            self.assertEqual([a.args[0] for a in stage.call_args_list], ['run', 'verify', 'verify'])
        self.assertEqual((cli.OUT / 'report.md').read_bytes(), b'OK')
        log = cli.LOG.read_text(encoding='utf-8')
        for token in ('PAUSED', 'bad receipt', 'VERIFIED'):
            self.assertIn(token, log)


    def test_only_a_confirmed_numerical_stop_is_counted(self):
        folder = cli.OUT / 'case'
        folder.mkdir()
        log = folder / 'log.txt'
        log.write_text(recovery.MESSAGE + '\n', encoding='utf-8')
        row = dict(status=recovery.NUMERIC, chosen='cut', fresh='1')
        recovery.validate_exit(folder, row, 1, 'cut')
        for status, code in [('TimeLimit', 1), ('Error', 1), ('Optimal', 1),
                             (recovery.NUMERIC, 0), (recovery.NUMERIC, 2)]:
            with self.assertRaises(ValueError):
                recovery.validate_exit(folder, dict(row, status=status), code, 'cut')
        with self.assertRaises(ValueError):
            recovery.validate_exit(folder, row, 1, 'cold')
        log.write_text('unexpected failure\n' + recovery.MESSAGE, encoding='utf-8')
        with self.assertRaises(ValueError):
            recovery.validate_exit(folder, row, 1, 'cut')

    def test_resume_preserves_real_exit_and_rechecks_evidence(self):
        place, source = cli.OUT/'case', cli.OUT/'input.dat'
        flags = {'HP_METHOD': 'cut'}
        args = place, [1, 'case', 'R'], 'plan', source, flags
        def fail(exe, src, options, dest, kind):
            dest.mkdir(parents=True)
            (dest/'log.txt').write_text(recovery.MESSAGE+'\n', encoding='utf-8')
            (dest/'stages.csv').write_bytes(cli.job.f.table([dict(status=recovery.NUMERIC,
                  fresh=1, chosen='cut', bp=0, copy=0, stage=1)]))
            raise ValueError(([str(exe), str(src), *cli.job.pr.PARAMS], 1))
        with patch.object(cli.job.pr, 'child', side_effect=fail) as solver:
            with self.assertRaises(ValueError):
                recovery.trial(*args, True)
            solver.assert_not_called()
            where, record, receipt = recovery.trial(*args, False)
            self.assertEqual(receipt['code'], 1)
            self.assertEqual(record['status'], 'NumericalUnresolved')
            self.assertEqual(recovery.trial(*args, True)[2], receipt)
            self.assertEqual(recovery.trial(*args, False)[2], receipt)
            self.assertEqual(solver.call_count, 1)
            (where/'log.txt').write_text('altered', encoding='utf-8')
            with self.assertRaises(ValueError):
                recovery.trial(*args, True)

    def test_unknown_exit_never_produces_a_receipt(self):
        place = cli.OUT/'case'
        with patch.object(cli.job.pr, 'child', side_effect=ValueError(('unknown', 1))):
            with self.assertRaises(ValueError):
                recovery.trial(place, [1, 'case', 'A'], 'x', cli.OUT/'i', {'HP_METHOD':'cold'}, False)
        self.assertFalse((place/'receipt.json').exists())

    def test_complete_report_from_synthetic_pairs(self):
        records, days = [], []
        for parent, n in cli.PARENTS.items():
            days.append(dict(parent=parent, reached=n, not_reached=100-n))
            for j in range(1, n+1):
                key = f'{parent}-{j}'
                for m in cli.METHODS:
                    score = {'A': 10., 'Q12R': 9., 'Q12N': 8.}.get(m, 8.5)
                    records.append(dict(block=key, input_sha=key, parent=parent, arm=m,
                                        stage=j, repeat=1, score=score, status='Optimal',
                                        bp=score, copy=0., outer=score, network20=0., lp=1.,
                                        root=1., light_s=1., heavy_s=1., exact_s=1., nodes=1,
                                        inference_count=int(m.endswith(('N','X')))))
        self.assertEqual(len(records), 5870)
        stats, parents = cli.job.st.summary(records, list(cli.METHODS), 1)
        effects = cli.job.st.contrasts(records, list(cli.METHODS), 1)
        for name, data in [('summary', stats), ('parents', parents), ('effects', effects), ('reach', days)]:
            (cli.OUT / (name+'.csv')).write_bytes(cli.job.f.table(data))
        report = cli.report(cli.OUT)
        self.assertIn('4696.000 | 20.00%', report)
        self.assertIn('Q12N | Q12R | +587.000 | 11.11% | 50.00%', report)
        self.assertIn('RC107 | 87 |', report)
        records[6].update(status=recovery.NUMERIC, score=45., bp=2.7)
        (cli.OUT / 'trials.csv').write_bytes(cli.job.f.table(records))
        extra = cli.failure_notes(cli.OUT)
        self.assertIn('Q12CR', extra)
        self.assertIn('586', extra)
        self.assertIn('NumericalUnresolved', extra)
        self.assertIn('20.00%', extra)
        (cli.OUT / 'reach.csv').write_bytes(cli.job.f.table(days[:-1]))
        with self.assertRaises(ValueError):
            cli.report(cli.OUT)


if __name__ == '__main__':
    unittest.main()
