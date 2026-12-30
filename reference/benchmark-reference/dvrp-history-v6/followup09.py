"""Optional replication on the 587 already seen r09 development states.

Default action checks the inputs and interleaved design without calling a solver.
Run after price_control.py build. No historical test or reserved test mode.
"""
import argparse
from pathlib import Path
import price_control as probe

pr, st, f, check = probe.pr, probe.stages, probe.f, probe.check
PANEL = 'captured09'
SEED = 122916
ORDER = 'A QF8R Q12R Q12R2 Q12X Q12N Q12CR Q12CR2 Q12CX Q12CN'.split()


def design():
    pr.EXE = probe.EXE
    pr.BUILD = probe.BASE
    pr.DLL = pr.EXE.with_name('cplex2210.dll')
    pr.render = probe.render
    pr.guard()
    frozen = st.frame('stress23')
    spec = st.configuration(PANEL, list(frozen['methods']))
    modes = probe.methods(spec['arms'])
    check(set(modes) == set(ORDER), 'changed methods')
    spec['arms'] = {m: modes[m] for m in ORDER}
    spec.update(panel=PANEL, seed=SEED, passes=1, replicate=9, parents=list(pr.MAIN),
                script=f.sha(Path(__file__)), helper=f.sha(Path(probe.__file__)),
                runner=f.sha(Path(st.__file__)), replay=st.REPLAY_SHA, source=st.SOURCE['more09'])
    return spec


def inspect_frame(states, days):
    check(len(states) == len({v['sha'] for v in states.values()}) == 587, 'different state count')
    check(len(days) == 6 and {r['parent'] for r in days} == set(pr.MAIN), 'parent list')
    check(all(v['split'] == pr.SPLIT[v['parent']] == 'val' and v['parent'] in pr.MAIN
              and v['stage'] > 0 for v in states.values()), 'development positive stages only')
    for r in days:
        check(r['planned'] == 100 and r['not_reached'] == (13 if r['parent']=='rc107' else 0),
              'different cold-start coverage')
    sequence = pr.cycle(states, ORDER, SEED, 'val')
    check(len(sequence) == 5870 and set(sequence) == {(k,m) for k in states for m in ORDER},
          'incomplete comparisons')
    for j in range(0, len(sequence), len(ORDER)):
        group = sequence[j:j+len(ORDER)]
        check(len({k for k,_ in group}) == 1, 'methods must be grouped by input')
    check(len({states[k]['parent'] for k,_ in sequence[:60]}) == 6, 'unbalanced start')
    return sequence


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', choices=('check','run','verify'), nargs='?', default='check')
    cli.add_argument('--name', default='paired09')
    args = cli.parse_args()
    plan = design()
    folder = pr.WORK/'fixed'/pr.checked(args.name)
    check(folder.resolve() == folder, 'unexpected result folder')
    verify = args.action == 'verify'
    with f.exclusive(pr.WORK):
        states, days = st.recorded(PANEL, verify)
        schedule = inspect_frame(states, days)
        for k, state in states.items():
            pr.snapshot(k, state)
        print('Development only.', len(states), 'inputs,', len(schedule), 'pairs. Unreached 13.')
        print('Input order digest', f.digest(f.encoded(schedule)))
        print('Arm order', *ORDER)
        if args.action == 'check':
            print('Inputs checked. No solves started.')
            return
        folder.mkdir(parents=True, exist_ok=True)
        with f.exclusive(folder):
            f.publish(folder/'design.json', f.encoded(plan), verify)
            st.execute(folder, plan, verify)
            log = f.read(folder/'plan.json')
            check(log['schedule'] == [[1,k,m] for k,m in schedule], 'unexpected running order')


if __name__ == '__main__':
    main()
