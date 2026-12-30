"""Fixed-state DVRP assessment. No solver is started by freeze, check or --help.

Python 3.10+, psutil for the run command. See full18.md for input and output.
"""
import argparse
import collections
import contextlib
import csv
import hashlib
import io
import json
import math
import os
from pathlib import Path
import random
import re
import statistics
import struct
import subprocess
import sys
import time
import uuid


LIMIT = 45
SEED = 180419
EPS = 1.e-6
FAIL = {"TimeLimit", "ResourceLimit", "IterationLimit", "NodeLimit", "Infeasible",
        "NumericalUnresolved", "Error"}
SOURCE = Path(__file__).resolve()
EVENT = "packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1"
BENCH = "reference/benchmark-reference/dvrp-history-v1"
CONTROL = {"HP_ARM10": "A", "HP_METHOD": "cold"}
PILOT = {
    "xtw_n172":"9bc3a2d84e92ec1b514905d0d0e72e222668865e280d016fc364674462cfdb28",
    "xtw_n120":"416875f230305eeaa553c6945090d6112c8e843bedf47674eaf3da5d61c64856",
    "xtw_n134":"d11e1191c5666b2c8e2c4995a498584f5c698094ee209a8145f2ece11a1a6f28",
    "xtw_n101":"32ea8eeb2192d22d1bb74534148ece2178e0ec0670f9835d23e49525483ec3cb",
}
HG = {
    "hg_c1_2_1":"8daf8afc8f6cadcc40004d22337455814a19b308e480d5e273c78d552ca905a1",
    "hg_c2_2_1":"8637d27945d845bc54f7d43e1150c8937a08e4b298df9c5854e5c3b5c420a942",
    "hg_r1_2_1":"6612aff38a01bf3e2b194fec1ec9eaa4473f34572ed6a69f23f5a1dd2df0787b",
    "hg_r2_2_1":"614559102eaff35b4599910fb2232ef6a2b4cdce7c7687955247b624574e2579",
    "hg_rc1_2_1":"7afc684285bcb349d42d17418a77e1a35fa138fd119d3a5cc8a80cd7803ba3e1",
    "hg_rc2_2_1":"91718fd52e26e04e3ea1e2022e2c022f17ab7155d14e5f08d0a71e4e1cba2bf6",
}


HG800 = {
    "hg_c1_8_1": "f021aac8abd35d80bb61a826fcbb98e9ad0a4abd9e7ce77e7a13df7fe2232f2c",
    "hg_c2_8_1": "e431c943ae2a4342d1a467adb0d23e35b08bb470fca3a93745c68b204d3ed60c",
    "hg_r1_8_1": "becbed7264da9c3647e043baeb66052ef86d77c984699f1d0593161e56dbc461",
    "hg_r2_8_1": "bbe1de56cb5fef2f16cb412c8318defeaad4ad93a7a95bed64fc0d9a18f801f0",
    "hg_rc1_8_1": "d5b44a188308fe9664b4809168845d7138c151dcb05333b89b3beab0c606e3f5",
    "hg_rc2_8_1": "4e74218bc197d4e1f3629b6e2e3e5bafab20ff7df25fedd87bad686cfa306f0a"
}


def require(yes, msg):
    if not yes:
        raise ValueError(msg)


def close(x, y, tolerance=EPS):
    require(abs(float(x)-float(y)) <= tolerance, f"Mismatch: {x} vs {y}")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def sha(path):
    return digest(Path(path).read_bytes())


def read(path):
    return json.loads(Path(path).read_text(encoding="utf-8-sig"))


def rows(path):
    with Path(path).open(newline="", encoding="utf-8-sig") as src:
        return list(csv.DictReader(src))


def encoded(value):
    return (json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + "\n").encode()


def table(records):
    dst = io.StringIO(newline="")
    w = csv.DictWriter(dst, fieldnames=list(records[0]))
    w.writeheader()
    w.writerows(records)
    return dst.getvalue().encode()


def publish(path, data, check=False):
    """Commit a new artifact atomically. A completed one must match exactly."""
    if not path.exists() and not check:
        path.parent.mkdir(parents=True, exist_ok=True)
        part = path.with_name(path.name + "." + uuid.uuid4().hex[:12])
        with part.open("xb") as f:
            f.write(data)
        part.rename(path)
    require(path.is_file() and path.read_bytes() == data, f"Missing or inconsistent: {path}")


def instance(path):
    lines = path.read_text(encoding="utf-8-sig").splitlines()
    cap = float(lines[4].split()[1])
    data = {}
    for line in lines[9:]:
        if not line.strip():
            continue
        key, *fields = line.split()
        node = tuple(map(float, fields))
        require(len(node) == 7 and all(map(math.isfinite, node)) and
                node[-1] >= 0 and node[2] >= 0 and node[3] <= node[4] and node[5] >= 0
                and int(key) not in data, f"Invalid row in {path}: {line}")
        data[int(key)] = node
    require(set(data) == set(range(101)) and data[0][-1] == 0 and
            cap > 0 and math.isfinite(cap), f"Need 100 customers with disclosure times: {path}")
    times = sorted({v[-1] for v in data.values()})
    require(len(times) >= 2, f"No dynamic events: {path}")
    return cap, data, times


def identity(path):
    # Match renamed, renumbered or redisclosed copies, including different header names.
    _, data, times = instance(path)
    def key(n):
        return digest(encoded(sorted(tuple(x or 0.0 for x in v[:n])
                                     for k, v in data.items() if k)))
    return key(6), key(3), len(times)-1


def panel(args):
    root = args.project.resolve()
    parents, official = root / BENCH / "parents.csv", root / EVENT / "manifest.csv"
    protocol = read(root / BENCH / "protocol.json")
    for p, expected in [(parents, protocol["sha256_lf"]["parents.csv"]),
                        (official, protocol["reference_only"]["manifest_sha256_lf"])]:
        require(digest(p.read_bytes().replace(b"\r\n", b"\n")) == expected, f"Changed v1 reference: {p}")
    split = {r["parent"]: r["split"] for r in rows(parents)}
    require(collections.Counter(split.values()) == {"train": 24, "val": 8, "test": 24}, "Parent split")
    events = {(r["base"], int(r["replicate"])): r for r in rows(official)}
    known, layouts = {}, set()
    def official_file(parent, rep):
        row = events[parent, rep]
        f = (official.parent / row["file"]).resolve()
        require(sha(f) == row["file_sha256"], f"Official input changed: {f}")
        return f
    for parent in split:
        sig, layout, _ = identity(official_file(parent, 1))
        known[sig] = parent
        layouts.add(layout)
    require(len(known) == 56, "Prior panel identity mismatch")
    source = args.manifest.resolve() if args.manifest else None
    external = args.mode in ("external", "pilot")
    if external:
        require(args.declare_unseen and source and not args.replicate,
                "External requires --manifest and --declare-unseen. Do not reuse a development panel.")
    if source:
        require(args.mode in ("smoke", "external", "pilot") and not args.replicate,
                "Custom manifest only for external or smoke")
        records = [(r["parent"].strip().casefold(), (source.parent / r["file"]).resolve(),
                    r.get("source", "").strip()) for r in rows(source)]
    else:
        group = {"dev": "val", "reexposed": "test", "smoke": "train"}[args.mode]
        rep = args.replicate or {"dev": 4, "reexposed": 11, "smoke": 1}[args.mode]
        require(1 <= rep <= 20, "Replicate must be between 1 and 20")
        names = sorted(p for p in split if split[p] == group)
        if args.mode == "smoke":
            names = names[:1]
        records = [(p, official_file(p, rep), f"event_v1/{p}/r{rep:02d}") for p in names]
    by_id, by_key, seen, cases = {}, {}, set(), []
    for i, (p, f, origin) in enumerate(records):
        sig, layout, count = identity(f)
        require(p and not p.startswith(("=", "+", "-", "@")) and by_id.setdefault(p, sig) == sig and
                by_key.setdefault(sig, p) == p, "Parent labels and static instances must agree 1:1")
        if external:
            if args.mode=="external":
                require(all(p not in previously and sig not in previously.values()
                            for previously in (PILOT, HG, HG800)), "Pilot parent already used")
            require(origin and p not in split and sig not in known,
                    f"Missing source or known parent {p}, static match {known.get(sig)}")
        else:
            require(known.get(sig) == p and (args.mode != "smoke" or split[p] != "test"),
                    f"Non-external case does not match its parent or split: {p}")
        _, data, _ = instance(f)
        require(sum(x[-1] > 0 for x in data.values()) == count,
                f"Rebuild18 requires exactly one newly disclosed customer per dynamic event: {f}")
        key = digest(encoded(sorted(data.values())))
        require(key not in seen, f"Duplicated disclosure: {f}")
        seen.add(key)
        coords = digest(encoded(sorted(tuple(t or 0.0 for t in v[:2]) for j,v in data.items() if j)))
        cases.append(dict(case=f"d{i:04d}", parent=p, source=origin, file=str(f), sha=sha(f), coordinates=coords,
                          static_id=sig, layout_id=layout, known_layout=layout in layouts, planned=count))
    require(cases and (not external or len(by_id) >= 2), "Need distinct external parents")
    if args.mode=="pilot":
        require(by_id in (PILOT, HG, HG800) and len(cases)==len(by_id),"Unexpected external pilot panel")
    return cases, [parents, official, root / BENCH / "protocol.json"] + ([source] if source else [])


def specification(config):
    cfg = read(config)
    root = config.resolve().parent
    exe = (root / cfg["exe"]).resolve()
    dll = exe.with_name("cplex2210.dll")
    files = {SOURCE, config.resolve(), exe, dll}
    for name in cfg.get("artifacts", []):
        p = (root / name).resolve()
        require(p.is_file(), f"Expected file in artifacts: {p}")
        files.add(p)
    candidate, rule = cfg.get("candidate", "M"), cfg.get("rule", "R")
    arms = cfg["arms"]
    require(len({"A", candidate, rule}) == 3 and {"A", candidate, rule} <= arms.keys(),
            "Need A, candidate and matched rule in arms")
    require(arms["A"] in ({}, {"HP_METHOD": "cold"}, CONTROL), "A must be a cold control")
    arms["A"] = dict(CONTROL)
    for a, opts in arms.items():
        require(re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]{0,15}", a) and
                re.fullmatch(r"[A-Za-z]", opts.get("HP_ARM10", "")) and opts.get("HP_METHOD"),
                f"Invalid arm or missing HP_ARM10 / HP_METHOD: {a}")
        require(opts.get("HP_MODE18") in (None, "cover", "rank", "net") and opts["HP_METHOD"] != "record",
                f"Training or recording mode disallowed for evaluation: {a}")
        for k, v in opts.items():
            require(re.fullmatch(r"HP_[A-Z0-9_]+", k) and not re.search(
                r"CAPTURE|REPLAY|UPPER|TEACH|DUMP|TRACE|LABEL|CSV|PROBE|ORACLE|HINT|ANSWER|TARGET", k),
                f"Forbidden experiment option: {k}")
            if re.fullmatch(r"HP_(MODEL|WEIGHTFILE)\d*", k):
                f = (root / v).resolve()
                files.add(f)
                opts[k] = str(f)
            else:
                opts[k] = str(v)
        if "HP_MODE18" in opts:
            require(opts["HP_METHOD"] == "cut" and opts.get("HP_POLICY11") == "legacy18" and
                    opts["HP_ARM10"] == "B" and ("HP_MODEL18" in opts) == (opts["HP_MODE18"] == "net"),
                    f"Invalid rebuild flags: {a}")
            require(math.isfinite(float(opts.get("HP_NOVEL18", 1.5))), f"Invalid HP_NOVEL18: {a}")
    matched = lambda a: {k: v for k, v in arms[a].items() if k not in
                         {"HP_MODE18", "HP_MODEL18", "HP_NOVEL18"}}
    require(arms[candidate].get("HP_MODE18") == "net" and
            arms[rule].get("HP_MODE18") in ("cover", "rank") and matched(rule) == matched(candidate),
            "Candidate must use net and a matched nonlearning rule with the same history and budget")
    require(len(set(map(str.lower, arms))) == len(arms), "Ambiguous arm names")
    require(len({json.dumps(x, sort_keys=True) for x in arms.values()}) == len(arms),
            "Arms have identical flags")
    return dict(exe=str(exe), candidate=candidate, rule=rule, arms=arms), files


def freeze(args):
    cfg, files = specification(args.config)
    cases, refs = panel(args)
    files.update(refs)
    plan = dict(**cfg, mode=args.mode, declaration=bool(args.declare_unseen), cases=cases,
                seed=SEED, limit=LIMIT, passes=2, version=1,
                files={str(f): sha(f) for f in sorted(files)}, runner=str(SOURCE),
                args=["--profile", "aligned", "--resource-mode", "full", "--stage-seconds", str(LIMIT)])
    random.Random(SEED).shuffle(cases)
    args.out.mkdir(exist_ok=False, parents=True)
    publish(args.out / "lock.json", encoded(plan))
    lock = digest(encoded(plan))
    publish(args.out / "lock.sha256", (lock + "\n").encode())
    print(f"Frozen {len(cases)} trajectories, {len(set(c['parent'] for c in cases))} parents, "
          f"{sum(c['planned'] for c in cases)} planned events, mode={args.mode}")
    print(f"SHA256 {lock}. Save separately. No solver was started.")


def load_lock(out):
    path = out / "lock.json"
    tag = sha(path)
    require(tag == (out / "lock.sha256").read_text().strip(), "Changed lock")
    p = read(path)
    require(p["runner"] == str(SOURCE) and p["limit"] == LIMIT and p["passes"] == 2, "Runner mismatch")
    for f, expected in p["files"].items():
        require(sha(f) == expected, f"Frozen file changed: {f}")
    for case in p["cases"]:
        require(sha(case["file"]) == case["sha"], f"Changed source file {case['file']}")
    return tag, p


# Independently check the physical route of every reported incumbent and the LP/integer bound
# agreement of Optimal results. Exact pricing and the mathematical certificate belong to BPC.
def distance(p, q):
    def f32(x):
        return struct.unpack("f", struct.pack("f", x))[0]
    d = f32(math.sqrt(f32((p[0]-q[0])**2+(p[1]-q[1])**2)))
    return math.floor((d+EPS)*10)/10


def routes(z):
    result = []
    for r in z["signature"].split("|"):
        if r:
            k, seq = r.split(":")
            result.append((int(k), tuple(int(v) for v in seq.split(".") if v)))
    return sorted(result)


def visit(start, seq, customers, depot):
    x, y, t, left = start
    pos, path, cost = (x, y), [], 0.
    for i in (*seq, 0):
        stop = customers[i] if i else (*depot[:2], 0, 0, depot[2], 0)
        length = distance(pos, stop)
        arrival = t + length
        left -= stop[2]
        require(arrival <= stop[4]+EPS and left >= -EPS, f"Route infeasible at customer {i}")
        t = max(arrival, stop[3]) + stop[5]
        path.append((i, arrival, t, left))
        pos = stop
        cost += length
    return cost, path


def inspect(z, state, method, refs):
    i, t, fixed, cust, starts, depot = state
    require(z["method"] == method and z["status"] in FAIL | {"Optimal"} and
            (int(z["stage"]), int(z["n"]), int(z["ext"])) == (i, len(cust), len(starts)-1),
            f"Wrong solve record at stage {i}")
    close(t, z["t"])
    bp, cp = float(z["bp"]), float(z["copy"])
    require(min(bp, cp) >= 0 and math.isfinite(bp+cp), "Invalid solver clock")
    close(z["seconds"], bp+cp, 1.e-7)
    ok = z["status"] == "Optimal"
    chosen = routes(z)
    ub, lb = float(z["ub"]), float(z["lb"])
    if ok or chosen or ub >= 0:
        require(sorted(k for k, _ in chosen if k) == sorted(set(starts)-{0}) and
                sorted(v for _, seq in chosen for v in seq) == sorted(cust) and
                all(k or seq for k, seq in chosen), f"Invalid vehicle or customer cover at {i}")
        cost = sum(visit(starts[k], q, cust, depot)[0] for k, q in chosen)
        close(cost, ub)
        close(cost+fixed, z["total"])
        if ok:
            close(cost, lb, 2.e-4)
            close(cost, refs.setdefault(i, cost))
        elif i in refs:
            require(ub+EPS >= refs[i], "Incumbent better than proved optimum")
    else:
        require(ub == -1, "No valid incumbent")
    return min(bp+cp, LIMIT) if ok else float(LIMIT)


def captures(path):
    with path.open(encoding="ascii") as f:
        for i, line in enumerate(f, 1):
            head = line.split()
            require(len(head) == 14 and int(head[0]) == i and head[-1] == "-1", "Nonmasked or skipped state")
            n, m, p, k, q = map(int, head[6:11])
            count = n+m+1+p+k+q+1
            body = [f.readline() for _ in range(count)]
            require(all(body), "Truncated state")
            stream = iter(s.split() for s in body)
            def group(size):
                return [next(stream) for _ in range(size)]
            customer = {int(j): tuple(map(float, v)) for j, *v in group(n)}
            departs = group(m+1)
            starts = {int(j): tuple(map(float, v)) for j, loc, *v in departs}
            location = {int(j): int(loc) for j, loc, *_ in departs}
            plan = [(int(j), tuple(map(int, seq))) for j, size, *seq in group(p) if int(size) == len(seq)]
            pool = group(k)
            duals = group(q)
            old = set(map(int, next(stream)))
            prior_keys = {0} | {j for j, _ in plan}
            require(len(customer) == n and len(starts) == m+1 and len(plan) == p and len(old) == int(head[11])
                    and all(int(v[3]) == len(v)-4 and set(map(int, v[4:])) <= old and int(v[2]) in prior_keys
                            and all(math.isfinite(float(x)) for x in v[:2]) for v in pool)
                    and len({int(v[0]) for v in duals}) == q and
                    all(int(j) in old and math.isfinite(float(y)) for j, y in duals),
                    "Invalid or undisclosed historical data")
            state = i, float(head[1]), float(head[2]), customer, starts, tuple(map(float, head[3:6]))
            yield state, (line+"".join(body)).encode("ascii"), (old, k, sorted(plan), float(head[12]), location)


def recorded(case, folder):
    """Replay chronological commitments independently of the dynamic state writer."""
    cap, points, times = instance(Path(case["file"]))
    source = points[0]
    depot = source[0], source[1], source[4]
    zs = rows(folder / "stages.csv")
    states = iter(captures(folder / "states.dat"))
    ordered, end = collections.defaultdict(list), []
    with (folder / "log.txt").open(encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith(("ROUTE ", "SUMMARY ")):
                fields = dict(re.findall(r"\b(\w+)=(\S+)", line))
                if line.startswith("SUMMARY "):
                    end.append(fields)
                elif fields["executed"] == "true":
                    ordered[int(fields["stage"])].append((int(fields["start"]), tuple(json.loads(fields["customers"]))))
    require(zs and len(zs) <= len(times) and len(end) == 1 and
            int(end[0]["solve_calls"]) == len(zs), "Incomplete recording")
    complete = zs[-1]["status"] == "Optimal"
    require((end[0]["complete"] == "true") == complete and
            (not complete or len(zs) == len(times)), "Missing cold stop or tail")
    plans, previously, blocks, previous = {}, set(), [], set()
    for i, z in enumerate(zs):
        t = times[i]
        starts, prefix, done, busy, fixed = {0: (*depot[:2], t, cap)}, {}, set(), set(), 0.
        locations = {0: 0}
        for k, path in plans.items():
            for length, (j, arrival, finish, left) in enumerate(path, 1):
                if not j:  # fixed return, unavailable thereafter
                    fixed += max(arrival-t, 0.)
                    break
                same = abs(finish-t) <= 8*sys.float_info.epsilon*max(t, finish, 1.)
                if finish < t or same:
                    done.add(j)
                    if j in previously or not same:
                        continue
                    finish = t
                else:
                    busy.add(j)
                prefix[k] = length
                locations[k] = j
                starts[k] = (*points[j][:2], finish, left)
                fixed += max(arrival-t, 0.)
                break
        require(previously <= done and not done & busy, "Invalid event order")
        previously = done
        cust = {j: v[:6] for j, v in points.items() if j and v[-1] <= t and j not in done | busy}
        state = i, t, fixed, cust, starts, depot
        require(z["chosen"] == "cold" and int(z["d6_on"]) == int(z["touched"]) == 0 and
                int(z["fresh"]) == (len(set(cust)-previous) if i else 0) and
                (i == len(zs)-1 or z["status"] == "Optimal"), "Invalid accepted trajectory")
        inspect(z, state, "record", {})
        if i:
            block = next(states, None)
            require(block is not None, f"Missing stage {i} in record, even a stop must be included")
            snap, payload, history = block
            old, pool, prior, old_time, location = history
            require(old == previous and prior == routes(zs[i-1]) and pool == int(zs[i-1]["newpool"]),
                    "History is not the prior accepted solve")
            close(old_time, times[i-1])
            require(snap[0] == i and snap[3] == cust and location == locations and starts.keys() == snap[4].keys()
                    and snap[5] == depot, "Snapshot disagrees with arrival or commitment")
            close(snap[1], t)
            close(snap[2], fixed)
            for k in starts:
                for x, y in zip(starts[k], snap[4][k], strict=True):
                    close(x, y)
            blocks.append((snap, payload, int(z["fresh"])))
        previous = set(cust)
        if z["status"] == "Optimal":
            require(sorted(ordered[i]) == routes(z), f"Unverified recorded dispatch at {i}")
            for k, seq in ordered[i]:
                _, path = visit(starts[k], seq, cust, depot)
                if k:
                    plans[k] = plans[k][:prefix[k]] + path
                else:
                    plans[len(plans)+1] = path
        else:
            require(not ordered[i], "Dispatch after stop")
    require(next(states, None) is None, "Extra snapshot")
    day = {k: case[k] for k in ("case", "parent", "planned", "known_layout")}
    day.update(initial=zs[0]["status"], t0_s=float(zs[0]["seconds"]), reached=len(blocks),
               end=zs[-1]["status"], complete=int(complete), not_reached=len(times)-len(zs))
    return day, blocks, {i: float(z["ub"]) for i, z in enumerate(zs) if i and z["status"] == "Optimal"}


def schedule(keys, arms):
    """Latin rotations. The second pass reverses the state and within-state order."""
    rng = random.Random(SEED)
    keys = sorted(keys)
    rng.shuffle(keys)
    first, order = [], sorted(arms)
    for i, key in enumerate(keys):
        j = i % len(order)
        if j == 0:
            rng.shuffle(order)
        first.append((key, order[j:]+order[:j]))
    for p, pairs in [(1, first), (2, reversed(first))]:
        for key, sequence in pairs:
            for rank, arm in enumerate(sequence if p == 1 else reversed(sequence), 1):
                yield p, key, rank, arm


class Paused(Exception):
    pass


def resource_check():
    import psutil
    cpu = psutil.cpu_percent(.12)
    free = psutil.virtual_memory().available / 2**30
    names = [p.info["name"] or "" for p in psutil.process_iter(["name"])]
    others = [n for n in names if re.search(r"^(?:dvrp.*|cvrp|vrptw|cplex|gurobi_cl)(?:\.exe)?$", n, re.I)]
    if others or cpu > 80 or free < 1.5:
        raise Paused(f"Busy host, resume later: CPU={cpu:g}% free={free:.2f} GiB others={others}")
    return dict(cpu_pct=cpu, free_gib=free)


@contextlib.contextmanager
def exclusive(out):
    """One active writer, also after a crash. OS releases the byte-range lock on exit."""
    with (out / ".running").open("a+b") as f:
        f.seek(0)
        if sys.platform == "win32":
            import msvcrt
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


class Batch:
    def __init__(self, args):
        self.out = args.out.resolve()
        self.tag, self.p = load_lock(self.out)
        self.check = args.action == "check"
        self.budget = getattr(args, "max_jobs", None)
        self.processes = 0
        self.next_check = 0
        self.host = {}

    def launch(self, target, request, src, flags, day):
        if self.check:
            raise ValueError(f"Missing result: {target}")
        if self.budget is not None and self.processes >= self.budget:
            raise Paused(f"Reached --max-jobs {self.budget}. No partial performance estimate.")
        if time.monotonic() >= self.next_check:
            self.host = resource_check()
            self.next_check = time.monotonic()+4
        # Keep interrupted attempts. Only the receipt marks an attempt complete.
        temp = target / uuid.uuid4().hex[:12]
        temp.mkdir(parents=True)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("HP_", "D6_", "HG_"))}
        env.update(flags, HP_CSV=str(temp / "stages.csv"))
        if day:
            env["HP_CAPTURE"] = str(temp / "states.dat")
        else:
            env["HP_REPLAY"] = str(src)
        cmd = [self.p["exe"], str(src), *self.p["args"]]
        require(sha(src) == request["input"], "Input changed")
        for f in [cmd[0], *[v for v in flags.values() if v in self.p["files"]]]:
            require(sha(f) == self.p["files"][f], f"Program or model changed: {f}")
        flags_win = (subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW) if os.name == "nt" else 0
        started = time.time()
        start = time.perf_counter()
        with (temp / "log.txt").open("wb") as log:
            proc = subprocess.run(cmd, cwd=temp, env=env, stdout=log, stderr=subprocess.STDOUT,
                                  creationflags=flags_win, check=False)
        elapsed = time.perf_counter()-start
        record = dict(request=request, dir=temp.name, outer=elapsed, exit=proc.returncode,
                      started=started, host=self.host, files={p.name: sha(p) for p in temp.iterdir() if p.is_file()})
        # Keep even abnormal exits. A missing or contradictory row blocks scoring, never becomes zero.
        publish(target / "receipt.json", encoded(record))
        self.processes += 1
        if day or self.processes % 25 == 0 or elapsed > 5:
            print(self.processes, target.name, request["task"], round(elapsed, 2), "s", flush=True)

    def job(self, name, src, fingerprint, arm=None):
        target = self.out / name
        receipt = target / "receipt.json"
        day = arm is None
        flags = dict(CONTROL, HP_METHOD="record") if day else self.p["arms"][arm]
        request = dict(lock=self.tag, task=name, input=fingerprint, arm=arm)
        if not receipt.is_file():
            self.launch(target, request, src, flags, day)
        r = read(receipt)
        require(r["request"] == request and re.fullmatch(r"[a-f0-9]{12}", r["dir"]), f"Receipt: {name}")
        d = target / r["dir"]
        require({"log.txt", "stages.csv"} <= r["files"].keys() and
                ("states.dat" if day else "switch.csv") in r["files"] and
                all(Path(f).name == f and sha(d / f) == h for f, h in r["files"].items()), f"Bad output: {d}")
        if day:
            require(r["exit"] == 0 or rows(d / "stages.csv")[-1]["status"] in FAIL, f"Bad cold exit: {d}")
            return d
        z, = rows(d / "stages.csv")
        switch, = rows(d / "switch.csv")
        require(switch["arm"] == flags["HP_ARM10"] and z["method"] == flags["HP_METHOD"] and
                (r["exit"] == 0 or (r["exit"] == 1 and z["status"] in FAIL)), f"Bad replay: {d}")
        if arm == "A":
            require(z["chosen"] == "cold" and int(z["d6_on"]) == int(z["touched"]) == 0, "A not cold")
        z.update(mode18="", actions18=0, network18_s=0., offered18=0)
        require(("rebuild.csv" in r["files"]) == ("HP_MODE18" in flags), f"Wrong build: {d}")
        if "HP_MODE18" in flags:
            info, = rows(d / "rebuild.csv")
            require(info["stage"] == z["stage"] and info["mode"] == flags["HP_MODE18"]
                    and info["source"] == flags.get("HP_DOMAIN18", "all"), f"Wrong selector: {d}")
            z.update(mode18=info["mode"], actions18=int(info["actions"]),
                     network18_s=float(info["network_s"]), offered18=int(info["offered"]))
            require(math.isfinite(z["network18_s"]) and z["network18_s"] >= 0, "Network timer")
        return z, r

    def run(self):
        refs, states, days, observations = {}, {}, [], []
        for case in self.p["cases"]:
            name = case["case"]
            d = self.job(f"record/{name}", Path(case["file"]), case["sha"])
            day, blocks, refs[name] = recorded(case, d)
            if self.p["mode"] == "pilot":
                # Freeze target numbers before timing. Do not replace non-arrivals
                # or discard a selected timeout. Round to nearest, ties go upward.
                sample={(case["planned"]*j+2)//4 for j in (1,2,3)}
                blocks=[e for e in blocks if e[0][0] in sample]
                day["planned_sample"]=",".join(map(str,sorted(sample)))
                day["sampled"]=len(blocks)
            days.append(day)
            for snap, payload, fresh in blocks:
                code = f"{name}_{snap[0]:03d}"
                path = self.out / "states" / f"{code}.dat"
                publish(path, payload, self.check)
                states[code] = (case, snap, path, digest(payload), fresh)
        publish(self.out / "days.csv", table(days), self.check)
        require(states, "All trajectories stopped at the initial solve. No dynamic comparison possible.")
        design = list(schedule(states, self.p["arms"]))
        print(f"{len(states)} positive-time states, {len(design)} paired runs. Selected stops are retained.",flush=True)
        for p, key, rank, arm in design:
            case, state, src, h, fresh = states[key]
            z, receipt = self.job(f"p{p}/{key}/{arm}", src, h, arm)
            require(int(z["fresh"]) == fresh, f"Wrong arrival count {key}")
            score = inspect(z, state, self.p["arms"][arm]["HP_METHOD"], refs[case["case"]])
            observations.append(dict(block=key, parent=case["parent"], rep=p, rank=rank, arm=arm,
                                     score45=score, input_sha=h, outer_s=receipt["outer"],
                                     **receipt["host"], **z))
        require(load_lock(self.out)[0] == self.tag, "Lock changed during measurement")
        summary, parents = summarize(self.p, observations, days)
        groups, extra = geometry_report(self.p,observations,summary)
        summary.update(extra)
        if not summary["no_numerical_or_error"]:
            # A numerical failure charged at 45 s can create a spurious speedup.
            summary["invalid_reason"]="Solver error, infeasibility or numerical issue. Inspect days.csv and paired.csv."
            for k in ("saving_pct","candidate_vs_rule_pct","incremental_share",
                      "median_parent_pct","parents_at_least_20","leave_one_out_min_pct"):
                summary[k]=None
            for r in parents:
                r["saving_pct"]=r["leave_out_saving_pct"]=None
        summary["lock"] = self.tag
        publish(self.out / "paired.csv", table(observations), self.check)
        publish(self.out / "parents.csv", table(parents), self.check)
        publish(self.out / "coordinates.csv",table(groups),self.check)
        publish(self.out / "summary.json", encoded(summary), self.check)
        print(json.dumps(summary, indent=2, ensure_ascii=False))


def saving(a, b):
    return 100*(1-b/a) if a > 0 else None


def geometry_report(plan, observations, result):
    # Distinct time windows on the same customer locations are not new geometries.
    mapping={q["parent"]:q.get("coordinates",q["parent"]) for q in plan["cases"]}
    groups=collections.defaultdict(set)
    seconds=collections.Counter()
    by_pass=collections.Counter()
    for z in observations:
        h=mapping[z["parent"]]
        groups[h].add(z["parent"])
        seconds[h,z["arm"]]+=z["score45"]/2
        by_pass[z["rep"],z["arm"]]+=z["score45"]
    totals=result["score45_s"]
    candidate=plan["candidate"]
    good=result["no_numerical_or_error"]
    table_rows=[]
    for h in sorted(groups):
        for arm in plan["arms"]:
            a,v=seconds[h,"A"],seconds[h,arm]
            table_rows.append(dict(coordinates=h,parents="|".join(sorted(groups[h])),arm=arm,
                                   cold_s=a,method_s=v,saving_pct=saving(a,v) if good else None,
                                   leave_out_saving_pct=saving(totals["A"]-a,totals[arm]-v)
                                   if good and len(groups)>1 else None))
    lo=[r["leave_out_saving_pct"] for r in table_rows
        if r["arm"]==candidate and r["leave_out_saving_pct"] is not None]
    extras=dict(coordinates_planned=len(set(mapping.values())),coordinates_reached=len(groups),
                coordinate_leave_out_min_pct=min(lo,default=None),
                selected_stage_counts=[len({z["block"] for z in observations if z["rep"]==i}) for i in (1,2)],
                per_pass_saving_pct=[saving(by_pass[i,"A"],by_pass[i,candidate]) for i in (1,2)] if good else None,
                candidate_vs_G_pct=saving(totals["G"],totals[candidate]) if good and "G" in totals else None)
    return table_rows,extras


def summarize(plan, records, days):
    arms, candidate, rule = plan["arms"], plan["candidate"], plan["rule"]
    pairs = {}
    seen = set()
    for z in records:
        key = (z["block"], z["arm"], z["rep"])
        require(key not in pairs, f"Duplicated trial: {key}")
        pairs[key] = z
        seen.add(z["block"])
    require(len(seen) == sum(d.get("sampled",d["reached"]) for d in days) and len(pairs) == 2*len(arms)*len(seen),
            "Incomplete paired panel")
    totals, statuses, proofs = {}, {}, {}
    parent_rows, losses = [], {}
    detail = collections.defaultdict(lambda: collections.defaultdict(float))
    actual = collections.defaultdict(float)
    for b in sorted(seen):
        base = pairs[b, "A", 1]
        best = [float(pairs[b, a, p]["ub"]) for a in arms for p in (1, 2)
                if pairs[b, a, p]["status"] == "Optimal"]
        for a in arms:
            for p in (1, 2):
                z = pairs[b, a, p]
                require(z["parent"] == base["parent"] and z["input_sha"] == base["input_sha"], "Unpaired input")
                if best:
                    if z["status"] == "Optimal":
                        close(z["ub"], best[0])
                    else:
                        require(z["status"] != "Infeasible" and
                                (float(z["ub"]) < 0 or float(z["ub"])+EPS >= best[0]), "Conflicting result")
                detail[z["parent"]][a] += z["score45"]/2
                actual[a] += float(z["seconds"])/2
    for a in arms:
        totals[a] = math.fsum(t[a] for t in detail.values())
        statuses[a] = dict(collections.Counter(z["status"] for z in records if z["arm"] == a))
        proofs[a] = [sum(pairs[b, a, p]["status"] == "Optimal" for b in seen) for p in (1, 2)]
        losses[a] = sum(pairs[b, "A", p]["status"] == "Optimal" and pairs[b, a, p]["status"] != "Optimal"
                        for b in seen for p in (1, 2))
    for parent, secs in sorted(detail.items()):
        for a in arms:
            parent_rows.append(dict(parent=parent, arm=a, cold_s=secs["A"], method_s=secs[a],
                                    saving_pct=saving(secs["A"], secs[a]),
                                    leave_out_saving_pct=saving(totals["A"]-secs["A"], totals[a]-secs[a])
                                    if len(detail) > 1 else None))
    a, m, r = totals["A"], totals[candidate], totals[rule]
    require(a > 0, "Zero baseline clocks")
    observed = [v for v in parent_rows if v["arm"] == candidate]
    own = [v["saving_pct"] for v in observed if v["saving_pct"] is not None]
    drop = [v["leave_out_saving_pct"] for v in observed if v["leave_out_saving_pct"] is not None]
    fraction = (r-m)/(a-m) if a > m else None
    proof_ok = all(x >= y for x, y in zip(proofs[candidate], proofs["A"]))
    issues = {"NumericalUnresolved", "Error", "Infeasible"}
    no_error = not (any(statuses[x].keys() & issues for x in arms) or any(d["end"] in issues for d in days))
    calls = sum(z["network18_s"] > 0 and z["actions18"] > 0 for z in records if z["arm"] == candidate)
    meets = (plan["mode"] == "external" and len(detail) >= 2 and proof_ok and no_error and calls > 0
             and m <= 0.8*a + 1.e-12 and fraction is not None and fraction >= 0.5-1.e-12)
    return dict(mode=plan["mode"], independent_panel_declared=plan["mode"] in ("external", "pilot"),
                parents_planned=len({d["parent"] for d in days}), parents_reached=len(detail),
                days=len(days), initial_stops=sum(d["initial"] != "Optimal" for d in days),
                completed_cold_days=sum(d["complete"] for d in days), dynamic_states=len(seen),
                unreachable=sum(d["not_reached"] for d in days), positive_trial_count=len(records),
                score45_s=totals, uncapped_s=dict(actual), status_both_passes=statuses,
                certified_by_pass=proofs, lost_proofs_vs_A=losses,
                saving_pct={k: saving(a, v) for k, v in totals.items()},
                candidate=candidate, matched_rule=rule, candidate_vs_rule_pct=saving(r, m),
                candidate_network_active_trials=calls, candidate_trials=2*len(seen),
                incremental_share=fraction, median_parent_pct=statistics.median(own) if own else None,
                parents_at_least_20=sum(v >= 20-1e-9 for v in own),
                leave_one_out_min_pct=min(drop) if drop else None,
                candidate_certified_count_not_lower=proof_ok, no_numerical_or_error=no_error,
                meets_external_project_screen=meets), parent_rows


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    cli = parser.add_subparsers(dest="action", required=True)
    freeze_cli = cli.add_parser("freeze", help="validate and lock files, never solve")
    freeze_cli.add_argument("--out", required=True, type=Path)
    freeze_cli.add_argument("--project", type=Path, default=Path.cwd())
    freeze_cli.add_argument("--config", type=Path, required=True)
    freeze_cli.add_argument("--manifest", type=Path, help="external or smoke CSV: parent,file,source")
    freeze_cli.add_argument("--mode", choices=["external", "pilot", "reexposed", "dev", "smoke"], default="external")
    freeze_cli.add_argument("--replicate", type=int, help="official event_v1 disclosure version")
    freeze_cli.add_argument("--declare-unseen", action="store_true", help="confirm no prior use of external parents")
    cli.add_parser("validate",help="verify an existing lock without starting a solver").add_argument("--out", required=True,type=Path)
    run = cli.add_parser("run", help="resume all missing tasks in the frozen batch")
    run.add_argument("--out", required=True, type=Path)
    run.add_argument("--max-jobs", type=int, help="limit new processes, including cold days")
    cli.add_parser("check", help="recompute checks and verify all complete outputs, read only").add_argument(
        "--out", required=True, type=Path)
    args = parser.parse_args(argv)
    if args.action == "freeze":
        freeze(args)
    elif args.action == "validate":
        h,p=load_lock(args.out.resolve())
        print(f"Validated {h}, {len(p['cases'])} trajectories, {p['mode']}. No solver started.")
    elif args.action == "check":
        Batch(args).run()
    else:
        require(args.max_jobs is None or args.max_jobs > 0, "--max-jobs must be positive")
        try:
            with exclusive(args.out):
                Batch(args).run()
        except Paused as e:
            print(e)
            print("Resume with the same run command.")
            return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())

