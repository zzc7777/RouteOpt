"""Generate or verify Solomon dynamic instances: Chen & Xu (2006), event adaptation."""

import argparse
import csv
from hashlib import sha256
from io import StringIO
from math import isqrt
from pathlib import Path
from random import Random

APP = Path(__file__).resolve().parents[1]
SOURCE = APP.parents[2] / "reference" / "instance" / "solomon-100" / "In"
VERSION = "chen_xu_2006_event_v1"
OUTPUT = APP / "instance" / VERSION
SEED = 42
REPLICATES = 20
CASES = tuple(
    f"{group}{i:02d}"
    for group, count in (("c1", 9), ("c2", 8), ("r1", 12), ("r2", 11), ("rc1", 8), ("rc2", 8))
    for i in range(1, count + 1)
)
HEADER = "CUST NO. XCOORD. YCOORD. DEMAND READY TIME DUE DATE SERVICE TIME"


def bounds(rows, capacity):
    """Validate feasibility from t=0. Return the disclosure bound in integer tenths."""
    depot, x0, y0, demand, ready, horizon, service = rows[0]
    if depot or demand or ready or service or horizon <= 0 or capacity <= 0:
        raise ValueError("expected a [0,H] depot with zero demand and service, H,Q > 0")
    limits = [0]
    for expected, (i, x, y, q, a, b, s) in enumerate(rows[1:], 1):
        if i != expected or not 0 <= q <= capacity or not 0 <= a <= b or s < 0:
            raise ValueError(f"invalid customer at row {expected}: id={i}")
        # Solomon integer coordinates; truncate to 0.1 exactly as in the stage model.
        travel = isqrt(100 * ((x - x0) ** 2 + (y - y0) ** 2))
        latest = min(10 * b, 10 * (horizon - s) - travel)
        if max(10 * a, travel) > latest:
            raise ValueError(f"customer {i} infeasible on a dedicated trip at time 0")
        limits.append(min(10 * a, latest - travel))
    return limits


def read_base(case):
    # Hash the LF canonical form, independent of Git's checkout line endings.
    raw = (SOURCE / f"{case}.txt").read_text(encoding="ascii")
    lines = [" ".join(line.split()) for line in raw.splitlines() if line.strip()]
    if (len(lines) != 107 or lines[:3] != [case.upper(), "VEHICLE", "NUMBER CAPACITY"]
            or lines[4:6] != ["CUSTOMER", HEADER]):
        raise ValueError("expected a Solomon 100-customer static file")
    vehicles, capacity = map(int, lines[3].split())
    rows = [tuple(map(int, line.split())) for line in lines[6:]]
    if vehicles <= 0 or any(len(row) != 7 for row in rows):
        raise ValueError("expected positive vehicle metadata and seven static fields")
    return lines, bounds(rows, capacity), sha256(raw.encode("ascii")).hexdigest()


def render(lines, limits, name, stream_seed):
    rng = Random(stream_seed)
    times = ["0" if u == 0 else f"{u / 20 * (1 + rng.random()):.6f}" for u in limits]
    body = [name, "", *lines[1:4], "", "CUSTOMER", HEADER + " DISCLOSURE_TIME", ""]
    body.extend(f"{row} {time}" for row, time in zip(lines[6:], times, strict=True))
    return ("\n".join(body) + "\n").encode("ascii"), len(set(times))


def generate(cases, replicates, seed):
    files = {}
    manifest = StringIO()
    writer = csv.writer(manifest, lineterminator="\n")
    writer.writerow(("version", "base", "replicate", "file", "master_seed", "stream_sha256",
                     "initial", "dynamic", "events_including_zero", "base_sha256_lf", "file_sha256"))
    for case in cases:
        try:
            lines, limits, source_hash = read_base(case)
        except ValueError as error:
            raise ValueError(f"{case}: {error}") from error
        initial = limits[1:].count(0)
        for rep in range(1, replicates + 1):
            key = f"{VERSION}:{seed}:{case}:{rep}"
            stream = sha256(key.encode("ascii")).hexdigest()
            name = f"{case}_r{rep:02d}"
            data, events = render(lines, limits, name, int(stream, 16))
            filename = name + ".txt"
            files[filename] = data
            writer.writerow((VERSION, case, rep, filename, seed, stream, initial, 100 - initial,
                             events, source_hash, sha256(data).hexdigest()))
    files["manifest.csv"] = manifest.getvalue().encode("ascii")
    return files


def write_or_check(output, files, check):
    if check or output.exists():
        actual = {path.name for path in output.iterdir()}
        mismatch = actual.symmetric_difference(files)
        if mismatch:
            raise ValueError(f"file set differs: {sorted(mismatch)[:3]}; use a new directory")
        for name, data in files.items():
            if (output / name).read_bytes() != data:
                raise ValueError(f"{name} differs; nothing overwritten, use a new directory")
        return "Verified"
    output.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        with (output / name).open("xb") as handle:
            handle.write(data)
    return "Generated"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--cases", nargs="+", type=str.lower, default=CASES)
    parser.add_argument("--seed", type=int, default=SEED)
    parser.add_argument("--replicates", type=int, default=REPLICATES)
    parser.add_argument("--check", action="store_true", help="recompute and compare without writing")
    args = parser.parse_args()
    selected = set(args.cases)
    if len(selected) != len(args.cases) or not selected.issubset(CASES):
        parser.error("choose distinct Solomon case IDs, e.g. --cases rc103 c101")
    if not 1 <= args.replicates <= 99:
        parser.error("--replicates must be in [1,99]")
    cases = tuple(case for case in CASES if case in selected)
    output = args.output.resolve()
    if output == OUTPUT.resolve() and (cases, args.replicates, args.seed) != (CASES, REPLICATES, SEED):
        parser.error("nonstandard batches require a different --output directory")
    try:
        files = generate(cases, args.replicates, args.seed)
        action = write_or_check(output, files, args.check)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(f"{action} {len(files) - 1} instances and manifest.csv in {output}")


if __name__ == "__main__":
    main()
