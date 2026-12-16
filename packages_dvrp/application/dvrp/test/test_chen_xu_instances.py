"""Independent file-level checks of the published event_v1 data and generator."""

import csv
from collections import Counter, defaultdict
from decimal import Decimal
from hashlib import sha256
from math import hypot, floor
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import generate_chen_xu_instances as cx


class EventDatasetTest(unittest.TestCase):
    def test_full_corpus(self):
        with (cx.OUTPUT / "manifest.csv").open(encoding="ascii", newline="") as manifest:
            records = list(csv.DictReader(manifest))
        self.assertEqual(len(records), 1120)
        self.assertEqual({r["file"] for r in records}, {p.name for p in cx.OUTPUT.glob("*.txt")})
        self.assertEqual(len({r["stream_sha256"] for r in records}), 1120)
        self.assertEqual(Counter(int(r["initial"]) for r in records), {0: 640, 25: 160, 50: 160, 75: 160})
        profiles = defaultdict(set)
        for r in records:
            with self.subTest(file=r["file"]):
                base = (cx.SOURCE / (r["base"] + ".txt")).read_text(encoding="ascii")
                static = [line.split() for line in base.splitlines() if line.strip()]
                raw = (cx.OUTPUT / r["file"]).read_bytes()
                self.assertEqual(sha256(raw).hexdigest(), r["file_sha256"])
                self.assertEqual(sha256(base.encode("ascii")).hexdigest(), r["base_sha256_lf"])
                rows = [line.split() for line in raw.decode("ascii").splitlines() if line.strip()]
                self.assertEqual(rows[1:5], static[1:5])
                self.assertEqual(rows[5], static[5] + ["DISCLOSURE_TIME"])
                self.assertEqual([row[:-1] for row in rows[6:]], static[6:])
                times = tuple(Decimal(row[-1]) for row in rows[6:])
                self.assertEqual(times[0], 0)
                self.assertEqual(times[1:].count(0), int(r["initial"]))
                self.assertEqual(100 - times[1:].count(0), int(r["dynamic"]))
                self.assertEqual(len(set(times)), int(r["events_including_zero"]))
                profiles[r["base"]].add(times)
                _, x0, y0, _, _, horizon, _ = map(int, static[6])
                for row, release in zip(static[7:], times[1:], strict=True):
                    i, x, y, q, a, b, service = map(int, row)
                    travel = Decimal(floor(10 * hypot(x - x0, y - y0) + 1e-6)) / 10
                    upper = min(a, b - travel, horizon - service - 2 * travel)
                    self.assertTrue(0 <= upper / Decimal(2) <= release <= upper, i)
                    self.assertTrue(0 <= q <= int(static[3][1]), i)
                    start = max(a, release + travel)
                    self.assertLessEqual(start, b, i)
                    self.assertLessEqual(start + service + travel, horizon, i)
        self.assertEqual({case: len(p) for case, p in profiles.items()}, dict.fromkeys(cx.CASES, 20))

    def test_rc103_and_subset_reproducibility(self):
        _, limits, _ = cx.read_base("rc103")
        self.assertEqual(limits[4], 1350)
        single = cx.generate(["rc103"], 1, 42)["rc103_r01.txt"]
        self.assertEqual(single, (cx.OUTPUT / "rc103_r01.txt").read_bytes())
        self.assertIn(b"4 20 80 40 141 171 10 108.123366\n", single)
        self.assertNotEqual(single, cx.generate(["rc103"], 1, 43)["rc103_r01.txt"])

    def test_safety_and_zero_bounds(self):
        depot = (0, 0, 0, 0, 0, 20, 0)
        # Return deadline binds at 20-3-2*5=7; exactly feasible at time zero.
        self.assertEqual(cx.bounds([depot, (1, 3, 4, 1, 10, 19, 3)], 1), [0, 70])
        self.assertEqual(cx.bounds([depot, (1, 3, 4, 1, 5, 5, 0)], 1), [0, 0])
        for invalid in [(1, 3, 4, 2, 0, 10, 0), (1, 3, 4, 1, 0, 4, 0),
                        (1, 3, 4, 1, 13, 19, 3), (2, 3, 4, 1, 0, 10, 0)]:
            with self.assertRaises(ValueError):
                cx.bounds([depot, invalid], 1)

    def test_no_overwrite(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp) / "sample"
            files = cx.generate(["rc103"], 1, 42)
            with self.assertRaises(FileNotFoundError):
                cx.write_or_check(root, files, True)
            self.assertEqual(cx.write_or_check(root, files, False), "Generated")
            self.assertEqual(cx.write_or_check(root, files, True), "Verified")
            with self.assertRaises(ValueError):
                cx.write_or_check(root, cx.generate(["rc103"], 1, 43), False)
            self.assertEqual(cx.write_or_check(root, files, True), "Verified")
            with self.assertRaises(ValueError):
                cx.write_or_check(root, {"test.txt": b""}, False)


if __name__ == "__main__":
    unittest.main()
