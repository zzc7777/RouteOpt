"""Audit two Rank-1 replay outputs on the same snapshot, independent of solver code."""
import argparse
from collections import Counter, defaultdict
from decimal import Decimal
import json
import math
from pathlib import Path


def snapshot(path):
    with path.open(encoding="utf-8") as f:
        n, count = map(int, next(f).split())
        for _ in range(n + 1):
            if len(next(f).split()) != n + 1:
                raise ValueError("Malformed cost matrix")
        x, routes = [], []
        for _ in range(count):
            _, weight, length, *seq = next(f).split()
            route = list(map(int, seq))
            if len(route) != int(length) or any(i < 1 or i > n for i in route):
                raise ValueError("Malformed route")
            x.append(float(weight))
            routes.append(route)
        header = next(f).split()
        if header[0] != "RANK1_V1" or not all(map(math.isfinite, x)):
            raise ValueError("Invalid RANK1_V1 snapshot")
        return n, x, routes, float(header[12])


def totals(values):
    return {"count": len(values), "max_violation": max(values, default=None),
            "sum_violation": math.fsum(values)}


def audit(path, n, x, routes, tolerance, ordered=None):
    # A weighted base can in principle occur more than once with different memories.
    rows = defaultdict(list)
    errors = Counter()
    examples = {}
    violations, families, by_size = [], defaultdict(list), defaultdict(list)
    with path.open(encoding="utf-8") as f:
        for line, text in enumerate(f, 1):
            def flag(kind, column=None):
                errors[kind] += 1
                examples.setdefault(kind, {"line": line, "column": column})

            fields = text.split()
            if not fields:
                continue
            den, rhs, reported, size = int(fields[0]), int(fields[1]), float(fields[2]), int(fields[3])
            end = 4 + size * 2
            if den < 1 or size < 1 or len(fields) != end + 1 + 2 * int(fields[end]):
                raise ValueError(f"{path}:{line}: invalid row dimensions")
            base = {int(fields[k]): int(fields[k+1]) for k in range(4, end, 2)}
            if len(base) != size or any(not 1 <= i <= n or not 0 < w < den for i, w in base.items()):
                raise ValueError(f"{path}:{line}: invalid weighted base")
            if sum(base.values()) // den != rhs:
                flag("wrong_rhs")
            key = den, tuple(sorted(base.items()))
            sparse = {}
            for k in range(end + 1, len(fields), 2):
                j, value = int(fields[k]), Decimal(fields[k+1])
                if not 0 <= j < len(x) or j in sparse or not value.is_finite():
                    raise ValueError(f"{path}:{line}: invalid coefficient for column {j}")
                if value < 0:
                    flag("negative", j)
                if value != value.to_integral_value():
                    flag("noninteger", j)
                # Absent entries are zero, hence always satisfy 0 <= lm <= full.
                if value > sum(base.get(i, 0) for i in routes[j]) // den:
                    flag("above_full_memory", j)
                sparse[j] = float(value)
            violation = math.fsum(x[j] * v for j, v in sparse.items()) - rhs
            if not math.isclose(violation, reported, abs_tol=1e-10, rel_tol=1e-12):
                flag("wrong_violation")
            if violation <= tolerance:
                flag("not_violated")
            rows[key].append(tuple(sorted((j, v) for j, v in sparse.items() if v)))
            if ordered is not None:
                ordered.append((key, rhs, rows[key][-1]))
            violations.append(violation)
            by_size[size].append(violation)
            plan = f"{size}:" + ",".join(map(str, sorted(base.values()))) + f"/{den}"
            families[plan].append(violation)
    stats = dict(totals(violations), keys=len(rows), errors=dict(errors), examples=examples,
                 by_size={k: totals(v) for k, v in sorted(by_size.items())},
                 by_plan={k: totals(v) for k, v in sorted(families.items())})
    return rows, stats


def compare(original, dvrp, x):
    common = original.keys() & dvrp.keys()
    all_equal = support_equal = 0
    for key in common:
        def support(rows):
            return Counter(tuple((j, v) for j, v in row if x[j] != 0) for row in rows)

        all_equal += Counter(original[key]) == Counter(dvrp[key])
        support_equal += support(original[key]) == support(dvrp[key])
    return {"shared_keys": len(common), "original_only": len(original) - len(common),
            "dvrp_only": len(dvrp) - len(common), "equal_all_columns": all_equal,
            "equal_nonzero_columns": support_equal,
            "different_only_on_zero_columns": support_equal - all_equal,
            "different_on_nonzero_columns": len(common) - support_equal}


def compare_order(original, dvrp):
    """Preserve duplicates and interleaving, comparing mathematical rows, not text."""
    n = max(len(original), len(dvrp))
    count, first = 0, None
    for i in range(n):
        if i >= len(original) or i >= len(dvrp) or original[i] != dvrp[i]:
            count += 1
            if first is None:
                first = i + 1
    return {"positions": n, "different_positions": count, "first_different_position": first,
            "identical_order_nonempty": bool(n and not count)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("snapshot", "original", "dvrp"):
        p.add_argument(name, type=Path)
    p.add_argument("--require-identical", action="store_true",
                   help="Require nonempty, identical weighted rows and all column coefficients")
    p.add_argument("--require-same-order", action="store_true",
                   help="Also require the same nonempty submission sequence, including duplicate rows")
    args = p.parse_args()
    n, x, routes, tolerance = snapshot(args.snapshot)
    old, new = [], []
    original, ro = audit(args.original, n, x, routes, tolerance, old)
    dvrp, dv = audit(args.dvrp, n, x, routes, tolerance, new)
    comparison = compare(original, dvrp, x)
    comparison.update(compare_order(old, new))
    identical = (len(original) > 0 and len(original) == len(dvrp) == comparison["equal_all_columns"])
    print(json.dumps({"columns": len(x), "nonzero_columns": sum(v != 0 for v in x),
                      "violation_tolerance": tolerance, "original": ro, "dvrp": dv,
                      "identical_nonempty": identical, "comparison": comparison}, indent=2, allow_nan=False))
    # Different selected bases and different valid memory choices are not audit failures.
    return int(bool(ro["errors"] or dv["errors"] or (args.require_identical and not identical)
                    or (args.require_same_order and not comparison["identical_order_nonempty"])))


if __name__ == "__main__":
    raise SystemExit(main())
