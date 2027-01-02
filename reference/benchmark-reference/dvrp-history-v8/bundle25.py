"""Read-only group coverage of previous-stage columns. No solver, no test split.

On new18 and nds-valid the target is ONE recorded proved integer solution.
For each multi-customer route, remove the sole newly disclosed customer x.
Can the ENTIRE set of residual sequences be witnessed simultaneously?

* The donors are the immediately previous recorded root pool and plan. Remove
  absent/committed customers, keep the first occurrence of each surviving ID
  in order, and retain the original zero-based row and physical start.
  --simple-donors excludes a source if its RAW route has any repeated ID,
  even if that ID has been executed or committed by the current event.
* 'whole' matches this projection exactly. 'suffix' may trim any prefix.
  'join' additionally allows a prefix followed by a suffix. Each fragment
  preserves internal order. 22 requires >=2 old customers on EACH side,
  21 >=1 on each and >=2 on either, 11 >=1 on each. These are cumulative.
  The default permits the same donor twice. 'distinct' requires different
  projected sequences, even if the pool has duplicate rows. Across routes
  a donor may always be reused. No static arcs or unseen requests are added.
* The target fixes the CURRENT vehicle, insertion slot and complete sequence.
  These may differ from the donors. full18.recorded independently replays
  commitments, checks history against the preceding accepted stage, and
  validates coverage, current resources, returns, objective and proof status.
  The fragment alone need not be feasible. Empty and singleton routes are
  treated as base columns. A group without any multi-stop route is vacuous.
* This is an optimistic offline reachability check. We do not require a
  particular anchor shortlist, pricing sign, tie break or search budget.
  A miss may have a different optimal witness. Seconds are shares of cold
  time spent on covered states among proved positive-time states, NOT savings.
  Stops and unreached events are reported outside this denominator.

The optional 'training' report instead checks the ACTUAL archived grow2
candidates on inner training-validation states. It requires exact keys
(start, ordered sequence) of all positive root LP columns or all integer
routes, respectively. A positive support is not necessarily an LP basis.
"""
import argparse
import math
import os
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / 'build/hp25'
sys.path.insert(0, str(HERE.parent / 'dvrp-history-v2/src'))
import full18 as f

check = f.require
AUDITS = ('new18', 'nds-valid')
RULES = ('whole', 'suffix', 'join22', 'join21', 'join11',
         'distinct22', 'distinct21', 'distinct11')


def project(payload, current, simple):
    lines = payload.decode('ascii').splitlines()
    n, m, p, k, q, count = map(int, lines[0].split()[6:12])
    offset = 2 + n + m
    seen = set(map(int, lines[-1].split()))
    check(len(lines) == offset + p + k + q + 1 and len(seen) == count and
          len(current) == n and len(current - seen) == 1, 'corrupt history')
    fresh, = current - seen
    donors = {}
    for i, line in enumerate(lines[offset:offset+p+k]):
        tag, j, skip = ('plan', i, 0) if i < p else ('pool', i-p, 2)
        vehicle, size, *seq = map(int, line.split()[skip:])
        check(len(seq) == size and set(seq) <= seen, 'bad previous column')
        if simple and len(set(seq)) < size:
            continue
        order = tuple(dict.fromkeys(t for t in seq if t in current))
        if order:
            donors.setdefault(order, (tag, j, vehicle, tuple(seq)))
    return fresh, donors


def evidence(targets, donors):
    """One witness per rule and target. Keys identify complete projected donors."""
    missing = [t for _, t in targets if t not in donors]
    # Matching only the required fragments avoids building a quadratic list
    # of all pairs of up to 2,000 projected routes.
    left = {t[:i]: [] for t in missing for i in range(1, len(t))}
    right = {t[i:]: [] for t in missing for i in range(len(t))}
    if missing:
        n = max(map(len, missing))
        for s in donors:
            for i in range(1, min(n, len(s))+1):
                # Two different representatives suffice for a distinct pair.
                a, b = left.get(s[:i]), right.get(s[-i:])
                if a is not None and len(a) < 2:
                    a.append(s)
                if b is not None and len(b) < 2:
                    b.append(s)
    for route, t in targets:
        if t in donors:
            proofs = dict.fromkeys(RULES, ('whole', (t,)))
        elif right[t]:
            proofs = dict.fromkeys(RULES[1:], ('suffix', (right[t][0],)))
        else:
            proofs = {}
            for i in range(1, len(t)):
                shorter, longer = sorted((i, len(t)-i))
                for a in left[t[:i]]:
                    for b in right[t[i:]]:
                        proof = (f'prefix {i} + suffix {len(t)-i}', (a, b))
                        for threshold, ok in (('22', shorter >= 2), ('21', longer >= 2), ('11', True)):
                            if ok:
                                proofs.setdefault('join'+threshold, proof)
                                if a != b:
                                    proofs.setdefault('distinct'+threshold, proof)
        yield route, t, proofs


def selfcheck():
    def keys(t, *donors):
        item, = evidence([(None, t)], donors)
        return set(item[2])
    check(keys((1, 2), (1, 2)) == set(RULES), 'whole')
    check(keys((1, 2), (3, 1, 2)) == set(RULES[1:]), 'trim')
    check(keys((1, 2), (1, 3, 2)) == {'join11'}, 'same donor')
    check(keys((1, 2, 3), (1, 2, 4), (5, 3)) ==
          {'join11', 'join21', 'distinct11', 'distinct21'}, 'one singleton')
    check(keys((1, 2, 3, 4), (1, 2, 5), (6, 3, 4)) == set(RULES[2:]), 'two pairs')
    check(not keys((1, 2, 3, 4), (2, 1, 5), (6, 3, 4)), 'preserve order')


def recordings(label):
    """Only two explicit validation manifests and finalized receipts are allowed."""
    check(label in AUDITS, 'validation only')
    nds = label == 'nds-valid'
    home = OUT / ('nds/valid/cold_recheck' if nds else 'cohorts/new18')
    lock = home / ('lock.json' if nds else 'capture.json')
    spec = f.read(lock)
    tag = f.sha(lock)
    if nds:
        cases = spec['cases']
        source = home.parent / 'inputs.json'
        check((home/'lock.sha256').read_text('ascii').strip() == tag and
              spec['inputs'] == f.sha(source) and cases == f.read(source)['cases'] and
              [a['index'] for a in cases] == list(range(62, 1000, 125)) and
              all(a['split'] == 'valid' for a in cases), 'wrong validation panel')
    else:
        check(spec['rep'] == 18 and set(spec['cases']) ==
              {'c107', 'c207', 'r107', 'r207', 'r109', 'r209', 'rc107', 'rc207'},
              'not new18')
        cases = list(spec['cases'].values())
    check(spec['record' if nds else 'environment'] == {'HP_METHOD': 'record', 'HP_ARM10': 'A'},
          'not an unassisted recording')
    days = []
    for i, c in enumerate(cases):
        name = c['case']
        if nds:
            check(name == f'd{i:02d}' and c['parent'] == f"nds100_valid_{c['index']:05d}", 'validation ID')
            path = home.parent / 'inputs' / (c['parent'] + '_r01.txt')
        else:
            check(name == c['parent'] and name in spec['cases'] and c['replicate'] == 18, 'Solomon ID')
            path = ROOT / 'packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1' / (name+'_r18.txt')
        check(path.resolve() == path and f.sha(path) == c['sha'], 'wrong public input')
        base = home / ('record' if nds else 'source') / name
        rc = f.read(base/'receipt.json')
        key = ('record/' if nds else '') + name
        check(rc['hash'] == tag and rc['key'] == [key, c['sha']] and
              re.fullmatch('[0-9a-f]{8}', rc['folder']), 'receipt mismatch')
        folder = base / rc['folder']
        check(folder.resolve() == folder and set(rc['raw']) == {'log.txt', 'stages.csv', 'states.dat'}
              and all(f.sha(folder/p) == sig for p, sig in rc['raw'].items()), 'altered raw record')
        day, blocks, _ = f.recorded(dict(c, file=str(path)), folder)
        stages = f.rows(folder/'stages.csv')
        check(all(int(r['addH']) == 0 for r in stages) and day['end'] in ('Optimal', 'TimeLimit'),
              'unexpected method or error')
        days.append(day)
        for state, body, fresh in blocks:
            j = state[0]
            snapshot = (home / 'states' / f'{name}_{j:03d}.dat' if nds else
                        OUT / 'inputs' / f's_new18_{name}_{j}.dat')
            check(fresh == 1 and snapshot.read_bytes() == body, 'unverified event')
            if stages[j]['status'] == 'Optimal':
                yield name, state, body, stages[j]
    check((home/'days.csv').read_bytes() == f.table(days), 'incomplete or changed panel')
    print(label, 'capture SHA256', tag, 'scheduled', sum(d['planned'] for d in days),
          'reached', sum(d['reached'] for d in days), 'initial stops', sum(d['initial'] != 'Optimal' for d in days),
          'positive stops', sum(d['initial'] == 'Optimal' and d['end'] != 'Optimal' for d in days),
          'unreached', sum(d['not_reached'] for d in days))


def report(label, rows, names):
    total = math.fsum(r['sec'] for r in rows)
    check(total > 0, 'empty denominator')
    def field(name):
        good = [r for r in rows if r[name]]
        return f"{len(good)}/{100*math.fsum(r['sec'] for r in good)/total:.2f}%"
    print(label, len(rows), f'{total:.4f}', *(field(key) for key in names))


def validation(label, detail, explain, simple):
    print(label, 'donors:', 'raw simple routes only' if simple else 'all, deduplicated after projection')
    rows = []
    for parent, state, body, z in recordings(label):
        fresh, donors = project(body, set(state[3]), simple)
        targets = [((k, q), tuple(j for j in q if j != fresh)) for k, q in f.routes(z) if len(q) >= 2]
        witnesses = list(evidence(targets, donors))
        key = f'{parent}/{state[0]}'
        if explain == key:
            print(key, 'new', fresh, 'source IDs below use zero-based indices within plan or pool')
            for route, old, proofs in witnesses:
                print('target', route, 'old sequence', old, 'available', list(proofs))
                for rule in ('whole', 'suffix', 'distinct22', 'join22', 'distinct21', 'join21',
                             'distinct11', 'join11'):
                    if rule in proofs:
                        how, seqs = proofs[rule]
                        print(' ', how, [(donors[s], 'projected', s) for s in seqs])
                        break
        hits = {r: all(r in proof for _, _, proof in witnesses) for r in RULES}
        rows.append(dict(key=key, parent=parent, sec=float(z['seconds']), branch=int(z['nodes']) > 1,
                         nontrivial=bool(witnesses), **hits))
    print('group proved seconds', *RULES, '(counts / share of original seconds)')
    report(label, rows, RULES)
    report('nontrivial', [r for r in rows if r['nontrivial']], RULES)
    report('branched', [r for r in rows if r['branch']], RULES)
    report('slowest20', sorted(rows, key=lambda r: (-r['sec'], r['key']))[:20], RULES)
    if detail:
        for name in sorted({r['parent'] for r in rows}):
            report(name, [r for r in rows if r['parent'] == name], RULES)
    return any(r['key'] == explain for r in rows)

def training(detail):
    """Frozen grow2 inner validation, exact first-price sign, no in-run teaching."""
    for name in ('OPENBLAS_NUM_THREADS', 'OMP_NUM_THREADS', 'MKL_NUM_THREADS'):
        os.environ[name] = '1'
    sys.path.insert(0, str(HERE))
    import rankcheck25 as rank
    import numpy as np
    fit, predict = rank.load('grow2')
    check(fit['twin'] and not fit['release'] and fit['valid_n'] == 183 and
          fit['model'] == 'cee397f2df0a60e337bd036e9c193457bed914634d26b90b12201030e1990c85',
          'not the archived grow2 policy')
    stats = []
    for key, sig, fresh, hashes, edits, x in rank.states(fit):
        block = rank.prior.LAB / 'teach' / key
        rec = f.read(block/'record.json')
        path = rank.prior.LAB / 'inputs' / (key+'.dat')
        check(rec['split'] == 'train' and rec['block'] == key and rec['parent'] in rank.INNER
              and rec['parent'] == key.split('_')[0] and f.sha(path) == sig, 'wrong inner state')
        where = block / rec['folder']
        check(all(f.sha(where/p) == hashes[p] for p in ('stages.csv', 'target17.txt', 'prices.csv')),
              'changed teacher record')
        _, event, starts, cust, depot = rank.prior.projected(path)
        z, = f.rows(where/'stages.csv')
        h = path.read_text('ascii').splitlines()[0].split()
        check(event == fresh and z['status'] == 'Optimal', 'not a completed teacher')
        f.inspect(z, (int(h[0]), float(h[1]), float(h[2]), cust, starts, depot), 'cold', {})
        first, *lines = (where/'target17.txt').read_text('ascii').splitlines()
        roots = [((int(k), tuple(map(int, q))), float(w))
                 for w, k, *q in (line.split() for line in lines) if float(w) > 1.e-6]
        f.close(sum(weight*f.visit(starts[k], q, cust, depot)[0] for (k, q), weight in roots),
                float(first.split()[1]), 2.e-4)
        lp = {r for r, _ in roots if len(r[1]) >= 2}
        ip = {r for r in f.routes(z) if len(r[1]) >= 2}
        # The projected plan competes for a slot as it does in offer(). Empty
        # returns and singleton routes are the only free columns in this check.
        _, y, u = rank.prior.potential_admissions((None, key, path, None, None, None))
        costs = np.round(x[:, 10].astype('float64') * 200, 1)
        eligible = [j for j, (k, q) in enumerate(edits)
                    if costs[j]-u.get(k, 0.)-sum(y[i] for i in q) < -1.e-5]
        choices = {'all': set(edits), 'neg': {edits[j] for j in eligible}}
        for name, scores in [('GNN', predict(x, edits)), ('rule', rank.rule(x))]:
            order = sorted(eligible, key=lambda j: (-scores[j], edits[j]))
            for budget in (1, 2, 3):
                chosen = order[:budget*len(cust)]
                if name == 'rule':
                    check((x[chosen, 3] < 4).all(), 'clipped old price at cutoff')
                choices[name+str(budget)] = {edits[j] for j in chosen}
        row = dict(parent=rec['parent'], key=key, sec=float(z['seconds']),
                   repeat=any(len(set(q)) != len(q) for k, q in lp),
                   fractional=any(w < 1.-1.e-6 for _, w in roots))
        for a, available in choices.items():
            row['LP_'+a] = lp <= available
            row['IP_'+a] = ip <= available
        stats.append(row)
    check(len(stats) == fit['valid_n'] and len({r['key'] for r in stats}) == len(stats),
          'inner coverage')
    print('Inner validation on training parents with grow2 candidates only.')
    print('Full stored support including repeated LP customers. No plan slots given for free.')
    print('all = before sign filter, neg = all first-price negatives, 1/2/3 = top n/2n/3n negatives.')
    print('Offline float32 order can differ on ties. No extra four columns or batch cap.')
    for what in ('LP', 'IP'):
        names = [what+'_'+k for k in choices]
        print('group proved seconds', *names, '(counts / share of original seconds)')
        hard = sorted(stats, key=lambda r: (-r['sec'], r['key']))[:20]
        for label, subset in [('inner', stats), ('slowest20', hard)]:
            report(label, subset, names)
            if what == 'LP':
                print(label, 'repeated', sum(r['repeat'] for r in subset),
                      'fractional', sum(r['fractional'] for r in subset))
        if detail:
            for name in sorted(rank.INNER):
                report(name, [r for r in stats if r['parent'] == name], names)


def main():
    arg = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arg.add_argument('panels', nargs='+', choices=(*AUDITS, 'training'))
    arg.add_argument('--parents', action='store_true', help='include per-parent breakdowns')
    arg.add_argument('--explain', metavar='PARENT/STAGE', help='show donors for one proved stage, e.g. r209/21')
    arg.add_argument('--simple-donors', action='store_true', help='exclude repeated raw routes from validation')
    args = arg.parse_args()
    if args.simple_donors and 'training' in args.panels:
        arg.error('training uses a frozen export and does not support --simple-donors')
    selfcheck()
    shown = False
    for panel in args.panels:
        if panel == 'training':
            training(args.parents)
        else:
            shown |= validation(panel, args.parents, args.explain, args.simple_donors)
    check(not args.explain or shown, 'unknown or unproved validation stage')


if __name__ == '__main__':
    main()
