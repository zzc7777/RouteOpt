"""Report verified fixed development runs. Run the matching --verify first.

Example: report27.py pilot --candidate edit --match repair --controls A P R repair
Compare with one fixed nonlearning method per aggregate, never an event-wise
minimum. Component timers are raw and can overlap. This script starts no solves.
"""
import argparse
from math import fsum, isfinite
from pathlib import Path
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent/'dvrp-history-v9'))
import score26 as old

OUT = HERE.parents[2]/'build/hp27'
req = old.req
BOTH = (1, 2)
TIMERS = ('lp', 'light_s', 'heavy_s', 'exact_s', 'build', 'offer', 'infer', 'copy')


def read(names, root=OUT):
    saved = old.OUT
    try:
        old.OUT = root
        data, arms = old.read(names)
    finally:
        old.OUT = saved
    req(data and 'A' in arms, 'missing positive stages or A')
    for g in data.values():
        req(len({int(t['n']) for t in g.values()}) == 1, 'different stage dimensions')
        req(all(isfinite(float(t[k])) and float(t[k]) >= 0 for t in g.values() for k in TIMERS),
            'invalid component clock')
    return data, arms


def aggregate(groups, arms, passes=BOTH):
    summary = {}
    for m in arms:
        pairs = [(g['A', i]['status'] == 'Optimal', g[m, i]) for g in groups for i in passes]
        times = {k: fsum(float(t[k]) for _, t in pairs)/len(passes) for k in ('score', *TIMERS)}
        times.update(lost=sum(ok and t['status'] != 'Optimal' for ok, t in pairs),
                     gained=sum(not ok and t['status'] == 'Optimal' for ok, t in pairs),
                     proofs=sum(t['status'] == 'Optimal' for _, t in pairs))
        summary[m] = times
    return summary


def report(data, arms, candidate, match, controls):
    req(candidate in arms and match in arms and candidate != match and candidate != 'A',
        'specify distinct --candidate and --match arms')
    req('A' in controls and set(controls) <= set(arms) and len(controls) == len(set(controls))
        and not {candidate, 'N'}.intersection(controls), 'controls must include A and exclude neural arms')
    parents = sorted({g['A', 1]['parent'] for g in data.values()})
    print('Fixed development. Candidate', candidate, 'match', match, 'nonlearning controls', *controls)
    print('Score in seconds, pass means summed over events. Proof counts refer to individual attempts.')
    print('group events', *arms, 'save_A_% save_match_% best_control best_minus_AI_s majority_margin_s lost gained')

    def line(label, groups, passes=BOTH):
        if not groups:
            print(label, '0 unavailable')
            return None
        s = aggregate(groups, arms, passes)
        ai = s[candidate]
        best = min(controls, key=lambda m: s[m]['score'])
        gain = s['A']['score']-ai['score']
        delta = s[best]['score']-ai['score']
        margin = delta-.5*gain
        def save(m):
            den = s[m]['score']
            return f"{100*(1-ai['score']/den):.3f}" if den else 'NA'
        print(label, len(groups), *(f"{s[m]['score']:.6f}" for m in arms),
              save('A'), save(match), best, f'{delta:.6f}', f'{margin:.6f}', ai['lost'], ai['gained'])
        return s, gain, margin

    rows = list(data.values())
    total, gain, margin = line('all', rows)
    for j in BOTH:
        line('pass'+str(j), rows, (j,))
    for large in (False, True):
        line('n>=30' if large else 'n<30', [g for g in rows if (int(g['A', 1]['n']) >= 30) == large])
    for p in parents:
        line(p, [g for g in rows if g['A', 1]['parent'] == p])
    if len(parents) > 1:
        for p in parents:
            line('omit_'+p, [g for g in rows if g['A', 1]['parent'] != p])
    print('Uncapped component seconds (overlap possible). arm', *TIMERS, 'proofs lost gained')
    for m, r in total.items():
        print(m, *(f'{r[t]:.6f}' for t in TIMERS), f"{r['proofs']}/{2*len(rows)}", r['lost'], r['gained'])
    for key, g in data.items():
        for j in BOTH:
            if any(g[m, j]['status'] != 'Optimal' for m in arms):
                print('unproved pair', key, j, *(m+'='+g[m, j]['status'] for m in arms))
    print('Development checks only. saved >=20%', gain > 0 and gain >= .2*total['A']['score'],
          'AI share >=50%', gain > 0 and margin >= 0, 'no lost proofs', not total[candidate]['lost'])


def self_test():
    p = HERE.parents[2]/'build/hp26'
    req(old.f.sha(p/'runs/pre16/trials.csv') == 'fa2df3c525a5174d32ab68309ffc19c7adbd7891985e052aff2718ac1f5ae0b4',
        'pre16 trial bytes changed')
    groups, arms = read(['pre16'], p)
    s = aggregate(groups.values(), arms)
    expected = old.f.read(p/'runs/pre16/paired.json')['all']
    req(len(groups) == 12 and sum(int(g['A', 1]['n']) >= 30 for g in groups.values()) == 5, 'fixture size')
    for m in arms:
        for field in ('score', *TIMERS):
            old.f.close(s[m][field], expected[m][field], 1.e-7)
        req(s[m]['proofs'] == 24 and not (s[m]['lost'] or s[m]['gained']), 'fixture proofs')
    report(groups, arms, 'guide', 'ref', ['A', 'P', 'R', 'plan', 'ref'])
    print('PASS pre16. Read-only check of 12 states x 7 arms x 2 passes.')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('runs', nargs='*')
    cli.add_argument('--candidate')
    cli.add_argument('--match')
    cli.add_argument('--controls', nargs='+', help='fixed nonlearning arms including A')
    cli.add_argument('--self-test', action='store_true')
    a = cli.parse_args()
    if a.self_test:
        if a.runs or a.candidate or a.match or a.controls:
            cli.error('--self-test takes no other arguments')
        self_test()
    else:
        if not a.runs or not a.candidate or not a.match or not a.controls:
            cli.error('specify runs, --candidate, --match and --controls')
        report(*read(a.runs), a.candidate, a.match, a.controls)
