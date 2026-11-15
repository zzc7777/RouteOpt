"""Integer-arithmetic route certificate; no solver or production validator used.

For integral Solomon coordinates, floor(10 * Euclidean distance) is
isqrt(100 * squared_distance). Time is propagated in integer tenths.
"""
import argparse
import json
import math
from pathlib import Path
import re


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--instance', required=True)
    p.add_argument('--witness-log', required=True)
    p.add_argument('--claimed-log', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    rows = {}; capacity = None
    for line in Path(a.instance).read_text().splitlines():
        v = line.split()
        if len(v) == 7 and v[0].isdigit(): rows[int(v[0])] = tuple(map(int, v[1:]))
        elif len(v) == 2 and v[0].isdigit() and not rows: capacity = int(v[1])
    assert rows and capacity
    def read_log(path): return re.sub(r'\x1b\[[0-9;]*m', '', Path(path).read_text(errors='replace'))
    log = read_log(a.witness_log); claimed = read_log(a.claimed_log)
    body = re.search(r'(?s)<Solution>\s*(.*?)<UB=', log)[1]
    routes = [[int(i) for i in s.split('-')] for s in re.findall(r'^\s*(\d+(?:-\d+)*)\s*$', body, re.M)]
    used = set(); records = []; total = 0
    for route in routes:
        t = 0; load = 0; previous = 0; cost = 0; min_slack = 10 * rows[0][4]
        for i in route + [0]:
            assert i in rows
            prev, now = rows[previous], rows[i]
            d = math.isqrt(100 * ((prev[0]-now[0])**2 + (prev[1]-now[1])**2))
            cost += d; t += d
            if i:
                assert i not in used; used.add(i)
                t = max(t, 10 * now[3]); min_slack = min(min_slack, 10 * now[4] - t)
                assert t <= 10 * now[4]
                load += now[2]; assert load <= capacity
                t += 10 * now[5]
            else: assert t <= 10 * now[4]
            previous = i
        total += cost
        records.append(dict(customers=route, load=load, costTenths=cost, returnTimeTenths=t,
                            minCustomerSlackTenths=min_slack, returnSlackTenths=10*rows[0][4]-t))
    assert used == set(rows)-{0}
    fleet_min = math.ceil(sum(r[2] for i, r in rows.items() if i)/capacity)
    assert len(routes) >= fleet_min
    claimed_lb = float(re.search(r'<LB=\s*([^>]+)>', claimed)[1])
    assert total/10 < claimed_lb - 1e-5
    result = dict(valid=True, customerCount=len(used), routes=records, costTenths=total,
                  cost=total/10, claimedLowerBound=claimed_lb, originalVehicleLowerBound=fleet_min,
                  contradiction='A feasible integer solution is below the reported global lower bound.')
    target = Path(a.output).resolve(); assert target.is_relative_to(Path.cwd().resolve()/'build')
    target.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'routes'}))


if __name__ == '__main__':
    main()
