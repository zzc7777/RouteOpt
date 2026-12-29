"""Validate paired mixed-R1C traces and report work counts, never elapsed times."""
import argparse
import csv
import json
from collections import Counter, defaultdict
from pathlib import Path

from run_trace import CASES, MODES, read, snapshot


def check(test, message):
    if not test:
        raise ValueError(message)


def ratio(a, b):
    return round(a / b, 8) if b else None


def totals(rows):
    c = Counter()
    for row in rows:
        for key, value in row.items():
            if key.endswith('_peak'):
                c[key] = max(c[key], value)
            else:
                c[key] += value
    return dict(c)


def calls_for(folder, metrics, stage):
    rows = []
    for n, record in enumerate(read(folder / 'calls.csv'), 1):
        level = record.pop('level')
        r = {k: int(v) for k, v in record.items()}
        check(r['call'] == n and r['stage'] == stage and r['bi'] == r['cost'] == 1, 'call identity or scope')
        check(r['f_retained'] + r['b_retained'] == r['generated'], 'label accounting')
        check(1 <= r['physical'] <= r['groups'] == r['launched'] <= r['starts'], 'unexpected group schedule')
        for s in ('f_', 'b_'):
            check(r[s+'nonempty'] <= r[s+'customers'] <= r[s+'retained'], 'customer labels')
            check(r[s+'nonempty'] <= r[s+'sum'] and r[s+'peak'] <= r['active'], 'residue count')
            q, b = r[s+'qualified'], r[s+'blocked']
            if level == 'exact':
                check(q == r[s+'success'] + b and (r['active'] or not b), 'dominance accounting')
            else:
                check(q == b == 0, 'heuristic dominance')
        check(r['f_qualified'] + r['b_qualified'] <= r['checks'], 'checks')
        rows.append(dict(r, level=level))
    for k, name in [('generated', 'labels'), ('checks', 'dominance_checks'), ('joins', 'join_checks')]:
        check(sum(x[k] for x in rows) == int(metrics[name]), name)
    for level in ('light', 'heavy', 'exact'):
        check(sum(x['level'] == level for x in rows) == int(metrics[level + '_calls']), level)
    return rows


def work(rows):
    c = Counter()
    for r in rows:
        c['calls'] += 1
        for k in ('generated', 'checks', 'joins', 'suffix_tests', 'physical', 'groups', 'active', 'starts'):
            c[k] += r[k]
        for side in ('f_', 'b_'):
            for k in ('retained', 'customers', 'sum', 'nonempty', 'qualified', 'blocked', 'success'):
                c[side+k] += r[side+k]
            c[side+'peak'] = max(c[side+'peak'], r[side+'peak'])
    return dict(c)


def rates(c):
    result = dict(c, labels_per_call=ratio(c['generated'], c['calls']),
                  extra_groups=c['groups']-c['physical'], groups_per_call=ratio(c['groups'], c['calls']))
    for key in ('qualified', 'blocked', 'sum', 'customers', 'nonempty'):
        result[key] = c['f_'+key] + c['b_'+key]
    for s in ('', 'f_', 'b_'):
        result[s+'blocked_rate'] = ratio(result[s+'blocked'], result[s+'qualified'])
        result[s+'mean_residues'] = ratio(result[s+'sum'], result[s+'customers'])
    return result


def memory_for(folder, calls, mode, stage):
    by_call = defaultdict(list)
    c = Counter()
    for row in read(folder / 'memory.csv'):
        cid = int(row['call'])
        check(1 <= cid <= len(calls) and int(row['stage']) == stage, 'memory identity')
        n = calls[cid-1]['starts']
        check(row['by_start'] == '1' and int(row['mixed']) == (mode == 'mixed_only'), 'cut type')
        check(float(row['dual']) < 0 and row['memory_modes'].split('|') == ['N'] * n, 'expected node memory')
        def vector(name):
            a = list(map(int, row[name].split('|')))
            check(len(a) == n, name)
            return a
        keys, seeds = vector('start_keys'), vector('initial_residues')
        sizes, extras = vector('memory_sizes'), vector('extra_sizes')
        base = int(row['base_customers'])
        check(len(set(keys)) == n and keys[0] == seeds[0] == 0, 'start identities')
        check(all(0 <= x < int(row['denominator']) for x in seeds), 'residue range')
        check(sum(x > 0 for x in seeds) == int(row['vehicles']), 'vehicle weights')
        check(base <= int(row['intersection_size']) <= min(sizes) <= max(sizes) <= int(row['union_size']), 'set sizes')
        check([x-base for x in sizes] == extras, 'extra memory')
        check(len(set(vector('group_ids'))) == int(row['memory_groups']), 'row partition')
        by_call[cid].append(row)
        c['occurrences'] += 1
        c['multi_memory'] += int(row['memory_groups']) > 1
        c['starts'] += n
        c['base_sum'] += base * n
        c['size_sum'] += sum(sizes)
        c['size_peak'] = max(c['size_peak'], max(sizes))
        c['extra_sum'] += sum(extras)
        c['extra_peak'] = max(c['extra_peak'], max(extras))
        for seed, size, extra in zip(seeds, sizes, extras):
            c['selected'] += seed > 0
            c['selected_size'] += size if seed else 0
            c['selected_extra'] += extra if seed else 0
    for call in calls:
        rows = by_call[call['call']]
        check(len(rows) == call['active'] == len({r['cut_id'] for r in rows}), 'active rule count')
        if rows:
            plans = {r['plan_ids'] for r in rows}
            check(len(plans) == 1, 'inconsistent plan')
            columns = list(zip(*(r['group_ids'].split('|') for r in rows)))
            ids = rows[0]['plan_ids'].split('|')
            count = len(set(columns))
            check(len(set(zip(ids, columns))) == count == len(set(ids)) == int(rows[0]['plan_groups']), 'joint partition')
    return dict(c), by_call


def residue_for(folder):
    c = Counter()
    entries = defaultdict(list)
    for row in read(folder / 'residue.csv'):
        r = {k: int(v) for k, v in row.items()}
        entries[r['candidate']].append(r)
        a, z = r['actual'], r['zero']
        check(min(a, z) >= r['base'] and a-z == r['added']-r['removed'], 'memory difference')
        c['pairs'] += 1
        if not r['initial']:
            check(r['added'] == r['removed'] == 0, 'changed option for unselected start')
            continue
        c['selected'] += 1
        c['larger'] += a > z
        c['smaller'] += a < z
        c['equal_size'] += a == z
        c['same_set'] += not (r['added'] or r['removed'])
        for key in ('actual','zero','added','removed','base'):
            c[key] += r[key]
    for rows in entries.values():
        check(len({r['start'] for r in rows}) == len(rows), 'duplicate start')
        check(sum(r['initial'] > 0 for r in rows) == rows[0]['vehicles'], 'missing vehicle')
        c['candidates'] += 1
        c['updates'] += rows[0]['update']
    return dict(c)


def veto_detail(folder, calls, memory, mode):
    counts = defaultdict(Counter)
    seen = set()
    for row in read(folder / 'veto.csv'):
        i, slot, side = int(row['call']), int(row['slot']), row['side']
        call = calls[i-1]
        rule = memory[i][slot]  # memory.csv uses the same global slot order as LmPlan.
        blocked = call[side+'_blocked']
        needed, alone = int(row['needed']), int(row['alone'])
        check(call['level'] == 'exact' and blocked and max(needed, alone) <= blocked, 'veto totals')
        check((i, slot, side) not in seen, 'duplicate veto slot')
        seen.add((i, slot, side))
        k = (rule['cut_id'], rule['base_customers'], rule['memory_sizes'])
        counts[k].update({side+'_needed': needed, side+'_alone': alone})
    expected = {(r['call'], s, side) for r in calls for side in 'fb' if r[side+'_blocked'] for s in range(r['active'])}
    check(seen == expected, 'incomplete veto replay')
    for (cut, base, sizes), c in counts.items():
        yield dict(mode=mode, cut=cut, base=base, memory_sizes=sizes, f_needed=c['f_needed'],
                   b_needed=c['b_needed'], needed=c['f_needed']+c['b_needed'], alone=c['f_alone']+c['b_alone'])


def summarize(run, detail=None):
    manifest = json.loads((run / 'manifest.json').read_bytes())
    names = [f'{case}-{stage}-{mode}' for case, stage in CASES for mode in MODES]
    check([z['tag'] for z in manifest['runs']] == names, 'incomplete paired experiment')
    if detail:
        check((run.parent/'source_hashes.json').read_bytes() == (detail.parent/'source_hashes.json').read_bytes(),
              'production sources differ')
    tables = defaultdict(list)
    combined = defaultdict(list)
    for case, stage in CASES:
        tag = f'{case}-{stage}'
        states, objectives, prefixes = [], [], []
        for mode in MODES:
            folder = run / (tag+'-'+mode)
            state, solved, metrics = snapshot(folder/'solve.log', stage)
            check(solved['status'] == 'Optimal' and solved['executed'] == 'true', 'incomplete solve')
            states.append([x for x in state if not x.startswith('STAGE_CUTS ')])
            obj = float(solved['ub'])
            objectives.append(obj)
            calls = calls_for(folder, metrics, stage)
            first = next((i for i, r in enumerate(calls) if r['active']), len(calls))
            prefixes.append(calls[:first])
            mem, by_call = memory_for(folder, calls, mode, stage)
            meta = dict(stage=tag, mode=mode)
            tables['summary'].append(dict(**meta, objective=obj, root_status=metrics['root_status'],
                root_lb=metrics['root_lower_bound'], root_gap=round(obj-float(metrics['root_lower_bound']), 6),
                nodes=metrics['nodes'], cut_rounds=metrics['cut_rounds'], cg_iterations=metrics['cg_iterations'],
                pre_calls=first, pre_labels=sum(r['generated'] for r in calls[:first]),
                **rates(work(calls))))
            blocks = {'all': calls, 'root': [r for r in calls if not r['node']],
                      'branch': [r for r in calls if r['node']],
                      'active_exact': [r for r in calls if r['level']=='exact' and r['active']]}
            for level in ('light','heavy','exact'):
                blocks[level] = [r for r in calls if r['level'] == level]
            for level, rows in blocks.items():
                if rows:
                    data = work(rows)
                    tables['levels'].append(dict(**meta, subset=level, **rates(data)))
                    combined['levels',mode,level].append(data)
            tables['memory_summary'].append(dict(**meta, **mem))
            combined['memory_summary',mode,''].append(mem)
            if mode == 'mixed_only':
                rc = residue_for(folder)
                tables['residue_summary'].append(dict(**meta, **rc))
                combined['residue_summary',mode,''].append(rc)
            if detail and tag == 'rc202-1':
                extra = detail / folder.name
                for name in ('calls.csv','memory.csv','residue.csv'):
                    if (folder/name).exists():
                        check((folder/name).read_bytes() == (extra/name).read_bytes(), 'detailed replay differs')
                tables['rc202_veto'].extend(veto_detail(extra, calls, by_call, mode))
        check(states[0] == states[1] and abs(objectives[0]-objectives[1]) <= 1e-6, 'unpaired stage')
        check(prefixes[0] == prefixes[1], 'different pricing prefix before first active cut')
    for (name, mode, level), parts in combined.items():
        c = totals(parts)
        data = dict(subset=level, **rates(c)) if name == 'levels' else c
        tables[name].append(dict(stage='total', mode=mode, **data))
    for name, rows in tables.items():
        with (run/(name+'.csv')).open('w', encoding='utf-8', newline='') as f:
            writer = csv.DictWriter(f, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        print(name, len(rows))
    print('Drift vs historical records:', {r['tag']:r['drift'] for r in manifest['runs'] if r['drift']})


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('run', type=Path)
    cli.add_argument('--rc202-detail', type=Path)
    options = cli.parse_args()
    summarize(options.run, options.rc202_detail)
