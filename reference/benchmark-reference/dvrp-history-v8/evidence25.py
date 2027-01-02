"""Descriptive, paired uncertainty after cmd25 verify. Never selects methods.

python -B evidence25.py selfcheck
python -B evidence25.py gh
Uses only a completed report and the frozen parent identities. Each coordinate
group is one sampling unit. Repetitions, stages and related mothers stay
together. Unreached inputs are not imputed. The outputs cannot turn incomplete
coverage into a pass, or change any primary calculation.
"""
import argparse
import json
from collections import defaultdict
from math import fsum, isclose, isfinite
from random import Random
from cmd25 import PANELS, checked_lock, ensure, home

SEED = 180419
REPS = 10000


def metrics(t):
    a, p, r, n = t
    ensure(all(isfinite(x) and x >= 0 for x in t) and a > 0, 'bad times')
    # Avoid dividing by A-N, whose sign can change across draws. Positive
    # half margins correspond to a majority share only if N saves time.
    return dict(saving_pct=100*(1-n/a), saved_s=a-n, vs_projection_s=p-n,
                vs_rule_s=r-n, margin20_s=.8*a-n, margin_half_s=r-(a+n)/2,
                margin_half_all_s=min(a,p,r)-(a+n)/2)


def totals(rows):
    return tuple(fsum(x) for x in zip(*rows, strict=True))


def describe(plan, cases, report, reps=REPS):
    arms = list(plan['arms'])
    ensure(arms == ['A','R0b4p4P',plan['rule'],plan['candidate']] and
           plan['passes'] == 2 and plan['mode'] == 'external', 'not a paired external test')
    ensure(report['no_numerical_or_error'], 'unresolved numerical issues')
    group = {c['parent']: c['coordinates'] for c in cases}
    ensure(len(group)==len(cases) and all(group.values()), 'missing or duplicate parents')
    parent = report['robustness']['by_parent']
    ensure(parent and set(parent)<=group.keys(), 'different population')
    ensure(sum(v['states'] for v in parent.values()) == report['dynamic_states'] and
           sum(c['planned'] for c in cases) == report['dynamic_states'] + report['unreachable'],
           'inconsistent reached counts')
    clustered = defaultdict(list)
    for name, v in sorted(parent.items()):
        row = tuple(v['score45_s'][m] for m in arms)
        ensure(all(isfinite(x) and x>=0 for x in row) and row[0]>0, 'invalid parent scores')
        clustered[group[name]].append(row)
    groups = [totals(clustered[k]) for k in sorted(clustered)]
    time = totals(groups)
    for m,t in zip(arms,time,strict=True):
        ensure(isclose(t,report['score45_s'][m],abs_tol=1.e-8,rel_tol=1.e-10),
               'mismatched report totals')
    main = metrics(time)
    result = dict(scope='reached states only, supplementary', method=arms[-1],
                  primary_pass=report['primary_pass'], states=report['dynamic_states'],
                  unreachable=report['unreachable'], reached_parents=len(parent), parents=len(cases),
                  reached_groups=len(groups), planned_groups=len(set(group.values())),
                  candidate_losses=report['lost_proofs_vs_A'][arms[-1]], paired_means=main)
    if len(groups)<2:
        return result
    rng = Random(SEED)
    n = len(groups)
    loo = [metrics(totals(groups[:i]+groups[i+1:])) for i in range(n)]
    result['drop_one_coordinate_range'] = {k:[min(t[k] for t in loo), max(t[k] for t in loo)] for k in main}
    result['resampling'] = dict(seed=SEED, draws=reps, unit='coordinate groups with reached events')
    samples = {k:[] for k in main}
    for i in range(reps):
        x = totals([groups[rng.randrange(n)] for _ in range(n)])
        for key, value in metrics(x).items():
            samples[key].append(value)
    # Inverse empirical CDF at 0.025 and 0.975.
    result['paired_percentile_95'] = {}
    for key, draws in samples.items():
        draws.sort()
        result['paired_percentile_95'][key] = [draws[(q*reps-1)//40] for q in (1,39)]
    return result


def selfcheck():
    methods = ['A','R0b4p4P','R','N']
    plan = dict(passes=2, mode='external', arms=dict.fromkeys(methods), candidate='N', rule='R')
    cases = [dict(parent=k,coordinates=group,planned=1) for k, group in zip('abcd','xxyz')]
    def record(row):
        return dict(states=1, score45_s=dict(zip(methods,row,strict=True)))
    parents = dict(a=record((10,9,9,6)), b=record((20,17,18,12)), c=record((30,27,24,27)))
    report = dict(robustness=dict(by_parent=parents),dynamic_states=3,unreachable=1,
                  no_numerical_or_error=True,primary_pass=False,lost_proofs_vs_A={'N':0},
                  score45_s=record((60,53,51,45))['score45_s'])
    out = describe(plan,cases,report,400)
    ensure(out==describe(plan,cases,report,400) and out['reached_groups']==2 and
           out['planned_groups']==3 and not out['primary_pass'], 'wrong grouping')
    ensure(out['paired_means']['saving_pct']==25 and out['paired_means']['margin_half_s']==-1.5 and
           out['paired_means']['vs_rule_s']==6 and out['paired_means']['margin20_s']==3,
           'mismatched margins')
    ensure(out['paired_percentile_95']['vs_rule_s']==[-6,18] and
           out['drop_one_coordinate_range']['vs_rule_s']==[-3,9], 'split correlated stages')
    report['score45_s']['N'] += 1
    try:
        describe(plan,cases,report,10)
    except ValueError:
        print('Paired day sums, common-coordinate clustering, margins and mismatch checks passed.')
        return
    raise AssertionError('accepted altered time')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('panel', choices=('selfcheck',*PANELS))
    which = parser.parse_args().panel
    if which=='selfcheck':
        selfcheck()
        return
    root = home(which)
    gh = which=='gh'
    plan, digest = checked_lock(root)
    path = root / ('summary.json' if gh else 'report.json')
    ensure(path.is_file(), 'finish and verify the complete predeclared panel first')
    # Recompute from the original trial receipts. This path may read a
    # cached tensor but can neither fetch a test set nor launch a solver.
    from contextlib import redirect_stdout
    import sys
    from build25 import f
    import rollout25
    from screen25 import ai_majority
    with redirect_stdout(sys.stderr):
        verified = rollout25.fixed(which)
    payload = path.read_bytes()
    ensure(verified['fixed_lock']==digest and f.digest(payload)==verified['fixed_files'][str(path)],
           'report changed after receipt verification')
    report = json.loads(payload)
    ensure(report['lock' if gh else 'design']==digest and
           report['ai_majority_pass']==ai_majority(plan,report), 'report not from this lock')
    out = describe(plan, list(verified['cases'].values()), report)
    from attribution25 import categories
    import csv,io
    paired=root / ('paired.csv' if gh else 'observations.csv')
    raw=paired.read_bytes()
    ensure(f.digest(raw)==verified['fixed_files'][str(paired)], 'paired data changed after verification')
    out['submissions']=categories(plan,csv.DictReader(io.StringIO(raw.decode('utf-8-sig'))),report)
    out['ai_majority_pass'] = report['ai_majority_pass']
    print(json.dumps(out,indent=2,allow_nan=False))


if __name__=='__main__':
    main()
