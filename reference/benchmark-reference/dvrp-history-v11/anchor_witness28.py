"""Independent trace checks for repairing an old order at its verified current start."""
from math import isfinite
from pathlib import Path
from types import FunctionType

from common28 import f, pr, req
from exchange26 import checker
from witness27 import pair
import event_witness28 as base
import delta_witness28 as delta
import run25
import test25


def gaps(q, x):
    for j in range(len(q)+1):
        yield q[:j]+(x,)+q[j:]


def masks(path, folder, env, t, parents, starts, cust, depot):
    """Only the verified start k matters here, not preferred or another vehicle."""
    _, x, *_ = test25.projected(path)
    cost = checker(starts, cust, depot)
    where = [j for j, (_, k, q, _) in enumerate(parents)
             if len(q) >= 2 and not any(isfinite(cost(k, v)) for v in gaps(q, x))]
    graph = [parents[j] for j in where]
    selected, error = base.masks(path, folder, env, t, graph, starts, cust, depot)
    kept = [q for _, _, q, _ in parents]
    for j, q in zip(where, selected, strict=True):
        kept[j] = q
    return kept, error


def rebuild(path, folder, env, t, parents, bank, original, x, starts, cust, depot, cost):
    kept, err = masks(path, folder, env, t, parents, starts, cust, depot)
    logs = delta.optional(folder, 'parents28.csv')
    built = dict(original)
    edited = {}
    for (i, k, q, pref), keep, r in zip(parents, kept, logs, strict=True):
        req((int(r['mother']), int(r['start']), r['old'], int(r['preferred']), r['kept'])
            == (i, k, base.text(q), pref, base.text(keep)), 'wrong verified start or event mask')
        if keep == q:
            continue
        req(len(q) >= 2 and i not in edited and
            not any(isfinite(cost(k, v)) for v in gaps(q, x)), 'direct admission at this start')
        edited[i] = k, q, pref, keep
        if not keep:
            continue
        options = [(cost(k, v), (k, v)) for v in gaps(keep, x)]
        best = min(c for c, _ in options)
        if not isfinite(best):
            continue
        # Equal-cost placements can differ by the last accumulated float bit.
        # Ownership must still belong to the original bank or first generator.
        tied = [b for c, b in options if abs(c-best) < 1.e-8 and
                bank.get(b) == built.get(b, i)]
        req(tied, 'missing minimum-cost single-start repair')
        b = max(tied, key=lambda route: bank[route] == i)
        built.setdefault(b, i)
    req(built == bank and len(edited) == int(t['ncut28']) and
        sum(not keep for _, _, _, keep in edited.values()) == int(t['skip28']),
        'extra start, changed ownership, invalid cut or skip count')
    return edited, err


def inspect_arm(key, arm, path, folder, env, t, parents, original, digest,
                ins, t0, x, starts, cust, depot, cost):
    bank = delta.check_queue(folder, t, original, digest, x)
    req(all(t[j] == t0[j] for j in ('input28', 'parents')) and
        not any(int(t[j]) for j in ('seed_base', 'seed_extra', 'derived')),
        'different projection or unexpected extra columns')
    if arm == 'insert':
        edited, err = {}, 0.
        sent = f.rows(folder/'offered25.csv')  # checked by the full control replay
    else:
        reconstruct = rebuild if arm == 'edit' else delta.rebuild
        edited, err = reconstruct(path, folder, env, t, parents, bank, original,
                                  x, starts, cust, depot, cost)
        sent = delta.quotes(folder, t, bank, original, x, cust, starts, cost, True)
    # Check all emitted children. A blocked verified vehicle does not imply
    # that the intact route cannot accept x on an alternative vehicle.
    blocked_all = {}
    for (s, child), i in bank.items():
        if (s, child) in original:
            continue
        req(i in edited and x in child, 'novel key without a real repair')
        k, old, _, keep = edited[i]
        req(keep and tuple(c for c in child if c != x) == keep and
            (arm != 'edit' or s == k), 'wrong survivor sequence or changed start')
        if i not in blocked_all:
            possible = {v for v in starts if any(isfinite(cost(v, route))
                                                 for route in gaps(old, x))}
            req(k not in possible and (arm == 'edit' or not possible), 'bad admission condition')
            blocked_all[i] = not possible
    cases = delta.cases_for(key, arm, sent, bank, original, edited, t, x)
    for r in cases:
        r['no_direct_at_start'] = 1
        r['no_direct_any_start'] = int(blocked_all[r['mother']])
    if not cases:
        req(f.sha(folder/'offered25.csv') == f.sha(ins/'offered25.csv') and
            t['quote_tag'] == t0['quote_tag'], 'unexpected change without a new quote')
    limit = 2 if arm == 'any' else 1
    req(0 <= int(t['skip28']) <= int(t['ncut28']) <= int(t['nsource28']) and
        int(t['novel28']) <= limit*(int(t['ncut28'])-int(t['skip28'])), 'repair budget')
    all_starts = sum(r['no_direct_any_start'] for r in cases)
    row = dict(key=key, arm=arm, bank=len(bank), original=len(original),
               insert_sha256=digest, bank_sha256=f.sha(folder/'variants25.csv'),
               sources=t['nsource28'], cut=t['ncut28'], skip=t['skip28'], novel=t['novel28'],
               submitted=len(sent), admitted=t['event28'], changed=len(cases),
               no_direct_at_start=len(cases), no_direct_any_start=all_starts,
               other_start_possible=len(cases)-all_starts, err=err)
    return row, cases


def audit_group(key, path, archives, arms):
    # Reconstruct the full ordinary library, including all cross-vehicle
    # insertions. The anchor filter affects graph membership only.
    control = FunctionType(base.audit.__code__, dict(vars(base), masks=masks))
    ins, t0 = archives['insert']
    original = {pair(r): int(r['mother']) for r in f.rows(ins/'variants25.csv')}
    digest = f.sha(ins/'variants25.csv')
    inputs, _, _ = control(key, path, ins, arms['insert'], t0, original)
    req(not any(int(t0[j]) for j in ('skip28', 'novel28', 'changed28', 'ncut28')),
        'unexpected insert modifications')
    req(t0['nsource28'] == archives['edit'][1]['nsource28'] and
        int(archives['any'][1]['nsource28']) <= int(t0['nsource28']), 'source inclusion')
    logs = delta.optional(ins, 'parents28.csv')
    parents = [(i, k, q, int(r['preferred'])) for (i, k, q), r in zip(inputs, logs, strict=True)]
    _, x, starts, cust, depot = test25.projected(path)
    cost = checker(starts, cust, depot)
    summary, cases = [], []
    for arm in ('insert', 'edit', 'any'):
        folder, t = archives[arm]
        row, examples = inspect_arm(key, arm, path, folder, arms[arm], t, parents, original,
                                    digest, ins, t0, x, starts, cust, depot, cost)
        summary.append(row)
        cases.extend(examples)
    return summary, cases, bool(inputs)


def replay(home, plan, verify):
    arms = plan['arms']
    req(plan['kernel'] == 'anchor' and plan['passes'] == 1 and
        set(arms) == {'A', 'insert', 'edit', 'any'} and
        arms['insert']['HP_LIVE28'] == 'insert' and 'HP_MIX28' not in arms['insert'] and
        arms['insert']['HP_ANCHOR28'] == arms['edit']['HP_ANCHOR28'] == '1' and
        'HP_ANCHOR28' not in arms['any'], 'anchor trace controls')
    for arm, model in (('edit', 'anchor1'), ('any', 'blocked1')):
        env = arms[arm]
        req(env['HP_LIVE28'] == 'mask' and env['HP_MIX28'] == '1' and
            Path(env['HP_LMODEL28']).parent.name == model, 'wrong policy for '+arm)
    sig = f.sha(home/'plan.json')
    rows, examples = [], []
    tested = False
    for p, keys, order in plan['schedule']:
        key, = keys
        req(p == 1 and len(order) == len(arms) and set(order) == set(arms), 'missing paired arm')
        path, state = pr.snapshot(key, plan['states'][key])
        refs, archives = {}, {}
        for arm in order:
            if not verify:
                pr.available()
            env = arms[arm]
            folder, zs, _ = pr.trial(home/'witness'/key/arm, [key, arm], sig, path, env,
                                     'replay', verify)
            z, = zs
            t, = run25.method_check(folder, env, zs)
            f.inspect(z, state, env['HP_METHOD'], refs)
            req(z['status'] == 'Optimal', 'anchor trace failed')
            if arm != 'A':
                test25.audit(path, folder, t)
                archives[arm] = folder, t
        summary, changed, has_input = audit_group(key, path, archives, arms)
        rows.extend(summary)
        examples.extend(changed)
        if not tested and has_input:
            base.fallback(home, key, path, sig, arms['edit'], state, refs, verify)
            for defect in ('pool', 'duals'):
                trial = home/'fallback'/defect/'trial'
                folder = trial/f.read(trial/'receipt.json')['folder']
                t, = f.rows(folder/'edits25.csv')
                req(not int(t['skip28']) and not int(t['novel28']), 'unexpected fallback repair')
            tested = True
        print('checked', key, flush=True)
    req(tested or not any(int(r['sources']) or int(r['bank']) for r in rows),
        'missing fallback check')
    f.publish(home/'anchor.csv', f.table(rows), verify)
    empty = (b'key,arm,stage,round,mother,preferred,old_start,old,kept,new_customer,gap,'
             b'start,child,rc,not_in_insert,no_direct_any_start,no_direct_at_start\r\n')
    f.publish(home/'anchor_cases.csv', f.table(examples) if examples else empty, verify)
    for arm in ('insert', 'edit', 'any'):
        print(arm, {k: sum(int(r[k]) for r in rows if r['arm'] == arm)
                    for k in ('sources', 'cut', 'skip', 'novel', 'submitted', 'admitted', 'changed',
                              'no_direct_at_start', 'no_direct_any_start', 'other_start_possible')})
    print('max error', max(r['err'] for r in rows))
