"""Prepare one graph per event for visits that cannot accommodate x at the
current feasible start of the old order. Keep the anchored preservation target.
"""
import argparse
from types import FunctionType

import numpy as np
from numba import njit

from common28 import OUT, f, req, setup, source
from counter27 import realize
import anchor_build28 as build
import blocked_data28 as prior


@njit
def blocked(seq, off, orig, x, v, o, d, leg):
    # Enumerate all possible insertion positions independently of the C++ code.
    result = np.empty(len(orig), np.bool_)
    for p, k in enumerate(orig):
        _, _, distances = realize(seq[off[p]:off[p+1]], x, k, v, o, d, leg)
        result[p] = not np.isfinite(distances[k])
    return result


def identity(base, alt):
    meta = prior.identity(base, alt)
    meta['scripts'].update(source(['anchor_data28.py', 'anchor_build28.py', 'delta_build28.py']))
    meta['program'] = f.sha(build.PROGRAM)
    meta['restrict'] = 'current feasible old start'
    return meta


def restrict(a, b, path, fresh, bank):
    sub = FunctionType(prior.restrict.__code__, dict(vars(prior), blocked=blocked))
    data = sub(a, b, path, fresh, bank)
    # On this start the maximal-retention label must keep everyone exactly
    # when the unmodified order accepts x. Failed insertions are abstentions.
    first = np.add.reduceat((b['pure'][0] == 0).astype(int), b['off'][:-1])
    ix = np.flatnonzero((a['feasible_x'] == 0) | (first > 0))
    req(np.array_equal(ix, data['source_index'] if data else []),
        'unexpected discrepancy with preservation oracle')
    return data


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    args = cli.parse_args()
    setup()
    with f.exclusive(OUT):
        fn = prior.generate
        env = dict(vars(prior), build=build, restrict=restrict, identity=identity)
        FunctionType(fn.__code__, env)(args.name)
