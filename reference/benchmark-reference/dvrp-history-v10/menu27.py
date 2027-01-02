"""Offline price-independent edit menu for one projected event at a time."""
import counter27
import numpy as np
from numba import njit
from scipy.sparse import csr_matrix


@njit
def _scripts(body, offsets, preferred, x, v, o, d, a):
    # Allocate blocks only for feasible rows. Replaying every gap just to size
    # the arrays is expensive, and the worst-case rectangular bound is loose.
    block = 4096
    specs = [np.empty((block, 5), np.int32)]
    costs = [np.empty(block, np.float64)]
    temp = np.empty(len(v), np.int64)
    n = nnz = 0
    for p in range(len(preferred)):
        q = body[offsets[p]:offsets[p+1]]
        m = len(q)
        for size in range(m):
            for i in range(m-size+1 if size else 1):
                temp[:i] = q[:i]
                temp[i:m-size] = q[i+size:]
                old = temp[:m-size]
                for take in (0, 1):
                    if len(old)+take < 2:
                        continue
                    first, second, lengths = counter27.realize(
                        old, x if take else -1, preferred[p], v, o, d, a)
                    for k in (first, second):
                        if k < 0:
                            continue
                        pos = n % block
                        if n and not pos:
                            specs.append(np.empty((block, 5), np.int32))
                            costs.append(np.empty(block, np.float64))
                        row = specs[-1][pos]
                        row[0] = p
                        row[1] = 2*int(size > 0)+take
                        row[2] = i if size else -1
                        row[3] = i+size-1 if size else -1
                        row[4] = k
                        costs[-1][pos] = lengths[k]
                        n += 1
                        nnz += len(old)+take+int(k != 0)
    spec = np.empty((n, 5), np.int32)
    cost = np.empty(n, np.float64)
    for b in range(len(specs)):
        start = b*block
        count = min(n-start, block)
        spec[start:start+count] = specs[b][:count]
        cost[start:start+count] = costs[b][:count]
    return spec, cost, nnz


@njit
def _coverage(spec, body, offsets, x, ncust, nnz):
    indptr = np.empty(len(spec)+1, np.int32)
    indices = np.empty(nnz, np.int32)
    indptr[0] = pos = 0
    for j in range(len(spec)):
        p, op, lo, hi, k = spec[j]
        q = body[offsets[p]:offsets[p+1]]
        for h in range(len(q)):
            if not lo <= h <= hi:
                indices[pos] = q[h]-1
                pos += 1
        if op % 2:
            indices[pos] = x-1
            pos += 1
        if k:
            indices[pos] = ncust+k-1
            pos += 1
        indptr[j+1] = pos
    if pos != nnz:
        raise ValueError('coverage size mismatch')
    return indices, indptr


def enumerate_edits(params):
    """Return (spec, cost, A) from counter27.frame(...)[0], before deduplication.

    Each spec row holds the zero-based parent position, op, inclusive cut
    bounds (-1,-1 for no cut) and index into sorted(starts). Each action
    keeps at most two feasible starts as in apply27; cost minimizes over gaps
    for that start. Matrix columns follow credit26.rowids: sorted customers,
    then external vehicles by increasing ID. No depot or depot-start column.
    """
    body, offsets, preferred, x, v, o, d, a, _, _ = params
    spec, cost, nnz = _scripts(body, offsets, preferred, x, v, o, d, a)
    if nnz > np.iinfo(np.int32).max:
        raise OverflowError('single-event CSR exceeds int32 indexing')
    indices, indptr = _coverage(spec, body, offsets, x, len(v)-1, nnz)
    matrix = csr_matrix((np.ones(nnz, dtype=np.float64), indices, indptr),
                        shape=(len(cost), len(v)+len(o)-2), copy=False)
    matrix.sort_indices()
    return spec, cost, matrix
