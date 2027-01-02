"""Supplementary checks for v25 paired dynamic-stage results. No file I/O.

Use robustness(observations, plan, days, report) after full18.summarize.
Adding the materialized cases to plan enables coordinate/family summaries.
The selected comparator is fixed for all breakdowns. No per-input oracle,
no pooling of different runs, and no changes to the primary test.
"""
from collections import defaultdict
from math import fsum, isclose, isfinite
from statistics import median


def _require(condition, message):
    if not condition:
        raise ValueError('screen25: ' + message)


def _percent(base, candidate):
    return 100*(1-candidate/base) if base > 0 else None


def _share(cold, control, candidate):
    return (control-candidate)/(cold-candidate) if cold > candidate else None


def ai_majority(plan, report):
    """Extra screen for the claim that learning explains most of the saving.

    Keep the original matched-rule and coverage screen. The control is
    chosen by full-panel total, never by instance, layout or event.
    """
    methods = ['A','R0b4p4P', plan['rule'], plan['candidate']]
    _require(list(plan['arms']) == methods and len(set(methods)) == 4, 'unexpected controls')
    if not report['primary_pass']:
        return False
    a, p, r, n = (report['score45_s'][m] for m in methods)
    _require(all(isfinite(t) and t>=0 for t in (a,p,r,n)) and a>0, 'invalid paired totals')
    return bool(n<a and min(a,p,r)>n and min(a,p,r)-(a+n)/2 >= -1.e-12)


def _pairs(observations, arms, passes, days):
    pairs = defaultdict(dict)
    identity = {}
    order = defaultdict(list)
    rank = defaultdict(dict)
    for z in observations:
        block, arm, p = z['block'], z['arm'], int(z['rep'])
        key = (p, block)
        _require(arm in arms and 1 <= p <= passes and arm not in pairs[key], 'unknown or duplicate trial')
        tag = z['parent'], z['input_sha']
        _require(tag == identity.setdefault(block, tag), 'changed replay input or parent')
        value, ok = float(z['score45']), z['status'] == 'Optimal'
        _require(isfinite(value) and 0 <= value <= 45 and (ok or value == 45), 'invalid score45')
        if not pairs[key]:
            order[p].append(block)
        pairs[key][arm] = (value, ok)
        if 'rank' in z:
            rank[key][arm] = int(z['rank'])
    _require(pairs and len(pairs) == passes*len(identity) and
             all(g.keys() == arms.keys() for g in pairs.values()), 'incomplete pairing')
    expected = {d['parent']: int(d.get('sampled', d['reached'])) for d in days}
    parents = defaultdict(list)
    for block, (name, digest) in identity.items():
        parents[name].append(block)
    _require(len(expected) == len(days) and parents.keys() <= expected.keys() and
             all(len(parents.get(k, ())) == n for k, n in expected.items()), 'day coverage mismatch')
    reverse = dict(block_order=None, within_block=None)
    if passes == 2:
        reverse['block_order'] = order[1] == order[2][::-1]
    if rank:
        # NDS uses zero-based ranks, GH uses one-based ranks.
        start = min(next(iter(rank.values())).values())
        _require(start in (0, 1) and len(rank) == len(pairs) and
                 all(sorted(g.values()) == list(range(start, start+len(arms))) for g in rank.values()),
                 'incomplete or duplicate ranks')
        if passes == 2:
            reverse['within_block'] = all(rank[1,b][a]+rank[2,b][a] == 2*start+len(arms)-1
                                          for b in identity for a in arms)
    return pairs, parents, reverse


def robustness(observations, plan, days, report):
    """Return a JSON-safe diagnostic. All proof counts are raw trial counts."""
    arms, candidate, rule = plan['arms'], plan['candidate'], plan['rule']
    passes = int(plan['passes'])
    _require(passes in (1, 2) and candidate != rule and {candidate, rule} <= arms.keys()
             and 'A' in arms and candidate != 'A' and rule != 'A', 'invalid plan')
    projection = next((a for a in ('R0b4p4P', 'P') if a in arms), None)
    controls = list(dict.fromkeys(a for a in ('A', projection, rule) if a is not None))
    _require(candidate not in controls, 'candidate is a control')
    pairs, parents, reverse = _pairs(observations, arms, passes, days)
    parent_of = {b:k for k, blocks in parents.items() for b in blocks}
    all_keys = list(pairs)

    def totals(keys, divisor):
        return {a: fsum(pairs[k][a][0] for k in keys)/divisor for a in arms}

    elapsed = totals(all_keys, passes)
    for arm, value in report.get('score45_s', {}).items():
        _require(isclose(elapsed[arm], value, abs_tol=1.e-8, rel_tol=1.e-10), 'different primary total')
    best = min(controls, key=elapsed.get)
    failures = {a: sum(not g[a][1] for g in pairs.values()) for a in arms}

    def compare(keys, times, control):
        n = times[candidate]
        return dict(saving_pct=_percent(times[control], n), saved_s=times[control]-n,
                    lost_proofs=sum(pairs[k][control][1] and not pairs[k][candidate][1] for k in keys),
                    gained_proofs=sum(pairs[k][candidate][1] and not pairs[k][control][1] for k in keys),
                    faster_trials=sum(pairs[k][candidate][0] < pairs[k][control][0] for k in keys))

    def view(keys, divisor=passes):
        t = totals(keys, divisor)
        return dict(states=len(keys)//divisor, score45_s={k:t[k] for k in [*controls, candidate]},
                    vs_cold_pct=_percent(t['A'], t[candidate]),
                    vs_best_pct=_percent(t[best], t[candidate]),
                    incremental_share_vs_best=_share(t['A'], t[best], t[candidate]),
                    unproved=sum(not pairs[k][candidate][1] for k in keys),
                    lost_vs_best=compare(keys, t, best)['lost_proofs'])

    def grouped(mapping, leave_out=False):
        result = {}
        for group in sorted(set(mapping.values())):
            keys = [k for k in all_keys if (mapping[parent_of[k[1]]] == group) != leave_out]
            if keys:
                result[group] = view(keys)
        return result

    names = {k:k for k in parents}
    by_parent, leave = grouped(names), grouped(names, True)
    parent_pct = [z['vs_cold_pct'] for z in by_parent.values() if z['vs_cold_pct'] is not None]
    result = dict(role='supplementary only', controls=controls, best_control=best,
                  basis='Minimum total score45 over all paired trials, fixed in every subgroup. Times averaged over passes. Counts include all passes.',
                  passes=passes, reverse_order=reverse, states=len(parent_of), paired_trials=len(pairs),
                  planned_events=sum(int(d['planned']) for d in days),
                  reached_events=sum(int(d['reached']) for d in days),
                  candidate=candidate, rule=rule, unproved_trials=failures,
                  score45_s={k:elapsed[k] for k in [*controls, candidate]},
                  parents_faster_than_best=sum(z['vs_best_pct'] is not None and z['vs_best_pct']>0
                                              for z in by_parent.values()),
                  all_candidate_proved=failures[candidate] == 0,
                  all_arms_proved=not any(failures.values()),
                  comparisons={a:compare(all_keys, elapsed, a) for a in controls},
                  incremental_share_vs_best=_share(elapsed['A'], elapsed[best], elapsed[candidate]),
                  per_pass={str(p):view([k for k in all_keys if k[0] == p], 1) for p in range(1, passes+1)},
                  parents_at_least_20=sum(x >= 20-1.e-9 for x in parent_pct),
                  median_parent_pct=median(parent_pct) if parent_pct else None,
                  by_parent=by_parent, leave_one_parent_out=leave)
    for field in ('vs_cold_pct', 'vs_best_pct', 'incremental_share_vs_best'):
        result['min_leave_one_parent_out_'+field] = min((s[field] for s in leave.values()
                                                       if s[field] is not None), default=None)
    if plan.get('mode') == 'external' and report.get('no_numerical_or_error'):
        # Never change the primary denominator. Explain what reached the
        # evaluation, including days stopped before the first dynamic event.
        release = {d['parent']: ('all_dynamic' if int(d['planned'])==100 else 'mixed')
                   for d in days}
        result['by_release'] = grouped(release)
        for label in sorted(set(release.values())):
            batch = [d for d in days if release[d['parent']] == label]
            entry = result['by_release'].setdefault(label, {'states':0})
            entry.update(days=len(batch), planned=sum(int(d['planned']) for d in batch),
                         reached=sum(int(d['reached']) for d in batch))
        stopped = {d['parent']:int(d['reached']) for d in days if int(d['reached']) and
                   d.get('end','Optimal') != 'Optimal'}
        # Recording (including snapshot I/O) and paired replays are separate
        # processes. Do not attribute the recording stop to any replay arm.
        terminals = defaultdict(list)
        for z in observations:
            if (z['arm']=='A' and z['parent'] in stopped and
                    int(z['stage'])==stopped[z['parent']]):
                terminals[z['parent']].append(z['status'])
        result['record_stop_dynamic'] = stopped
        result['cold_replay_proved_all_at_stop'] = sorted(
            k for k,r in terminals.items() if len(r)==passes and all(v=='Optimal' for v in r))
        size = {}
        for z in observations:
            n = int(z['n'])
            _require(n == size.setdefault(z['block'], n), 'different pending customers')
        result['by_pending'] = {}
        for large, label in ((False, 'below_30'), (True, 'at_least_30')):
            ks = [k for k in all_keys if (size[k[1]] >= 30) == large]
            if ks:
                result['by_pending'][label] = view(ks)
        _require(sum(d['states'] for d in result['by_pending'].values()) ==
                 sum(d['states'] for d in result['by_release'].values()) ==
                 result['states'], 'subgroup coverage mismatch')
    info = {c['parent']: c for c in plan.get('cases', ())}
    for key in ('coordinates', 'family', 'service'):
        if all(key in info.get(p, {}) for p in parents):
            labels = {p:str(info[p][key]) for p in parents}
            if key == 'coordinates':
                result['coordinate_groups'] = len(set(labels.values()))
                if len(set(labels.values())) < len(parents):
                    result['leave_one_layout_out'] = grouped(labels, True)
            else:
                result['by_'+key] = grouped(labels)
    return result


def _selfcheck():
    import json
    rows = []
    plan = dict(arms=dict.fromkeys(['A','P','R','N']), candidate='N', rule='R', passes=2)
    days = [dict(parent=b, planned=1, reached=1) for b in ('a','b')]
    for p in (1,2):
        for b in ('ab' if p==1 else 'ba'):
            scores = (10,9,5,4) if b=='a' else (5,4,10,3)
            for j,(arm,t) in enumerate(zip(plan['arms'],scores,strict=True)):
                rows.append(dict(block=b, parent=b, input_sha=b, arm=arm, rep=p, rank=j if p==1 else 3-j,
                                 status='Optimal', score45=t))
    result = robustness(rows, plan, days, {})
    _require(result['best_control']=='P' and result['incremental_share_vs_best']==.75 and
             all(result['reverse_order'].values()), 'global comparator or reverse order')
    extras = robustness([dict(z, n=30 if z['parent']=='b' else 29, stage=1) for z in rows],
                        dict(plan, mode='external'),
                        [days[0], dict(days[1],end='TimeLimit'), dict(parent='empty', planned=100, reached=0)],
                        {'no_numerical_or_error':True})
    _require(extras['cold_replay_proved_all_at_stop']==['b'] and
             extras['by_pending']['at_least_30']['score45_s']['N']==3 and
             extras['by_pending']['below_30']['states']==1 and
             extras['by_release']['mixed']['states']==2 and
             extras['by_release']['all_dynamic']==dict(days=1, planned=100, reached=0, states=0),
             'supplementary groups or day stopped at initialization')
    json.dumps(extras, allow_nan=False)
    rows[-1].update(status='TimeLimit', score45=45)
    gh = dict(plan, arms=dict.fromkeys(['A','R','N']))
    smaller = [dict(z, rank=(list(gh['arms']).index(z['arm'])+1 if z['rep']==1
                               else 3-list(gh['arms']).index(z['arm']))) for z in rows if z['arm']!='P']
    result = robustness(smaller, gh, days, {})
    _require(result['comparisons']['R']['lost_proofs']==1 and not result['all_candidate_proved']
             and result['incremental_share_vs_best'] is None, 'timeout or omitted projection')
    try:
        robustness(rows[:-1], plan, days, {})
    except ValueError:
        return
    raise ValueError('incomplete pair accepted')


if __name__ == '__main__':
    _selfcheck()
    print('Paired diagnostic self-check passed')
