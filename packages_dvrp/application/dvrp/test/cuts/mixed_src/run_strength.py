"""Isolated full-master cut-strength experiment; NOT production BP/pricing.

Enumerate all elementary routes, retain the cheapest ordering per (start, subset),
then compare no cut / customer 3SRC / mixed 2-customer+1-vehicle SRC / both.
No branches, ng routes, limited memory or heuristic route pool are used.
"""
from __future__ import annotations

import argparse
from functools import lru_cache
import hashlib
from itertools import combinations
import json
import math
import os
from pathlib import Path
import platform
import random
import subprocess
import time
import warnings

os.environ.setdefault("OMP_NUM_THREADS", "1")
import numpy as np
import scipy
from scipy.optimize import Bounds, LinearConstraint, linprog, milp
from scipy.sparse import csc_matrix, vstack

ROOT = Path(__file__).resolve().parents[6]
PROFILES = ("none", "customer3", "mixed21", "both")
TOL = 1e-6


def dump(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False), encoding="utf-8")


def protected_hashes():
    # Tracked source/input files only; do not scan ignored SDK/build/Java artifacts.
    names = subprocess.check_output(["git", "-c", f"safe.directory={ROOT.as_posix()}",
                                     "ls-files", "-z", "packages", "packages_dvrp",
                                     "reference/dvrp", "reference/instance"], cwd=ROOT).decode("utf-8").split("\0")
    return {name: hashlib.sha256((ROOT / name).read_bytes()).hexdigest()
            for name in names if name and (ROOT / name).is_file()}


def distance10(a, b):
    # Match the original float sqrt followed by VRPTW truncation; return integer tenths.
    return math.floor(10 * (float(np.sqrt(np.float32((a[0]-b[0])**2+(a[1]-b[1])**2))) + 1e-6))


def enumerate_routes(stage, keep_raw=False):
    cs, starts, depot = stage["customers"], stage["starts"], stage["depot"]
    n = len(cs)
    edges = [[distance10(a[1:3], b[1:3]) for b in cs] for a in cs]
    back = [distance10(c[1:3], depot) for c in cs]
    best, raw, count, work = {}, [], 0, 0
    begin = time.perf_counter()

    def save(k, mask, seq, cost):
        nonlocal count
        count += 1
        r = {"start": k, "mask": mask, "seq": list(seq), "cost10": cost}
        key = (k, mask)
        if key not in best or (cost, seq) < (best[key]["cost10"], tuple(best[key]["seq"])):
            best[key] = r
        if keep_raw:
            raw.append(r)

    for start in starts:
        key, x, y, st, cap = start
        from_start = [distance10((x, y), c[1:3]) for c in cs]
        if key and st + distance10((x, y), depot)/10 <= depot[2] + TOL:
            save(key, 0, (), distance10((x, y), depot))

        def dfs(last, mask, seq, t, load, cost):
            nonlocal work
            work += 1
            if work > 2_000_000 or (work % 2048 == 0 and time.perf_counter()-begin > 20):
                raise TimeoutError("complete enumeration budget; partial pool is NOT used")
            for j, c in enumerate(cs):
                if mask & (1 << j) or load+c[3] > cap+TOL:
                    continue
                arc = from_start[j] if last < 0 else edges[last][j]
                service_start = max(t+arc/10, c[4])
                if service_start > c[5]+TOL:
                    continue
                finish = service_start+c[6]
                new_seq, new_mask, new_cost = seq+(c[0],), mask | (1 << j), cost+arc
                if finish+back[j]/10 <= depot[2]+TOL:
                    save(key, new_mask, new_seq, new_cost+back[j])
                # Do NOT prune because direct return fails: truncated distance need not be metric.
                dfs(j, new_mask, new_seq, finish, load+c[3], new_cost)
        dfs(-1, 0, (), st, 0, 0)
    return list(best.values()), raw, count, work, time.perf_counter()-begin


def matrices(stage, routes):
    n = len(stage["customers"])
    keys = [s[0] for s in stage["starts"][1:]]
    A = np.zeros((n+len(keys), len(routes)))
    for j, r in enumerate(routes):
        for i in range(n):
            A[i, j] = bool(r["mask"] & (1 << i))
        if r["start"]:
            A[n+keys.index(r["start"]), j] = 1
    customer, mixed, descriptions = [], [], {"customer3": [], "mixed21": []}
    for triple in combinations(range(n), 3):
        mask = sum(1 << i for i in triple)
        row = [(r["mask"] & mask).bit_count()//2 for r in routes]
        if any(row):
            customer.append(row)
            descriptions["customer3"].append({"ids": [stage["customers"][i][0] for i in triple]})
    for pair in combinations(range(n), 2):
        mask = sum(1 << i for i in pair)
        for k in keys:
            row = [((r["mask"] & mask).bit_count() + (r["start"] == k))//2 for r in routes]
            if any(row):
                mixed.append(row)
                descriptions["mixed21"].append({"ids": [stage["customers"][i][0] for i in pair], "start": k})
    def sparse(rows):
        return csc_matrix(np.asarray(rows, dtype=float).reshape(len(rows), len(routes)))
    return csc_matrix(A), sparse(customer), sparse(mixed), descriptions


def independent_dp(stage, routes):
    # Combinatorial exact partition DP; no LP/MIP solver and no cut coefficients.
    n = len(stage["customers"])
    origin = {r["mask"]: (r["cost10"], i) for i, r in enumerate(routes) if r["start"] == 0}
    start_time = time.perf_counter()
    visited_states = 0

    @lru_cache(None)
    def cover(mask):
        nonlocal visited_states
        if mask == 0:
            return 0, ()
        visited_states += 1
        if visited_states % 256 == 0 and time.perf_counter()-start_time > 30:
            raise TimeoutError("independent partition DP budget; no incomplete optimum used")
        low = mask & -mask
        ans = (math.inf, ())
        rest, subset = mask ^ low, mask ^ low
        while True:
            part = subset | low
            if part in origin:
                cost, i = origin[part]
                value, selected = cover(mask ^ part)
                if value+cost < ans[0]:
                    ans = value+cost, selected+(i,)
            if subset == 0:
                break
            subset = (subset - 1) & rest
        return ans

    states = {0: (0, ())}
    for start in stage["starts"][1:]:
        after = {}
        available = [(i, r) for i, r in enumerate(routes) if r["start"] == start[0]]
        for mask, (value, chosen) in states.items():
            if time.perf_counter()-start_time > 30:
                raise TimeoutError("independent external assignment DP budget")
            for i, r in available:
                if not (mask & r["mask"]):
                    new_mask, candidate = mask | r["mask"], value+r["cost10"]
                    if new_mask not in after or candidate < after[new_mask][0]:
                        after[new_mask] = candidate, chosen+(i,)
        states = after
    ans = (math.inf, ())
    for mask, (value, chosen) in states.items():
        extra, selected = cover(((1 << n)-1) ^ mask)
        if value+extra < ans[0]:
            ans = value+extra, chosen+selected
    return ans


def audit_solution(stage, routes, indices):
    # Reconstruct times/cost/coverage directly, not by testing the LP matrix.
    cs = {c[0]: c for c in stage["customers"]}
    starts = {s[0]: s for s in stage["starts"]}
    visited, ext, cost = [], [], 0
    for i in indices:
        r = routes[i]
        k, x, y, t, cap = starts[r["start"]]
        if k:
            ext.append(k)
        else:
            assert r["seq"], "empty origin route"
        assert len(set(r["seq"])) == len(r["seq"])
        load, local_cost = 0, 0
        for ident in r["seq"]:
            c = cs[ident]
            d = distance10((x, y), c[1:3])
            t = max(t+d/10, c[4])
            assert t <= c[5]+TOL
            t += c[6]
            load += c[3]
            assert load <= cap+TOL
            x, y = c[1:3]
            local_cost += d
            visited.append(ident)
        back = distance10((x, y), stage["depot"])
        assert t+back/10 <= stage["depot"][2]+TOL
        assert local_cost+back == r["cost10"]
        cost += local_cost+back
    assert sorted(visited) == sorted(cs)
    assert sorted(ext) == sorted(k for k in starts if k)
    return cost


def solve_master(cost, A, B, integer=False):
    begin = time.perf_counter()
    if len(cost) == 0:
        return {"status": "optimal" if A.shape[0] == 0 else "infeasible", "value": 0 if A.shape[0] == 0 else None,
                "x": [], "seconds": 0}
    with warnings.catch_warnings():
        warnings.filterwarnings("ignore", message=".*[Uu]nrecognized options.*")
        if integer:
            M = vstack([A, B], format="csc")
            lower = np.r_[np.ones(A.shape[0]), np.full(B.shape[0], -np.inf)]
            result = milp(cost, integrality=np.ones(len(cost)), bounds=Bounds(0, 1),
                          constraints=LinearConstraint(M, lower, np.ones(M.shape[0])),
                          options={"time_limit": 15, "mip_rel_gap": 0., "threads": 1})
        else:
            result = linprog(cost, A_ub=B if B.shape[0] else None,
                             b_ub=np.ones(B.shape[0]) if B.shape[0] else None,
                             A_eq=A if A.shape[0] else None,
                             b_eq=np.ones(A.shape[0]) if A.shape[0] else None,
                             bounds=(0, 1), method="highs-ds", options={"time_limit": 15, "threads": 1})
    if result.status not in (0, 2):
        raise TimeoutError(f"full {'MIP' if integer else 'LP'} incomplete: {result.message}")
    return {"status": "optimal" if result.status == 0 else "infeasible",
            "value": float(result.fun)/10 if result.status == 0 else None,
            "x": result.x.tolist() if result.status == 0 else [], "seconds": time.perf_counter()-begin}


def experiment(stage, name, group, output, raw_check=False, all_mips=True):
    # Save exact input BEFORE running, including any failure.
    dump(output / "inputs" / f"{name}.json", stage)
    routes, raw, raw_count, work, elapsed = enumerate_routes(stage, raw_check)
    if len(routes) > 20_000:
        raise TimeoutError(f"isolated full-master column budget 20000: {len(routes)} columns; no partial LP used")
    A, C, M, desc = matrices(stage, routes)
    cost = np.array([r["cost10"] for r in routes], dtype=float)
    exact, dp_indices = independent_dp(stage, routes)
    record = {"name": name, "group": group, "n": len(stage["customers"]), "k": len(stage["starts"])-1,
              "rawRoutes": raw_count, "columns": len(routes), "enumerationWork": work,
              "enumerationSeconds": elapsed, "customerCuts": C.shape[0], "mixedCuts": M.shape[0],
              "integerOptimum": exact/10 if math.isfinite(exact) else None,
              "profiles": {}, "fixedCost": stage.get("fixed", 0)}
    rows = {"none": csc_matrix((0, len(routes))), "customer3": C, "mixed21": M, "both": vstack([C, M], format="csc")}
    for profile, B in rows.items():
        lp = solve_master(cost, A, B)
        mip_run = all_mips or profile == "none"
        if mip_run:
            ip = solve_master(cost, A, B, True)
        else:
            # Exact independent partition oracle + direct cut audit, not a solver timing.
            ip = {"status": "optimal" if math.isfinite(exact) else "infeasible",
                  "value": exact/10 if math.isfinite(exact) else None,
                  "x": [int(i in dp_indices) for i in range(len(routes))] if math.isfinite(exact) else [], "seconds": 0}
        assert (ip["status"] == "optimal") == math.isfinite(exact)
        if math.isfinite(exact):
            assert lp["status"] == "optimal" and lp["value"] <= exact/10+TOL
            assert abs(ip["value"]-exact/10) < TOL
            assert all(abs(v-round(v)) < TOL for v in ip["x"])
            indices = [i for i, v in enumerate(ip["x"]) if v > .5]
            assert audit_solution(stage, routes, indices) == exact
            chosen = np.array([int(i in indices) for i in range(len(routes))])
            assert np.all(np.abs(A@chosen-1) < TOL) and np.all(B@chosen <= 1+TOL)
            assert np.all(np.abs(A@np.array(lp["x"])-1) < TOL)
            assert np.all(B@np.array(lp["x"]) <= 1+TOL)
        record["profiles"][profile] = {"lp": lp["value"], "status": lp["status"], "lpSeconds": lp["seconds"],
                                       "ip": ip["value"], "mipSeconds": ip["seconds"], "mipRun": mip_run,
                                       "positive": [{"lambda": v, **routes[i]} for i, v in enumerate(lp["x"]) if v > 1e-8]}
        if profile == "none" and lp["status"] == "optimal":
            x = np.array(lp["x"])
            for label, mat in (("customer3", C), ("mixed21", M)):
                violation = mat@x-1
                record[label+"Violated"] = int(np.count_nonzero(violation > TOL))
                record[label+"MaxViolation"] = max(0, float(max(violation, default=0)))
        if raw_check:
            ra, rc, rm, _ = matrices(stage, raw)
            rb = {"none": csc_matrix((0, len(raw))), "customer3": rc, "mixed21": rm, "both": vstack([rc, rm], format="csc")}[profile]
            raw_lp = solve_master(np.array([r["cost10"] for r in raw], dtype=float), ra, rb)
            assert raw_lp["status"] == lp["status"]
            if lp["status"] == "optimal":
                assert abs(raw_lp["value"]-lp["value"]) < TOL
    if math.isfinite(exact):
        assert audit_solution(stage, routes, dp_indices) == exact
        vals = {p: record["profiles"][p]["lp"] for p in PROFILES}
        assert vals["both"]+TOL >= max(vals["customer3"], vals["mixed21"])
        assert min(vals["customer3"], vals["mixed21"])+TOL >= vals["none"]
        if record["k"] == 0:
            assert abs(vals["mixed21"]-vals["none"]) < TOL
        if name == "hand-mixed":
            assert abs(vals["none"]-22) < TOL and abs(vals["both"]-30) < TOL and exact == 300
        if name == "hand-customer":
            assert vals["customer3"] > vals["mixed21"]+TOL
    record["uncompressedLpChecked"] = raw_check
    record["audit"] = True
    with (output / "results.jsonl").open("a", encoding="utf-8") as f:
        f.write(json.dumps(record, ensure_ascii=False, allow_nan=False)+"\n")
    return record, [routes[i] for i in dp_indices] if math.isfinite(exact) else None


def hand_cases():
    base = {"tau": 10, "fixed": 0, "depot": [0, 0, 100], "starts": [[0, 0, 0, 10, 2], [1, 10, 0, 10, 1]],
            "customers": [[1, 9, 0, 1, 10, 100, 0], [2, 11, 0, 1, 10, 100, 0]]}
    yield "hand-mixed", base
    yield "hand-customer", {**base, "starts": [[0, 0, 0, 10, 2], [1, 0, 0, 10, 0]],
                           "customers": [[1, 10, 0, 1, 10, 100, 0], [2, 10, 1, 1, 10, 100, 0], [3, 11, 0, 1, 10, 100, 0]]}
    yield "hand-empty", {**base, "customers": []}
    yield "hand-no-vehicles", {**base, "customers": [], "starts": [base["starts"][0]]}
    yield "hand-infeasible", {**base, "customers": [[1, 90, 0, 1, 10, 11, 0]]}


def random_stage(rng, index):
    n = rng.randint(3, 8)
    k = 0 if index % 5 == 0 else rng.randint(1, 3)
    q = rng.randint(4, 12)
    broad = index % 2 == 0
    return {"tau": 10, "fixed": 0, "depot": [0, 0, 300],
            "starts": [[0, 0, 0, 10, q]] + [[j+1, rng.randint(-15, 15), rng.randint(-15, 15),
                                              rng.randint(10, 45), rng.randint(0, q)] for j in range(k)],
            "customers": [[2*j+1, rng.randint(-20, 20), rng.randint(-20, 20), rng.randint(1, min(4, q)),
                           10 if broad else rng.randint(10, 40), 280 if broad else rng.randint(45, 140),
                           rng.choice([0, 2, 5])] for j in range(n)]}


def algebra_check():
    # All abstract elementary route patterns on 6 customers, origin + 3 external vehicles.
    # Both tested cut families are clique inequalities: any two coeff=1 columns
    # share a customer or external-vehicle equality, so cannot coexist integrally.
    patterns = [(k, m) for k in range(4) for m in range(64) if k or m]
    checks = 0
    selections = [(sum(1 << j for j in c), 0) for c in combinations(range(6), 3)]
    selections += [(sum(1 << j for j in c), k) for c in combinations(range(6), 2) for k in range(1, 4)]
    for mask, vehicle in selections:
        support = []
        for k, m in patterns:
            coefficient = ((mask & m).bit_count() + int(vehicle != 0 and vehicle == k))//2
            boolean_form = ((mask & m).bit_count() >= (1 if vehicle and vehicle == k else 2))
            assert coefficient == boolean_form
            if coefficient:
                support.append((k, m))
        for (a, m), (b, n) in combinations(support, 2):
            assert m & n or (a != 0 and a == b)
            checks += 1
    return checks


def real_dynamic(exe, source, prefix, selection, output, records, timelines, all_mips=True):
    name = source.stem + f"-{selection}-n{prefix}"
    stderr = (output / f"{name}.stderr.log").open("w", encoding="utf-8")
    p = subprocess.Popen([str(exe), str(source), str(prefix), selection], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=stderr, text=True, encoding="utf-8")
    timeline = {"name": name, "source": str(source.relative_to(ROOT)), "size": prefix, "selection": selection, "stages": []}
    try:
        while True:
            line = p.stdout.readline()
            if not line:
                raise RuntimeError(f"bridge ended early: {name}, return {p.poll()}")
            stage = json.loads(line)
            if stage.get("done"):
                timeline.update(stage)
                break
            case = name + f"-s{stage['stageId']}"
            try:
                record, chosen = experiment(stage, case, "real-dynamic", output, all_mips=all_mips)
            except TimeoutError as exc:
                # Never reinterpret an incomplete route universe/master solve as a bound.
                p.stdin.write("-1\n")
                p.stdin.flush()
                timeline.update({"stopped": "experiment-budget", "incompleteStage": case, "reason": str(exc)})
                break
            records.append(record)
            timeline["stages"].append(case)
            if chosen is None:
                p.stdin.write("-1\n")
                p.stdin.flush()
                timeline["stopped"] = "proved-infeasible"
                break
            p.stdin.write(str(len(chosen))+"\n")
            for r in chosen:
                p.stdin.write(f"{r['start']} {len(r['seq'])} " + " ".join(map(str, r["seq"]))+"\n")
            p.stdin.flush()
        assert p.wait(timeout=10) == 0
    finally:
        if p.poll() is None:
            p.kill()  # Only this experiment's own bridge subprocess.
            p.wait()
        stderr.close()
    timelines.append(timeline)
    dump(output / "timelines.json", timelines)
    print(f"dynamic {name}: {len(timeline['stages'])} stages, {timeline.get('actualDistance', timeline.get('stopped'))}", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--bridge", type=Path)
    ap.add_argument("--random", type=int, default=200)
    ap.add_argument("--seed", type=int, default=20261125)
    ap.add_argument("--prefix", type=int, default=8)
    ap.add_argument("--selection", choices=("prefix", "spread"), default="prefix")
    ap.add_argument("--mip-profiles", choices=("all", "baseline"), default="all",
                    help="dynamic snapshots: baseline still audits all cut sets with exact partition DP")
    args = ap.parse_args()
    if args.output.exists():
        raise SystemExit("Use a NEW output directory")
    args.output.mkdir(parents=True)
    (args.output / "inputs").mkdir()
    before = protected_hashes()
    dump(args.output / "protected-before.json", before)
    metadata = {"seed": args.seed, "randomCount": args.random, "size": args.prefix, "selection": args.selection,
                "dynamicMipProfiles": args.mip_profiles,
                "python": platform.python_version(), "numpy": np.__version__, "scipy": scipy.__version__,
                "solver": "SciPy HiGHS; threads=1; LP dual simplex; MIP gap=0; limit=15s per solve",
                "experimentLimits": {"enumerationExpansions": 2000000, "enumerationSeconds": 20,
                                     "fullMasterColumns": 20000, "partitionDpSeconds": 30},
                "scope": "full elementary route universe; full-memory 3-row half-weight cuts; no BP/ng/lm/RCC",
                "sources": {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in Path(__file__).parent.iterdir() if p.is_file()},
                "head": subprocess.check_output(["git", "-c", f"safe.directory={ROOT.as_posix()}", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()}
    dump(args.output / "metadata.json", metadata)
    records, timelines = [], []
    begin = time.perf_counter()
    try:
        checks = algebra_check()
        print(f"algebra pair checks: {checks}", flush=True)
        for name, stage in hand_cases():
            rec, _ = experiment(stage, name, "hand", args.output, True)
            records.append(rec)
            print(name, {p: rec["profiles"][p]["lp"] for p in PROFILES}, "IP", rec["integerOptimum"], flush=True)
        rng = random.Random(args.seed)
        for i in range(args.random):
            stage = random_stage(rng, i)
            rec, _ = experiment(stage, f"random-{i:04}", "random", args.output, i < 20 and len(stage["customers"]) <= 5)
            records.append(rec)
            if (i+1) % 20 == 0:
                print(f"random {i+1}/{args.random}; elapsed {time.perf_counter()-begin:.1f}s", flush=True)
        if args.bridge:
            for family in ("c101", "c201", "r101", "r201", "rc101", "rc201"):
                for profile in ("D_25_E_25", "D_75_E_75"):
                    source = ROOT / "packages_dvrp/application/dvrp/instance/legacy_java" / f"{family}_{profile}.txt"
                    real_dynamic(args.bridge.resolve(), source, args.prefix, args.selection, args.output, records, timelines,
                                 args.mip_profiles == "all")
        summary = {"algebraChecks": checks, "stages": len(records), "wallSeconds": time.perf_counter()-begin,
                   "allCompletedStagesAudited": True,
                   "incompleteTrajectories": sum(t.get("stopped") == "experiment-budget" for t in timelines), "groups": {}}
        for group in ("hand", "random", "real-dynamic"):
            rr = [r for r in records if r["group"] == group]
            valid = [r for r in rr if r["integerOptimum"] is not None]
            info = {"stages": len(rr), "integerFeasible": len(valid), "withExternalAndTwoCustomers": sum(r["k"] > 0 and r["n"] >= 2 for r in valid),
                    "fractionalGapStages": sum(r["integerOptimum"] > r["profiles"]["none"]["lp"]+TOL for r in valid)}
            for profile in PROFILES[1:]:
                info[profile+"Improved"] = sum(r["profiles"][profile]["lp"] > r["profiles"]["none"]["lp"]+TOL for r in valid)
            info["mixedAddedBeyondCustomer"] = sum(r["profiles"]["both"]["lp"] > r["profiles"]["customer3"]["lp"]+TOL for r in valid)
            summary["groups"][group] = info
        dump(args.output / "summary.json", summary)
        print(json.dumps(summary, ensure_ascii=False, indent=2), flush=True)
    except Exception as exc:
        dump(args.output / "failure.json", {"type": type(exc).__name__, "error": str(exc), "completed": len(records)})
        raise
    finally:
        after = protected_hashes()
        differences = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))
        dump(args.output / "protection.json", {"before": len(before), "after": len(after), "changed": differences})
        assert not differences, f"protected files changed: {differences}"


if __name__ == "__main__":
    main()
