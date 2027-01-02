"""No solver, files, traces, GPU, or training required."""
import io
import numpy as np
import event_data28 as data


def check_export():
    # Two distinct parents project to the same visits. The high negative
    # old price of 10 changes the best retention compared with clipping.
    class Input:
        def read_text(self, encoding):
            return """1 0 0 0 0 20 3 0 1 1 2 2 0 -1
10 1 0 1 0 20 0
20 3 0 1 0 20 0
30 1 0 1 0 20 0
0 -1 0 0 0 2
0 2 10 20
0 1 0 2 10 20
10 -20
20 0
10 20
"""
    rows = list(data.banks(io.StringIO("1 0 0 10.20\n1 1 0 10.20\n3 0 0 10.20\n"), 4))
    assert [i for i, _ in rows] == [1, 3]
    batch = data.prepare(Input(), 30, rows[0][1], 600)
    stream = io.BytesIO()
    np.savez(stream, **batch)
    stream.seek(0)
    with np.load(stream, allow_pickle=False) as g:
        assert g['parent'].tolist() == [0, 1] and g['source_index'].tolist() == [0, 1]
        assert g['start'].tolist() == [0, 0] and g['off'].tolist() == [0, 3, 6]
        assert g['z'].shape == (1, 6, 36) and g['z'].dtype == np.float32
        old = g['seq'] != 3
        assert g['pure'][0, old].tolist() == [0, 1, 0, 1]
        assert g['smooth'][0, old].tolist() == [1, 0, 1, 0]
        assert np.allclose(g['z'][0, ~old, 12], 2./3.)
        assert np.allclose(g['z'][0, ~old, 13], 0.)
        assert np.array_equal(g['z'][0, :, 17] == 1., ~old)
    assert np.array_equal(data.sample(8, 0), np.arange(8))
    assert np.array_equal(data.sample(13, 4), [0, 4, 8, 12])
    idx = data.sample(1201, 600)
    assert len(idx) == 600 and idx[0] == 0 and idx[-1] == 1200 and (np.diff(idx) > 0).all()


def brute(q, k, x, v, o, d, leg):
    """Backward check of every subset with mandatory x in every gap."""
    valid = {}
    for mask in range(1, 1 << len(q)):
        kept = tuple(c for j, c in enumerate(q) if mask & (1 << j))
        if sum(v[c, 2] for c in (*kept, x)) > o[k, 3] + 1.e-8:
            continue
        for j in range(len(kept)+1):
            route = (*kept[:j], x, *kept[j:])
            t, nxt, cost = v[0, 4], 0, 0.
            for u in reversed(route):
                t = min(v[u, 4], t - d[u, nxt] - v[u, 5])
                if t < v[u, 3] - 1.e-8:
                    break
                cost += d[u, nxt]
                nxt = u
            else:
                if o[k, 2] + leg[k, nxt] <= t + 1.e-8:
                    valid[kept] = min(valid.get(kept, np.inf), cost + leg[k, nxt])
    return valid


def check_labels():
    rng = np.random.default_rng(285)
    feasible = fallback = 0
    for trial in range(90):
        m, k = 2 + trial % 6, trial % 2
        n, x = m+2, 1 + trial % (m+1)
        seq = rng.permutation([i for i in range(1, n) if i != x]).astype(np.int64)
        off = np.array([0, m], np.int64)
        orig = np.array([k], np.int64)
        v = np.zeros((n, 6))
        v[:, 2] = rng.integers(1, 5, n)
        v[:, 3] = rng.integers(0, 20, n)
        v[:, 5] = rng.integers(0, 3, n)
        o = np.zeros((2, 4))
        o[k, 2] = rng.integers(0, 6)
        o[k, 3] = v[seq, 2].sum() + rng.integers(0, 4)
        d = rng.integers(0, 120, (n, n)) / 10.
        np.fill_diagonal(d, 0.)
        leg = np.stack([d[0], rng.integers(0, 120, n) / 10.])
        t = o[k, 2]
        for j, c in enumerate(seq):
            t += leg[k, c] if not j else d[seq[j-1], c]
            t = max(t, v[c, 3])
            v[c, 4] = t + rng.integers(0, 5)
            t += v[c, 5]
        v[0, 4] = t + d[seq[-1], 0] + rng.integers(0, 12)
        v[x, 4] = v[x, 3] + rng.integers(1, 50)
        if trial % 5 == 0:
            v[x, 2] = o[k, 3] + 1.
        prev = rng.uniform(-100., 140., n)
        prev[[0, x]] = 0.
        out = data.graph((seq, off, orig, x, d, leg, prev), v, o)
        valid = brute(seq, k, x, v, o, d, leg)
        assert bool(out['feasible_x'][0]) == bool(valid)
        feasible += bool(valid)
        fallback += not valid
        for target, price in [('pure', prev), ('smooth', np.clip(prev, 0., d[0]+d[:, 0]))]:
            mark = out[target][0]
            assert mark.dtype == np.uint8 and mark[out['seq'] == x].tolist() == [1]
            kept = tuple(seq[mark[out['seq'] != x] == 1])
            if not valid:
                assert kept == tuple(seq)
                continue
            def cost(q):
                return valid[q] + sum(price[c] for c in seq if c not in q)
            assert kept in valid and abs(cost(kept) - min(map(cost, valid))) < 1.e-7
    assert feasible and fallback
    print('Passed export, duplicated projections, sampling and both labels:',
          feasible, 'admissible,', fallback, 'fallback.')


if __name__ == '__main__':
    check_export()
    check_labels()
