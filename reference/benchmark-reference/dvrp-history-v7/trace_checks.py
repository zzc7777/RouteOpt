"""Cross-check one traced revision-24 repair against its pricing or seeding records."""
import math
from build24 import f
from test_repair import projected, unpack


def check_accounting(path, folder, flags):
    """Complement check_plans, which checks physical feasibility and reduced costs."""
    stage, = f.rows(folder / 'stages.csv')
    stats, = f.rows(folder / 'repair.csv')
    edits = f.rows(folder / 'edits.csv')
    sent = f.rows(folder / 'submitted.csv')
    with path.open(encoding='ascii') as source:
        event = source.readline().split()[0]
    f.require(all(r['stage'] == event for r in [stage, stats, *edits, *sent]), 'wrong trace stage')
    f.require(len(edits) == int(stats['plans']) == min(int(stats['first']), int(flags['HP_WIDTH24'])),
              'incomplete repair trace')
    f.require(sum(int(r['moved']) != 0 for r in edits) == int(stats['moved']), 'wrong transfer count')
    f.close(min((float(r['cost']) for r in edits), default=-1.), stats['best'])

    initial = flags.get('HP_INIT24') == '1'
    changed = flags.get('HP_CHANGE24') == '1'
    f.require(not (initial and changed), 'partial initialization')
    candidates = {(s, seq) for r in edits for s, seq in unpack(r['plan']) if initial or seq}
    if changed:
        candidates.difference_update(projected(path)[0])
    f.require(len(candidates) == int(stats['unique']) == int(stage['genH']), 'candidate count')
    accepted = int(stats['accepted'])
    f.require(accepted == int(stage['addH']), 'master admission count')
    if initial:
        # Before the first LP the initial cover can include empty external returns.
        f.require(not sent and accepted == len(candidates), 'incorrect initial union')
        if accepted:
            f.require(accepted == int(stage['init_cols']), 'missing initial columns')
        return

    f.require(len(sent) == accepted, 'incomplete pricing trace')
    vehicle = {0: 0.}
    customer = {}
    for r in sent:
        start = int(r['start'])
        seq = tuple(map(int, r['seq'].split('.')))
        key = start, seq
        f.require(key in candidates, 'duplicate or unexpected priced route')
        candidates.remove(key)
        # One batch must use one set of prices. Origin has no vehicle row.
        value = float(r['vehicle'])
        f.require(math.isfinite(value), 'invalid vehicle dual')
        f.close(vehicle.setdefault(start, value), value, 1.e-9)
        prices = list(map(float, r['customers'].split('|')))
        f.require(len(prices) == len(seq), 'customer dual count')
        for node, value in zip(seq, prices):
            f.require(math.isfinite(value), 'invalid customer dual')
            f.close(customer.setdefault(node, value), value, 1.e-9)
