"""Small synthetic DP18 tests, no calls to the solver.

python -B test_net18.py --parents ../../dvrp-history-v1/parents.csv --cpp
"""
import argparse
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory
import unittest
import numpy as np
import torch
from fit18 import (Group, RouteAttention, benefit_targets, fit, groups, loss, pack,
                   read_routes, support_targets)

HERE = Path(__file__).resolve().parent
PARENTS, CPP = None, False
ROUTES = b"2 3 2 .7 1.2\n3 -4 2 3 .2 .2\n1 9 -2 1\n2 2 3 0 0\n"
TEACHER = b"2 50 22\n.8 4 2 3\n.2 0 3 2\n"


def example(raw=ROUTES):
    routes, x = read_routes(raw)
    y, z = support_targets(routes, TEACHER, .08)
    return Group.make("c101_demo", "c101", x, y, z, 1., routes)


def options(root):
    return argparse.Namespace(device="cpu", seed=123, deterministic=True, objective="support",
                              epochs=5, lr=.02, edge_share=.08, row_share=.5, temperature=1.,
                              manifest=root / "dataset.csv", output=root / "tmp.txt", parents=PARENTS,
                              labels=None, holdout="c105", init=None, top=1, batch_size=2, mask_columns="")


def mock(root):
    (root / "feats.txt").write_bytes(ROUTES)
    (root / "teacher.txt").write_bytes(TEACHER)
    (root / "benefit.txt").write_bytes(b".750\n2.1\n.25\n-.3\n")
    args = options(root)
    args.manifest.write_text("block,parent,file,target,benefits\n" + "".join(
        f"{p}_demo,{p},feats.txt,teacher.txt,benefit.txt\n" for p in ("c101", "c105")), encoding="ascii")
    return args


class Tests(unittest.TestCase):
    def setUp(self):
        torch.manual_seed(91)
        torch.set_num_threads(1)

    def test_starts_and_order(self):
        q, x = read_routes(ROUTES)
        y, exact = support_targets(q, TEACHER, 0.)
        np.testing.assert_allclose(exact, [.2, .8, 0, 0])
        np.testing.assert_allclose(y, exact)
        soft, _ = support_targets(q, TEACHER, .08)
        self.assertGreater(soft[3], 0.)
        with self.assertRaises(ValueError):
            read_routes(b"2 2 2 3.1 0\n")
        with self.assertRaises(ValueError):
            read_routes(b"2 1 -1 3.1 0\n")
        with self.assertRaises(ValueError):
            read_routes(b"2 2 3 nan\n")
        with self.assertRaises(ValueError):
            benefit_targets(q, b"1 2 3", 1.)

    def test_graph_permutation_and_isolation(self):
        g = example()
        net = RouteAttention(2)
        net.normalize([g])
        ref = net(pack([g], "cpu"))
        rev = example(b"\n".join(ROUTES.splitlines()[::-1]))
        double = net(pack([g, rev], "cpu"))
        torch.testing.assert_close(ref, double[:4])
        torch.testing.assert_close(ref, double[4:].flip(0))
        # Replacing the route sharing customers 2,3 by unrelated rows changes
        # scores on those neighbors while the separate row 9 stays untouched.
        isolated = net(pack([example(ROUTES.replace(b"-4 2 3", b"-4 6 7"))], "cpu"))
        self.assertGreater(abs(float(ref[0] - isolated[0])), 1.e-6)
        self.assertEqual(float(ref[2]), float(isolated[2]))
        b = pack([g], "cpu")
        loss(ref, b, .5).backward()
        self.assertGreater(net.query.weight.grad.abs().sum().item(), 1.e-6)

    def test_roundtrip(self):
        g = example()
        model = RouteAttention(2)
        model.normalize([g])
        raw = model.encode()
        self.assertEqual(RouteAttention.decode(raw).encode(), raw)
        with self.assertRaises(ValueError):
            RouteAttention.decode(raw + b"1 \n")

    def test_refuse_mixed_split(self):
        if not PARENTS:
            self.skipTest("--parents not supplied")
        with TemporaryDirectory() as tmp:
            args = mock(Path(tmp))
            train, val, _ = groups(args)
            self.assertEqual(([g.parent for g in train], [g.parent for g in val]), (["c101"], ["c105"]))
            for record in ("c103_demo,c103,not-a-file", "rc107_r04_30,rc107,not-a-file",
                           "r211_demo,c101,not-a-file", "c101_demo,c101,not-a-file"):
                args.manifest.write_text("block,parent,file\nc101_demo,c101,not-a-file\n" +
                                         record + "\n", encoding="ascii")
                with self.assertRaisesRegex(ValueError, "invalid, nontrain"):
                    groups(args)

    def test_training_and_feedback(self):
        if not PARENTS:
            self.skipTest("--parents not supplied")
        with TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()):
            args = mock(Path(tmp))
            fit(args)
            info = json.loads((Path(tmp) / "tmp.txt.json").read_bytes())
            self.assertEqual((info["fit_parents"], info["internal_parents"]), (["c101"], ["c105"]))
            self.assertLess(info["history"][-1]["train_loss"], info["history"][0]["train_loss"])
            args.init, args.output = args.output, Path(tmp) / "benefits.txt"
            args.holdout, args.objective = "none", "benefit"
            fit(args)
            info = json.loads((Path(tmp) / "benefits.txt.json").read_bytes())
            self.assertEqual(info["fit_parents"], ["c101", "c105"])
            args.init, args.output = args.output, Path(tmp) / "forbidden.txt"
            args.holdout = "c105"
            with self.assertRaisesRegex(ValueError, "parent leakage"):
                fit(args)

    def test_feature_mask(self):
        if not PARENTS:
            self.skipTest("--parents not supplied")
        with TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()):
            args = mock(Path(tmp))
            args.mask_columns = "0"
            fit(args)
            info = json.loads((Path(tmp) / "tmp.txt.json").read_bytes())
            self.assertEqual(info["mask_columns"], [0])
            net = RouteAttention.decode(args.output.read_bytes())
            self.assertEqual(float(net.mu[0]), 0.)
            self.assertEqual(float(net.scale[0]), 0.)
            self.assertGreater(float(net.scale[1]), 0.)
            b = pack([example()], "cpu")
            ref = net(b)
            b["x"][:, 0] += 2.e5
            torch.testing.assert_close(ref, net(b), atol=0, rtol=0)
            args.output = Path(tmp) / "invalid.txt"
            args.mask_columns = "-1,2"
            with self.assertRaisesRegex(ValueError, "out-of-range"):
                fit(args)

    def test_cpp(self):
        if not CPP:
            self.skipTest("--cpp not selected")
        # Standalone C++17 evaluator with no RouteOpt / CPLEX dependencies.
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            shutil.copyfile(HERE / "net18.inc", root / "net18.inc")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(dp18 LANGUAGES CXX)\n"
                "add_executable(dp18 probe.cpp)\ntarget_compile_features(dp18 PRIVATE cxx_std_17)\n")
            (root / "probe.cpp").write_text(PROBE, encoding="ascii")
            for cmd in (["cmake", "-S", ".", "-B", "b"],
                        ["cmake", "--build", "b", "--config", "Release", "-j", "1"]):
                p = subprocess.run(cmd, cwd=root, capture_output=True, timeout=120)
                self.assertEqual(p.returncode, 0, (p.stdout + p.stderr).decode(errors="replace")[-1500:])
            exe = next(p for p in (root / "b").rglob("dp18*") if p.name in ("dp18.exe", "dp18") and p.is_file())
            rng = np.random.default_rng(18)
            n, d = 768, 29
            routes = [((-int(rng.integers(1, 8)),) if i % 3 else ()) +
                      tuple(rng.choice(np.arange(1, 52), int(rng.integers(1, 10)), replace=False))
                      for i in range(n)]
            x = rng.normal(size=(n, d)).astype(np.float32)
            g = Group.make("demo", "", x, np.zeros(n), np.zeros(n), 1., routes)
            model = RouteAttention(d)
            model.normalize([g])
            model.scale[[0, 1, 3]] = 0.
            b = pack([g], "cpu")
            ref = model(b).detach().numpy()
            # C++ will see a different value in all suppressed fields.
            x[:, [0, 1, 3]] += 1.e5
            (root / "weights.txt").write_bytes(model.encode())
            lines = [f"{len(q)} " + " ".join(map(str, q)) + " " + " ".join(map(str, row))
                     for q, row in zip(routes, x)]
            out = subprocess.run([str(exe)], input="\n".join(lines), cwd=root, capture_output=True,
                                 text=True, check=True, timeout=30)
            got = np.array(out.stdout.split(), dtype=float)
            np.testing.assert_allclose(got, ref, rtol=1.e-5, atol=3.e-6)
            self.assertEqual(set(got.argsort()[-32:]), set(ref.argsort()[-32:]))
            print("C++ vs Torch", len(ref), "routes, max abs", max(abs(got - ref)), out.stderr.strip())


PROBE = r"""
#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "net18.inc"
int main() {
    const auto& model = Net18::load("weights.txt");
    if (!Net18::score(model, {}, {}).empty()) return 1;
    std::vector<std::vector<float>> x;
    std::vector<std::vector<int>> rows;
    int n;
    while (std::cin >> n) {
        rows.emplace_back(n);
        x.emplace_back(model.dim);
        for (auto& v : rows.back()) if (!(std::cin >> v)) return 2;
        for (auto& v : x.back()) if (!(std::cin >> v)) return 3;
    }
    auto s = Net18::score(model, x, rows);
    for (double v : s) std::cout << std::setprecision(11) << v << '\n';
    auto t = std::chrono::steady_clock::now();
    for (int k = 0; k < 32; ++k)
        if (Net18::score(model, x, rows).size() != s.size()) return 4;
    std::cerr << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count()/32
              << " ms synthetic call (excludes preprocessing)";
}
"""

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--parents", type=Path)
    parser.add_argument("--cpp", action="store_true")
    opts = parser.parse_args()
    PARENTS, CPP = opts.parents, opts.cpp
    unittest.main(argv=["test_net18"], verbosity=2)
