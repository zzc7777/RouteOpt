"""No solver or network use. Run with python -B full18_test.py."""
from collections import Counter
from contextlib import redirect_stdout
import csv
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

import full18 as f


def source(path, x, shift=0, solo=True):
    fields = ["mock", "", "VEHICLE", "NUMBER CAPACITY", "25 200", "", "CUSTOMER", "columns", "",
              "0 0 0 0 0 1000 0 0"]
    fields += [f"{i} {x} 0 1 0 999 0 {0 if solo and i < 100 else 1+shift}" for i in range(1, 101)]
    path.write_text("\n".join(fields) + "\n", encoding="ascii")


def payload(x):
    ids = " ".join(map(str, range(1, 100)))
    return (f"1 1 {x-1} 0 0 1000 99 1 1 0 0 99 0 -1\n" +
            "".join(f"{i} {x} 0 1 0 999 0\n" for i in range(2, 101)) +
            f"0 0 0 0 1 200\n1 1 {x} 0 {x} 199\n0 99 {ids}\n{ids}\n").encode()


def row(x, method, seconds, initial=False):
    seq = range(1, 100) if initial else range(2, 101)
    return dict(stage=0 if initial else 1, t=0 if initial else 1, n=99, ext=0 if initial else 1,
                fresh=0 if initial else 1, method=method, chosen="cold", status="Optimal", d6_on=0, touched=0,
                lb=2*x if initial else x, ub=2*x if initial else x, total=2*x if initial else 2*x-1,
                signature=("0:" if initial else "1:")+".".join(map(str, seq))+"|",
                bp=seconds-.01, copy=.01, seconds=seconds, newpool=0)


class Tests(unittest.TestCase):
    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.t = Path(td.name)
        self.out = self.t / "output with spaces"
        self.config = self.t / "config.json"
        self.model = self.t / "candidate net.bin"
        self.model.write_bytes(b"mock model")
        self.dummy = self.t / "dummy.exe"
        self.dummy.write_bytes(b"not executable")
        (self.t / "cplex2210.dll").write_bytes(b"mock")
        self.flags = dict(HP_ARM10="B", HP_METHOD="cut", HP_POLICY11="legacy18")
        self.params = dict(exe="dummy.exe", candidate="M", rule="R", arms={
            "A": {}, "R": dict(self.flags, HP_MODE18="cover"),
            "M": dict(self.flags, HP_MODE18="net", HP_MODEL18=self.model.name)})
        self.config.write_bytes(f.encoded(self.params))
        self.cases = []
        for x in (1, 2):
            path = self.t / f"mock {x}.txt"
            source(path, x)
            self.cases.append(dict(case=f"d{x}", parent=f"mock-{x}", file=str(path),
                                   sha=f.sha(path), planned=1, known_layout=False))

    def mock_run(self, cmd, cwd, env, stdout, **kw):
        self.assertNotIn("-u", cmd)
        self.assertNotIn("HG_FAKE", env)
        self.assertNotIn("HP_TARGET18", env)
        self.assertEqual(cmd[-1], "45")
        if "HP_CAPTURE" in env:
            self.assertNotIn("HP_REPLAY", env)
            self.assertEqual(env["HP_METHOD"], "record")
            x = int(f.instance(Path(cmd[1]))[1][1][0])
            Path(env["HP_CAPTURE"]).write_bytes(payload(x))
            seq = json.dumps(list(range(2, 101)), separators=(",", ":"))
            init = json.dumps(list(range(1, 100)), separators=(",", ":"))
            stdout.write((f"ROUTE stage=0 start=0 executed=true customers={init}\n"
                          f"ROUTE stage=1 start=1 executed=true customers={seq}\n"
                          "SUMMARY complete=true solve_calls=2\n").encode())
            zs = [row(x, "record", 14., True), row(x, "record", 4.)]
        else:
            self.assertEqual(cmd[1], env["HP_REPLAY"])
            self.assertTrue(Path(cmd[1]).read_bytes().splitlines()[0].endswith(b"-1"))
            x = int(Path(cmd[1]).read_bytes().splitlines()[1].split()[1])
            second = {None: 4., "cover": 3.75, "net": 3.}[env.get("HP_MODE18")]
            if second == 3.:
                self.assertEqual(f.Path(env["HP_MODEL18"]), self.model.resolve())
            zs = [row(x, env["HP_METHOD"], second)]
            (cwd / "switch.csv").write_bytes(f.table([dict(arm=env["HP_ARM10"])]))
            if "HP_MODE18" in env:
                active = env["HP_MODE18"] == "net"
                (cwd / "rebuild.csv").write_bytes(f.table([dict(
                    stage=1, mode=env["HP_MODE18"], source="all", actions=4, offered=1,
                    network_s=.001 if active else 0.)]))
        Path(env["HP_CSV"]).write_bytes(f.table(zs))
        return SimpleNamespace(returncode=0)

    def freeze(self):
        with patch.object(f, "panel", return_value=(self.cases, [])), redirect_stdout(io.StringIO()):
            f.main(["freeze", "--declare-unseen", "--config", str(self.config), "--out", str(self.out)])

    def test_resume_full_check(self):
        self.freeze()
        with patch.dict(os.environ, HG_FAKE="1", HP_TARGET18="absent"), \
             patch.object(f, "resource_check", return_value={"cpu_pct": 12, "free_gib": 3}), \
             patch.object(f.subprocess, "run", side_effect=self.mock_run) as launch, redirect_stdout(io.StringIO()):
            run = ["run", "--out", str(self.out)]
            self.assertEqual(3, f.main(run+["--max-jobs", "5"]))
            self.assertFalse((self.out/"summary.json").exists())
            with self.assertRaisesRegex(ValueError, "Missing result"):
                f.main(["check", "--out", str(self.out)])
            self.assertEqual(0, f.main(run))
            self.assertEqual(0, f.main(["check", "--out", str(self.out)]))
            self.assertEqual(launch.call_count, 14)
            summary = f.read(self.out/"summary.json")
            self.assertEqual(summary["saving_pct"]["M"], 25)
            self.assertEqual(summary["score45_s"], {"A": 8., "M": 6., "R": 7.5})
            self.assertEqual(summary["incremental_share"], .75)
            self.assertEqual(summary["candidate_network_active_trials"], 4)
            self.assertTrue(summary["meets_external_project_screen"])
            next((self.out/"p1").rglob("stages.csv")).write_text("corrupt")
            with self.assertRaisesRegex(ValueError, "Bad output"):
                f.main(run)
            self.assertEqual(launch.call_count, 14)

    def test_irrevocable_flags(self):
        self.params["arms"]["M"]["HP_MODE18"] = "teacher"
        self.config.write_bytes(f.encoded(self.params))
        with self.assertRaisesRegex(ValueError, "disallowed"):
            f.specification(self.config)
        self.params["arms"]["M"].update(HP_MODE18="net", HP_TARGET18="x")
        self.config.write_bytes(f.encoded(self.params))
        with self.assertRaisesRegex(ValueError, "Forbidden"):
            f.specification(self.config)

    def test_error_cannot_produce_speedup(self):
        self.freeze()
        def failure(cmd,cwd,env,stdout,**kwargs):
            ret=self.mock_run(cmd,cwd,env,stdout,**kwargs)
            if env.get("HP_METHOD")=="cold":
                current=Path(env["HP_CSV"])
                z,=f.rows(current)
                z["status"]="Error"
                current.write_bytes(f.table([z]))
            return ret
        with patch.object(f,"resource_check",return_value={"cpu_pct":5,"free_gib":3}), \
             patch.object(f.subprocess,"run",side_effect=failure),redirect_stdout(io.StringIO()):
            self.assertEqual(0,f.main(["run","--out",str(self.out)]))
            result=f.read(self.out/"summary.json")
            self.assertFalse(result["meets_external_project_screen"])
            self.assertIsNone(result["saving_pct"])
            self.assertTrue(all(not z["saving_pct"] for z in f.rows(self.out/"coordinates.csv")))

    def test_lock(self):
        self.freeze()
        for src in [self.model, self.config, self.dummy, self.out/"lock.json", Path(self.cases[0]["file"])]:
            raw = src.read_bytes()
            src.write_bytes(raw + b"mod")
            with self.assertRaises(ValueError):
                f.load_lock(self.out)
            src.write_bytes(raw)
        f.load_lock(self.out)

    def test_matched_rule(self):
        self.params["arms"]["M"].update(HP_NOVEL18=1.5)
        self.config.write_bytes(f.encoded(self.params))
        f.specification(self.config)
        self.params["arms"]["M"].update(HP_K18=999)
        self.config.write_bytes(f.encoded(self.params))
        with self.assertRaisesRegex(ValueError, "matched"):
            f.specification(self.config)

    def test_stops_are_not_dropped(self):
        s = self.t/"s.dat"
        s.write_bytes(payload(1))
        state, body, history = next(f.captures(s))
        z = row(1, "cold", 46.9)
        self.assertEqual(45, f.inspect(z, state, "cold", {}))
        z.update(bp=.1, seconds=.11, status="TimeLimit", ub=-1, signature="")
        self.assertEqual(45, f.inspect(z, state, "cold", {}))
        z.update(status="Error")
        self.assertEqual(45, f.inspect(z, state, "cold", {}))
        with self.assertRaises(ValueError):
            f.inspect(dict(z, seconds=0.), state, "cold", {})

    def test_cold_stop_state(self):
        folder = self.t/"cold"
        folder.mkdir()
        (folder/"states.dat").write_bytes(payload(2))
        init = json.dumps(list(range(1, 100)), separators=(",", ":"))
        (folder/"log.txt").write_text(f"ROUTE stage=0 start=0 executed=true customers={init}\n"
                                      "SUMMARY complete=false solve_calls=2\n")
        stop = dict(row(2, "record", 45.6), status="TimeLimit", ub=-1, signature="")
        (folder/"stages.csv").write_bytes(f.table([row(2, "record", 1., True), stop]))
        day, blocks, refs = f.recorded(self.cases[1], folder)
        self.assertEqual((day["reached"], day["complete"], len(blocks), refs), (1, 0, 1, {}))
        (folder/"states.dat").write_bytes(b"")
        with self.assertRaisesRegex(ValueError, "Missing stage"):
            f.recorded(self.cases[1], folder)

    def test_route_and_disclosure_validation(self):
        s = self.t/"s.dat"
        s.write_bytes(payload(1))
        state, _, _ = next(f.captures(s))
        z = row(1, "cold", 1.)
        for invalid in [dict(lb=0), dict(ub=3), dict(signature="0:1.1|"), dict(total=2), dict(stage=2)]:
            with self.assertRaises(ValueError):
                f.inspect(dict(z, **invalid), state, "cold", {})
        with self.assertRaises(ValueError):
            f.inspect(z, state, "cold", {1: 5.})
        s.write_bytes(payload(1).replace(b"-1\n", b"3\n"))
        with self.assertRaisesRegex(ValueError, "Nonmasked"):
            list(f.captures(s))
        with self.assertRaisesRegex(ValueError, "infeasible"):
            f.visit((0, 0, 0, 0), (2,), state[3], state[5])
        with self.assertRaisesRegex(ValueError, "infeasible"):
            f.visit((0, 0, 0, 100), (2,), state[3], (0, 0, .1))

    def test_balanced(self):
        jobs = list(f.schedule(range(15), "ARM"))
        self.assertEqual(len(jobs), 90)
        for p in (1, 2):
            self.assertEqual(set(Counter((a, i) for q, k, i, a in jobs if p == q).values()), {5})
        self.assertEqual([(k, a) for p, k, i, a in jobs if p == 1],
                         [(k, a) for p, k, i, a in reversed(jobs) if p == 2])

    def test_external_guard(self):
        original = f.identity(Path(self.cases[0]["file"]))
        changed = self.t/"copy.txt"
        source(changed, 1, shift=1)
        self.assertEqual(f.identity(changed)[0], original[0])
        fake = self.t/"bench"
        (fake/f.EVENT).mkdir(parents=True)
        (fake/f.BENCH).mkdir(parents=True)
        ids = [dict(parent=f"p{i}", split="train" if i < 24 else ("val" if i < 32 else "test")) for i in range(56)]
        refs = []
        for i, ent in enumerate(ids):
            ref = fake/f.EVENT/(ent["parent"]+".txt")
            source(ref, i+101)
            refs.append(dict(base=ent["parent"], replicate=1, file=ref.name, file_sha256=f.sha(ref)))
        p, e = fake/f.BENCH/"parents.csv", fake/f.EVENT/"manifest.csv"
        p.write_bytes(f.table(ids))
        e.write_bytes(f.table(refs))
        (p.parent/"protocol.json").write_bytes(f.encoded(dict(
            sha256_lf={p.name: f.digest(p.read_bytes().replace(b"\r\n", b"\n"))},
            reference_only=dict(manifest_sha256_lf=f.digest(e.read_bytes().replace(b"\r\n", b"\n"))))))
        src = self.t/"external.csv"
        args = SimpleNamespace(project=fake, mode="external", replicate=None, manifest=src, declare_unseen=False)
        with self.assertRaisesRegex(ValueError, "External"):
            f.panel(args)
        args.declare_unseen = True
        roster = [dict(file=c["file"], parent=c["parent"], source="unit test") for c in self.cases]
        source(Path(self.cases[0]["file"]), 1, solo=False)
        src.write_bytes(f.table(roster))
        with self.assertRaisesRegex(ValueError, "exactly one"):
            f.panel(args)
        for i, c in enumerate(self.cases):
            source(Path(c["file"]), i+1, solo=True)
        source(changed, 1, shift=1, solo=True)
        src.write_bytes(f.table(roster + [dict(roster[0], file=changed.name)]))
        self.assertEqual(len(f.panel(args)[0]), 3)
        src.write_bytes(f.table(roster + [dict(roster[0], file=changed.name, parent="alias")]))
        with self.assertRaisesRegex(ValueError, "1:1"):
            f.panel(args)
        source(changed, 101, shift=1)
        src.write_bytes(f.table(roster + [dict(roster[0], file=changed.name, parent="alias")]))
        with self.assertRaisesRegex(ValueError, "known parent"):
            f.panel(args)


if __name__ == "__main__":
    unittest.main()

