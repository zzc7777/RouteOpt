"""Read-only audit. Python 3.10+, no optimizer, packages or solver calls."""
import argparse
import csv
import hashlib
import json
import math
import zipfile
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def require(condition, why):
    if not condition:
        raise ValueError(why)


def rows(name):
    with (ROOT / name).open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def sha_file(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1048576):
            h.update(chunk)
    return h.hexdigest()


def panel(plan):
    cfg = plan["next_run"]
    arms = "".join(cfg["arms"])
    require(arms == "APGLHT" and cfg["seconds_limit"] == 45 and cfg["repetitions"] == 2, "design")
    parents = {r["parent"]: r for r in rows("parents.csv")}
    require(len(parents) == len(rows("parents.csv")) == 56, "duplicate parent")
    require(Counter(r["split"] for r in parents.values()) == dict(train=24, val=8, test=24), "split")
    fit = [r["split"] for r in parents.values() if r["used_by_DM"] == "1"]
    require(fit == ["train"] * 23, "old model split")
    blocks = rows("dev-r04.csv")
    expected = set()
    for p, r in parents.items():
        if r["split"] == "val":
            require(r["recording"] == p + "_r04", p)
            expected.update(f"{p}_r04_{i}" for i in range(1, int(r["reached"]) + 1))
    require(sum(int(r["planned"]) for r in parents.values() if r["split"] == "val") == 700, "planned")
    require(len(expected) == len(blocks) == cfg["states"] == 522, "r04 coverage")
    require({r["block"] for r in blocks} == expected, "r04 pairing")
    require(len({r["parent"] for r in blocks}) == 6, "active parents")
    require({int(r["forward_step"]) for r in blocks} == set(range(1, 523)), "run order")
    positions = Counter()
    for r in blocks:
        require(r["block"] == r["parent"] + "_r04_" + r["stage"], r["block"])
        require(sorted(r["forward_order"]) == sorted(arms), r["block"])
        positions.update(enumerate(r["forward_order"]))
    require(len(positions) == 36 and set(positions.values()) == {87}, "unbalanced arm order")
    print("OK: 56 parents, 522 development blocks, 6 arms, 2 proposed passes (no solver run).")


def timing():
    groups = defaultdict(dict)
    def key(r):
        return tuple(r[k] for k in ("batch", "scope", "baseline", "method", "metric"))
    for r in rows("by_parent.csv"):
        values = groups[key(r)]
        require(r["parent"] not in values, "duplicate parent pair")
        values[r["parent"]] = (float(r["base_s"]), float(r["method_s"]))
    summary = rows("comparisons.csv")
    require(len(summary) == len(groups) == len({key(r) for r in summary}) == 106, "comparisons")
    require(sum(map(len, groups.values())) == 1219, "parent rows")
    for r in summary:
        label = str(key(r))
        points = groups[key(r)]
        require(len(points) == int(r["n_parents"]), label)
        a, b = map(math.fsum, zip(*points.values()))
        geo = math.exp(math.fsum(math.log(y / x) for x, y in points.values()) / len(points))
        for field, value in (("base_s", a), ("method_s", b), ("saved_s", a - b),
                             ("saved_pct", 100 * (1 - b / a)), ("geo_pct", 100 * (1 - geo))):
            require(abs(float(r[field]) - value) < 0.0001, label + " " + field)
        if r["batch"] == "test17" and r["method"] == "T" and r["metric"] == "cap45":
            print(f"17 T vs {r['baseline']}: {100*(1-b/a):+.2f}%, "
                  f"optimal {r['ok_method']}/{r['pairs']} vs {r['ok_base']}/{r['pairs']}")
    print("OK: 106 totals and geometric ratios checked against 1,219 paired parent rows.")

    for tag, count in (("D1", 240), ("D2", 167), ("D3", 240)):
        totals = defaultdict(float)
        cases = defaultdict(dict)
        for r in rows("early.csv"):
            if r["batch"] != tag:
                continue
            arm = r["arm"]
            require(r["case"] not in cases[arm], "duplicate early case")
            cases[arm][r["case"]] = int(r["stages"])
            totals[arm] += float(r["score_s"])
        require(sum(cases["cold"].values()) == count, tag)
        require(all(v == cases["cold"] for v in cases.values()), "unpaired " + tag)
        m = totals["cut.hL3-DM1"]
        print(f"{tag} vs cold: {100*(1-m/totals['cold']):+.2f}%, "
              f"vs its own rule: {100*(1-m/totals['cut.hL3']):+.2f}%")


def check_archives(project):
    project = project.resolve()
    files = rows("artifacts.csv")
    for r in files:
        p = (project / r["path"]).resolve()
        require(p.is_relative_to(project / "output") and p.is_file(), r["path"])
        require(p.stat().st_size == int(r["bytes"]) and sha_file(p) == r["sha256"], r["path"])
    with zipfile.ZipFile(project / "output/history-memory-17/study.zip") as z:
        for r in rows("dev-r04.csv"):
            data = z.read("inputs/" + r["block"] + "/input.dat")
            require(hashlib.sha256(data).hexdigest() == r["input_sha256"], r["block"])
            require(float(data.splitlines()[0].split()[-1]) == -1, "unmasked answer")
    print(f"OK: {len(files)} original artifacts and 522 archived inputs.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archives", type=Path, help="optional repository root containing original output/")
    args = parser.parse_args()
    plan = json.loads((ROOT / "protocol.json").read_text(encoding="utf-8"))
    for name, expected in plan["sha256_lf"].items():
        require(Path(name).name == name, name)
        data = (ROOT / name).read_bytes().replace(b"\r\n", b"\n")
        require(hashlib.sha256(data).hexdigest() == expected, "changed file: " + name)
    panel(plan)
    timing()
    if args.archives:
        check_archives(args.archives)


if __name__ == "__main__":
    main()
