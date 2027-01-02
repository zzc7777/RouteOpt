"""Offline training oracle for order-preserving edits of feasible old columns.

Run this file to compare with exhaustive subset and gap enumeration.
No online calls, archives, or solver dependencies.
"""
import numpy as np
from numba import njit

EPS = 1.e-8


@njit
def _push(front, label):
    # Same end, same admission status, same remaining old positions.
    # Earlier can wait, lighter leaves capacity, and every suffix has
    # identical incremental cost. Never compare different last vertices.
    t, w, r, lo, hi = label
    j = 0
    while j < len(front):
        u, z, s, _, _ = front[j]
        if u <= t and z <= w and s <= r:
            return
        if t <= u and w <= z and r <= s:
            front[j] = front[-1]
            front.pop()
        else:
            j += 1
    front.append(label)


@njit
def _extend(src, dst, length, c, pos, admitted, best, cap, v, d, y, first=False):
    # pos=-1 denotes x. Two bit sets encode up to 100 old visits.
    bit = np.uint64(1) << np.uint64(pos & 63)
    low = bit if 0 <= pos < 64 else np.uint64(0)
    high = bit if pos >= 64 else np.uint64(0)
    for t, load, cost, lo, hi in src:
        w = load + v[c, 2]
        service = max(t + length, v[c, 3])
        if w > cap + EPS or service > v[c, 4] + EPS:
            continue
        leave = service + v[c, 5]
        r = cost + length - y[c]
        a, b = lo | low, hi | high
        # Check completion before dominance. A cheaper singleton cannot
        # return yet, but can safely dominate for all nonempty suffixes.
        # A failed direct return does not preclude a nonmetric extension.
        if not first and leave + d[c, 0] <= v[0, 4] + EPS:
            value = r + d[c, 0]
            if value < best[0]:
                best = value, a, b, admitted
        _push(dst, (leave, w, r, a, b))
    return best


@njit
def teach(seq, off, orig, x, v, o, d, leg, y):
    """Return uint8 keep bits by old occurrence and take-x bits by route.

    Input layout follows counter27.frame. Every route has a fixed valid
    start and 2..100 distinct old customers. Minimize reduced cost even
    if positive. Require two visits, at least one old. Ties may use any
    minimizer. A missing legal completion is an input error.
    """
    n, h = len(v), len(o)
    if (not 0 < x < n or len(y) != n + h or len(off) != len(orig) + 1
            or off[0] != 0 or off[-1] != len(seq) or v.shape[1] < 6
            or o.shape[1] < 4 or d.shape != (n, n) or leg.shape != (h, n)):
        raise ValueError('invalid order teacher input dimensions')
    keep = np.zeros(len(seq), np.uint8)
    take = np.zeros(len(orig), np.uint8)
    seen = np.full(n, -1, np.int64)
    zero = np.uint64(0)
    for p in range(len(orig)):
        left, right, k = off[p], off[p+1], orig[p]
        m = right - left
        if not (0 <= k < h and 2 <= m <= 100 and 0 <= left < right <= len(seq)):
            raise ValueError('invalid origin or old order size')
        q = seq[left:right]
        start = (o[k, 2], 0., -y[n+k], zero, zero)
        cap = o[k, 3]
        best = (np.inf, zero, zero, 0)
        # Each old position has two fronts, before and after taking x.
        # The last front ends at x and accumulates only earlier gaps.
        f = [[start for _ in range(0)] for _ in range(2*m+1)]
        root = [start]
        best = _extend(root, f[-1], leg[k, x], x, -1, 1, best, cap, v, d, y, True)
        for i in range(m):
            c = q[i]
            if not 0 < c < n or c == x or seen[c] == p:
                raise ValueError('invalid old visit')
            seen[c] = p
            plain, added = f[2*i], f[2*i+1]
            best = _extend(root, plain, leg[k, c], c, i, 0, best, cap, v, d, y, True)
            best = _extend(f[-1], added, d[x, c], c, i, 1, best, cap, v, d, y)
            for j in range(i):
                step = d[q[j], c]
                best = _extend(f[2*j], plain, step, c, i, 0, best, cap, v, d, y)
                best = _extend(f[2*j+1], added, step, c, i, 1, best, cap, v, d, y)
            best = _extend(plain, f[-1], d[c, x], x, -1, 1, best, cap, v, d, y)
        if not np.isfinite(best[0]):
            raise ValueError('no legal completion at fixed origin')
        for i in range(m):
            mask = best[1] if i < 64 else best[2]
            keep[left+i] = (mask >> np.uint64(i & 63)) & np.uint64(1)
        take[p] = best[3]
    return keep, take


def _check(q, k, x, v, o, d, leg, y):
    """Independent backward time check, enumerating every subset and gap."""
    def score(tour):
        if len(tour) < 2 or sum(v[c, 2] for c in tour) > o[k, 3] + EPS:
            return np.inf
        deadline, nxt, rc = v[0, 4], 0, -y[len(v)+k]
        for c in reversed(tour):
            deadline = min(v[c, 4], deadline - d[c, nxt] - v[c, 5])
            if v[c, 3] > deadline + EPS:
                return np.inf
            rc += d[c, nxt] - y[c]
            nxt = c
        if o[k, 2] + leg[k, nxt] > deadline + EPS:
            return np.inf
        return rc + leg[k, nxt]

    def value(old, admit):
        if not admit:
            return score(old)
        return min(score(old[:j] + [x] + old[j:]) for j in range(len(old)+1))

    seq = np.array(q, np.int64)
    keep, take = teach(seq, np.array([0, len(q)], np.int64), np.array([k], np.int64),
                       x, v, o, d, leg, y)
    assert keep.dtype == take.dtype == np.uint8 and keep.sum() and keep.max() == 1
    result = value(list(seq[keep != 0]), take[0])
    oracle = min(value([c for j, c in enumerate(q) if mask & (1 << j)], b)
                 for mask in range(1, 1 << len(q)) for b in (0, 1))
    assert abs(result - oracle) < EPS, (q, k, result, oracle)
    return result


def _selftest():
    # Direct return from 1 fails. Singleton 2 dominates the only legal
    # completion [1,2] on every resource. Its reduced cost is positive.
    v = np.zeros((4, 6))
    v[:, 4] = 3.
    v[3, 2] = 1.
    d = np.ones((4, 4))
    d[1, 0] = 9.
    assert _check([1, 2], 0, 3, v, np.zeros((1, 4)), d,
                  np.ones((1, 4)), np.zeros(5)) == 3.
    rng = np.random.default_rng(2801)
    for trial in range(180):
        m, k = 2 + trial % 6, trial % 3
        n, x = m+2, 1 + trial % (m+1)
        q = list(rng.permutation([c for c in range(1, n) if c != x]))
        v = np.zeros((n, 6))
        v[:, 2] = rng.integers(1, 8, n)
        v[:, 3] = rng.integers(0, 30, n)
        v[:, 5] = rng.integers(0, 5, n)
        d = rng.integers(0, 200, (n, n)) / 10.
        leg = rng.integers(0, 200, (3, n)) / 10.
        o = np.zeros((3, 4))
        o[k, 2] = rng.integers(0, 10)
        o[k, 3] = v[q, 2].sum() + rng.integers(0, 7)
        t = o[k, 2] + leg[k, q[0]]
        for j, c in enumerate(q):
            t = max(v[c, 3], t + (d[q[j-1], c] if j else 0.))
            v[c, 4] = t + rng.integers(0, 18)
            t += v[c, 5]
        v[0, 4] = t + d[q[-1], 0] + rng.integers(0, 10)
        v[x, 4] = v[x, 3] + rng.integers(1, 80)
        _check(q, k, x, v, o, d, leg, rng.uniform(-15., 45., n+3))

    # Batch, order lengths 2 and 100, both sides of the bit-63 boundary.
    seq = np.array([1, 2, *range(1, 101)], np.int64)
    v = np.zeros((102, 6))
    y = np.ones(104)
    y[[3, 63, 66, 99]] = -1.
    keep, take = teach(seq, np.array([0, 2, 102], np.int64), np.array([0, 1], np.int64),
                       101, v, np.zeros((2, 4)), np.zeros((102, 102)), np.zeros((2, 102)), y)
    assert np.array_equal(keep, y[seq] > 0) and take.tolist() == [1, 1]
    print('Passed 181 exhaustive checks and a two-origin 2/100-visit batch.')


if __name__ == '__main__':
    _selftest()
