"""Daily follow-up to price_control. Three known development parents only."""
from pathlib import Path
import argparse
import price_control as probe
import day

pr, f = probe.pr, probe.f
TAG = 'triple_price'
SLOTS = ['A', 'FG', 'QF8R', 'Q12R', 'Q12R2', 'Q12X', 'Q12N']
SWAP = {'FG': 'Q12CN', 'Q12R': 'Q12CR', 'Q12R2': 'Q12CR2', 'Q12X': 'Q12CX'}


def prepare():
    # Use the separate executable and check its source / weights just as in day.py.
    pr.BUILD = probe.BASE
    pr.EXE = probe.EXE
    pr.DLL = pr.EXE.with_name('cplex2210.dll')
    pr.render = probe.render
    pr.guard()
    plan = day.design(['c107', 'r109', 'rc107'], 7, SLOTS, 1, 122916)
    # Preserve the first comparison's rotated order for the three repeated arms.
    lookup = pr.arms()
    flags = probe.methods({m: lookup[m] for m in probe.stages.frame('stress23')['methods']})
    plan['arms'] = {name: dict(flags[name], HP_DAY20='1')
                    for name in (SWAP.get(m, m) for m in SLOTS)}
    plan['schedule'] = [[r, k, SWAP.get(m, m)] for r, k, m in plan['schedule']]
    plan.update(ablation=f.sha(Path(__file__)), selection=f.sha(Path(probe.__file__)))
    probe.check(len(plan['arms']) == 7 and len(plan['schedule']) == 21, 'incomplete daily control')
    for k in SWAP.values():
        ref = lookup[k.replace('Q12C', 'Q12')]
        probe.check(plan['arms'][k] == dict(ref, HP_PACK22='rc', HP_DAY20='1'), 'arm mismatch')
    return plan


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('mode', choices=['run', 'verify'])
    day.execute(TAG, prepare(), cli.parse_args().mode == 'verify')
