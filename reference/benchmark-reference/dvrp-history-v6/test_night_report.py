"""Synthetic data only. No solver, logs or project state needed."""
import csv
import io
import unittest

from night_report import DAYS, FIXED, render


def day(rep=12, parent='r109', failed=None):
    return [dict(rep=rep, parent=parent, arm=m, complete=int(m != failed),
                 status='TimeLimit' if m == failed else 'Optimal',
                 dyn_s=8 if m == 'Q12N' else 10, total_s=9 if m == 'Q12N' else 11,
                 outer_s=12, distance=100 if m != failed else '')
            for m in DAYS]


def block(key, parent='c107', rep=12, stage=1):
    values = {'A': 10, 'Q12N': 7, 'Q12R': 8, 'Q12CN': 8, 'Q12CR': 9}
    return [dict(block=key, parent=parent, rep=rep, stage=stage, input_sha=key, arm=m,
                 status='Optimal', bp=values.get(m, 10)-.25, copy=.25, score=values.get(m, 10))
            for m in FIXED]


def roundtrip(rows):
    dst = io.StringIO()
    w = csv.DictWriter(dst, fieldnames=list(rows[0]))
    w.writeheader()
    w.writerows(rows)
    dst.seek(0)
    return list(csv.DictReader(dst))


class NightReportTest(unittest.TestCase):
    def test_empty_and_incomplete(self):
        self.assertIn('暂无', render([], [], []))
        output = render(day()[:-1], block('p')[:-1], [])
        self.assertEqual(output.count('待配齐 1 组'), 2)
        self.assertNotIn('30.00%', output)

    def test_same_parent_multiple_reps_and_common_completion(self):
        days = day() + day(13, failed='Q12R') + day(14)
        trials = block('a') + block('b', 'rc107', 13)
        captures = [dict(parent='c107', rep=12, reached=87, planned=100,
                         not_reached=13, complete=0, end='TimeLimit')]
        output = render(days, trials, captures)
        self.assertEqual(output, render(roundtrip(days), roundtrip(trials), roundtrip(captures)))
        self.assertIn('未到达 13', output)
        self.assertIn('共同完成 2 组', output)
        self.assertIn('| Q12N | 3/3 | 100.00% | 16.000 | 20.00% | 18.000 | 200.0 |', output)
        self.assertIn('| Q12R | 2/3 | 66.67%', output)
        self.assertIn('| Q12N | 14.000 | 30.00%', output)
        self.assertIn('33.33%', output)
        self.assertIn('RC107', output)

    def test_unproved_and_outlier(self):
        first = block('a')
        first[1].update(status='TimeLimit', score=45, bp=45)
        first[-1].update(status='NumericalUnresolved', score=45, bp=2)
        output = render(day(failed='A'), first + block('b', 'rc107'), [])
        self.assertIn('共同完成 0 组', output)
        self.assertIn('| Q12N | 52.000 | -160.00% | 1/2 | 1 | 0 | 1 | 0 |', output)
        self.assertIn('C107 r12 第 1 期', output)
        self.assertIn('同步去掉 1 个数值未证优状态', output)
        self.assertIn('30.00%', output)

    def test_reject_ambiguous_rows(self):
        with self.assertRaises(ValueError):
            render(day() + day(), [], [])
        for changes in (dict(input_sha='other'), dict(score=99), dict(rep=7)):
            rows = block('a')
            rows[0].update(changes)
            with self.assertRaises(ValueError):
                render([], rows, [])


if __name__ == '__main__':
    unittest.main()
