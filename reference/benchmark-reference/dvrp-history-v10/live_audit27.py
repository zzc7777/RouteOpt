"""Replay a live heuristic's archived candidate order through v8's audit.

The global bank is unique by (vehicle, ordered route). Only the startup
prefix can contribute to the initial RMP and basis. At each price, the
recorded indices give the exact pre-filter order; old live-only entries
need not reappear. Neural scores and chosen edits are verified separately.
"""
import csv
import sys
from types import FunctionType

sys.dont_write_bytecode = True
from common27 import OUT, f, req, storage
import test25


def key(row):
    return int(row['start']), tuple(map(int, row['seq'].split('.')))


def orders(events, pairs, n, bank, active):
    """Validate round membership, startup fallback, and the append-only bank."""
    size = len(bank)
    req(0 <= n <= size and events == sorted(set(events)), 'invalid live rounds or bank')
    groups = {rd: [] for rd in events}
    previous = -1
    for rd, idx in pairs:
        req(rd in groups and rd >= previous and 0 <= idx < size, 'unknown round or live index')
        groups[rd].append(idx)
        previous = rd
    initial = set(range(n))
    known = n
    req(active.keys() <= groups.keys(), 'live action outside pricing calls')
    for rd, row in groups.items():
        seen = set(row)
        req(len(seen) == len(row) and initial <= seen, 'duplicate index or missing startup entry')
        live = active.get(rd, set())
        req({key(bank[i]) for i in row[:len(live)]} == live and
            row[len(live):] == [i for i in range(n) if key(bank[i]) not in live],
            'wrong live priority set or startup fallback')
        # The neural order within a round may differ from discovery order.
        fresh = {i for i in seen if i >= known}
        req(fresh == set(range(known, known+len(fresh))), 'hole in append-only bank')
        known += len(fresh)
    req(known == size, 'unseen live variant')
    return list(groups.values())


class PerRound:
    """v8 batch_trace asks for exactly one iterator on each native call."""
    def __init__(self, bank, groups):
        self.bank = bank
        self.groups = groups
        self.used = 0

    def __iter__(self):
        req(self.used < len(self.groups), 'too many price scans')
        ids = self.groups[self.used]
        self.used += 1
        return (self.bank[i] for i in ids)


def replay(path, folder, t, pairs, startup, active):
    req(int(t['inline']) == 1 and not any(int(t.get(k, 0)) for k in
        ('gain', 'pick', 'sets', 'derived', 'joined', 'family_size', 'plan_drop')),
        'not an isolated live heuristic')
    events = [int(z['round']) for z in f.rows(folder/'inloop25.csv')]
    n = len(startup)
    checked = []

    def batch(root, expected, keys, logged, starts, cust):
        req(len(logged) == int(t['kept']) == int(t['variants']) and
            all(z['stage'] == t['stage'] for z in logged), 'wrong live bank size or stage')
        req({key(row) for row in logged[:n]} == startup, 'startup prefix disagrees with edits')
        view = PerRound(logged, orders(events, pairs, n, logged, active))
        test25.batch_trace(root, expected, keys, view, starts, cust)
        req(view.used == len(events), 'incomplete price scans')
        checked.append(True)

    def basis(root, expected, initial, logged, starts, cust, depot, positive=None):
        return test25.basis_trace(root, expected, initial, logged[:n], starts, cust, depot, positive)

    # Give just this call a private namespace. No changes to v8 module globals
    # or archived files, and repeated static audits keep their normal behavior.
    original = test25.audit
    local = dict(original.__globals__, batch_trace=batch, basis_trace=basis)
    FunctionType(original.__code__, local)(path, folder, t)
    req(checked == [True], 'v8 pricing check did not run exactly once')
    # v8 checks negativity and sequence. Also bind the logged price of each
    # returned visit and vehicle to the snapshot used to reconstruct the offer.
    y = {(int(r['round']), int(r['row'])): float(r['dual'])
         for r in f.rows(folder/'loopprices25.csv')}
    for r in f.rows(folder/'offered25.csv'):
        rd = int(r['round'])
        k, seq = key(r)
        f.close(y[rd, -k] if k else 0., r['vehicle'])
        for i, v in zip(seq, r['prices'].split('|'), strict=True):
            f.close(y[rd, i], v)


def audit(path, folder, t):
    startup = {key(r) for r in f.rows(folder/'actions27.csv')}
    active = {}
    for row in f.rows(folder/'live_actions27.csv'):
        active.setdefault(int(row['round']), set()).add(key(row))
    with (folder/'live_order27.csv').open(encoding='ascii', newline='') as stream:
        reader = csv.reader(stream, strict=True)
        req(next(reader, None) == ['round', 'idx'], 'wrong live_order27 header')
        pairs = [(int(rd), int(i)) for rd, i in reader]
    replay(path, folder, t, pairs, startup, active)


def self_test(name='check3'):
    """Reuse v8-compatible direct traces and inject live orders only in memory."""
    # A prior dynamic-only candidate may disappear. A startup route prioritized
    # in this round must occur once, ahead of the untouched startup suffix.
    tiny = [dict(start='0', seq=f'1.{j}') for j in range(2, 6)]
    live = {2: {key(tiny[2])}, 3: {key(tiny[1]), key(tiny[3])}}
    good = [(2, 2), (2, 0), (2, 1), (3, 1), (3, 3), (3, 0)]
    req(orders([2, 3], good, 2, tiny, live) == [[2, 0, 1], [1, 3, 0]], 'wrong live replay')
    for bad in (good[:-1], good+[(3, 0)], good+[(3, 2)], good+[(4, 0)]):
        try:
            orders([2, 3], bad, 2, tiny, live)
        except ValueError:
            continue
        raise ValueError('invalid fallback or order accepted')
    home = storage('runs', name)
    digest = f.sha(home/'plan.json')
    tested = rejected = late = 0
    for state, meta in f.read(home/'plan.json')['states'].items():
        path = OUT/'inputs'/(state+'.dat')
        root = home/'witness'/state/'direct'
        rec = f.read(root/'receipt.json')
        folder = root/rec['folder']
        req(rec['hash'] == digest and rec['code'] == 0 and rec['key'] == [state, 'direct']
            and f.sha(path) == meta['sha'] and all(f.sha(folder/k) == h for k, h in rec['raw'].items()),
            'wrong source for self-test')
        t, = f.rows(folder/'edits25.csv')
        events = [int(e['round']) for e in f.rows(folder/'inloop25.csv')]
        bank = [key(z) for z in f.rows(folder/'variants25.csv')]
        pairs = [(rd, i) for rd in events for i in range(len(bank))]
        replay(path, folder, t, pairs, {key(z) for z in f.rows(folder/'actions27.csv')}, {})
        tested += 1
        if not events or len(bank) < 2:
            continue
        # Pretend the last route appeared only on the first LP call and
        # that each round ranked the entire bank, retaining the old order.
        active = {rd: set(bank) for rd in events}
        replay(path, folder, t, pairs, set(bank[:-1]), active)
        late += 1
        sent = f.rows(folder/'offered25.csv')
        if rejected or len(sent) < 2 or sent[0]['round'] != sent[1]['round']:
            continue
        bad = list(pairs)
        i, j = (bad.index((int(z['round']), bank.index(key(z)))) for z in sent[:2])
        bad[i], bad[j] = bad[j], bad[i]
        try:
            replay(path, folder, t, bad, set(bank[:-1]), active)
        except ValueError as error:
            req(str(error) == 'unexpected integrated order', 'wrong rejection reason')
            rejected += 1
    req(rejected and late, 'no live or negative fixture')
    print('Verified archived states', tested, 'with late entries', late, 'swapped offers rejected', rejected)


if __name__ == '__main__':
    self_test()
