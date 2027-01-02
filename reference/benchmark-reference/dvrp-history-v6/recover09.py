"""Resume the r09 development panel without changing its solver or original plan.

Only one documented numerical exit is recoverable. The frozen driver rejects
it before writing a receipt. Retain the actual code and full charge, and use
the same validation again on every resume and verification.
"""
import argparse
import math
from pathlib import Path
import time

import followup09 as job

pr, st, f, check = job.pr, job.st, job.f, job.check
NUMERIC = 'NumericalUnresolved'
MESSAGE = 'non-time failure: complete pricing, but numerical bound does not certify termination'
NORMAL = {'Optimal', 'TimeLimit', 'ResourceLimit', 'NodeLimit', 'IterationLimit'}
FIELDS = ('bp', 'copy', 'network20', 'lp', 'root', 'light_s', 'heavy_s', 'exact_s',
          'nodes', 'it', 'simplex', 'lb', 'ub', 'root_it', 'root_cols', 'addH',
          'ng_changes', 'cut_calls')


def validate_exit(folder, row, code, method):
    check(row['chosen'] == method and int(row['fresh']) == 1, 'wrong method or stale solve')
    if code == 1 and row['status'] == NUMERIC:
        check((folder/'log.txt').read_text(encoding='utf-8').splitlines() == [MESSAGE],
              'unexpected numerical failure log')
        return
    check(code == 0 and row['status'] in NORMAL, 'unrecognized solver status or exit')


def trial(place, key, sig, source, flags, verify):
    check(place.resolve() == place, 'redirected trial')
    receipt = place/'receipt.json'
    missing = not receipt.exists() and not verify
    before = set(place.iterdir()) if missing and place.exists() else set()
    start = time.perf_counter()
    try:
        folder, rows, saved = pr.trial(place, key, sig, source, flags, 'replay', verify)
    except ValueError as exc:
        # protocol.child raises this exact tuple on nonzero exit. Never
        # reinterpret a validation error, unknown exit or an old attempt.
        elapsed = time.perf_counter() - start
        cmd = [str(pr.EXE), str(source), *pr.PARAMS]
        if not missing or exc.args != ((cmd, 1),) or receipt.exists():
            raise
        folder, = set(place.iterdir()) - before
        check(folder.is_dir() and folder.resolve() == folder, 'unexpected trial directory')
        row, = f.rows(folder/'stages.csv')
        validate_exit(folder, row, 1, flags['HP_METHOD'])
        pr.actions(folder, flags, [row])
        raw = {p.name: f.sha(p) for p in folder.iterdir() if p.is_file()}
        f.publish(receipt, f.encoded(dict(folder=folder.name, key=key, hash=sig,
                  outer=elapsed, code=1, raw=raw, clock='trial wrapper incl. exception')))
        folder, rows, saved = pr.trial(place, key, sig, source, flags, 'replay', True)
    row, = rows
    validate_exit(folder, row, saved['code'], flags['HP_METHOD'])
    if saved['code'] == 1:
        check(saved.get('clock') == 'trial wrapper incl. exception', 'unmarked numerical receipt')
    return folder, row, saved


def observation(place, key, sig, state, mode, meta, refs, verify):
    source, data = state
    folder, row, saved = trial(place, key, sig, source, mode, verify)
    score = f.inspect(row, data, mode['HP_METHOD'], refs)
    measured = float(row['bp']) + float(row['copy'])
    f.close(score, min(measured, 45.) if row['status'] == 'Optimal' else 45.)
    if row['status'] == NUMERIC:
        print(f'NUMERICAL  {key[1]} {key[2]}  未证优，计 45 秒。现场 {folder}', flush=True)
    result = dict(block=key[1], parent=meta['parent'], stage=int(row['stage']),
                  arm=key[2], repeat=key[0], input_sha=meta['sha'], status=row['status'],
                  score=score, outer=saved['outer'], graph_count=row['graph_count'],
                  inference_count=row['inference_count'])
    result.update((name, float(row[name])) for name in FIELDS)
    return result


def execute(home, verify):
    design = job.design()
    f.publish(home/'design.json', f.encoded(design), True)
    states, days = st.recorded(job.PANEL, True)
    schedule = [[1, key, m] for key, m in job.inspect_frame(states, days)]
    plan = dict(spec=design, states=states, days=days, schedule=schedule)
    f.publish(home/'plan.json', f.encoded(plan), True)
    sig = f.sha(home/'plan.json')
    inputs = {key: pr.snapshot(key, meta) for key, meta in states.items()}
    policy = dict(plan=sig, driver=f.sha(Path(__file__)), code=1,
                  message=MESSAGE, status=NUMERIC, unsolved_seconds=45)
    f.publish(home/'recovery.json', f.encoded(policy), verify)
    print('r09 recovery | original plan', sig, '| numerical failures kept unproved.', flush=True)
    progress = home/'progress.csv'
    capacity_at = 0.
    records, changed = [], False
    try:
        for i, item in enumerate(schedule):
            _, key, method = item
            if i % len(job.ORDER) == 0:
                refs = {}
            place = home/'p1'/key/method
            fresh = not verify and not (place/'receipt.json').is_file()
            if fresh and (i % 16 == 0 or time.monotonic() >= capacity_at):
                pr.available()
                capacity_at = time.monotonic() + 8.
            r = observation(place, item, sig, inputs[key], design['arms'][method],
                            states[key], refs, verify)
            records.append(r)
            changed |= fresh
            if (i+1) % len(job.ORDER) == 0:
                # An unproved arm may have run before the first proof.
                for q in records[-len(job.ORDER):]:
                    if q['stage'] in refs and q['status'] != 'Optimal':
                        opt = refs[q['stage']]
                        check(math.isfinite(q['lb']) and q['lb'] <= opt+2.e-4 and
                              (q['ub'] == -1 or q['ub']+f.EPS >= opt), 'inconsistent bounds')
            if (i+1) % 32 == 0 and changed:
                print(i+1, '/', len(schedule), key, method, flush=True)
                pr.write(progress, f.table(records))
                changed = False
            elif not fresh and (i+1) % 500 == 0:
                print('核验已有记录', i+1, '/', len(schedule), flush=True)
    finally:
        if changed:
            pr.write(progress, f.table(records))
    stats, parents = st.summary(records, job.ORDER, 1)
    effects = st.contrasts(records, job.ORDER, 1)
    for name, data in [('trials', records), ('summary', stats), ('parents', parents),
                       ('reach', days), ('effects', effects)]:
        f.publish(home/(name+'.csv'), f.table(data), verify)
    print('Paired runs', len(records), 'numerically unresolved',
          sum(r['status'] == NUMERIC for r in records), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('run', 'verify'))
    args = parser.parse_args()
    home = pr.WORK/'fixed'/'paired09'
    check(home.resolve() == home and (home/'plan.json').is_file(), 'existing r09 plan required')
    with f.exclusive(pr.WORK), f.exclusive(home):
        execute(home, args.action == 'verify')


if __name__ == '__main__':
    main()
