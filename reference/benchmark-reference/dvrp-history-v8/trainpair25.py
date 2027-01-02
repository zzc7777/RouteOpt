"""Collect paired solver costs on the 505 locked training snapshots only.

  python -B trainpair25.py plan --name timing01 --methods A N0b4p4TE_grow2 N0b4p4T_grow2
  python -B trainpair25.py run --name timing01 --methods A N0b4p4TE_grow2 N0b4p4T_grow2
  python -B trainpair25.py verify --name timing01

Optional --passes 2 reverses block and method order. --pack is a target.
--subset stress restricts to six post-hoc challenge cases from the fit set:
three largest gains and three largest losses of N5b4p4T_miss1 in extend2.
Use for mechanism debugging only. --subset inner includes all 184 internal
model selection inputs. Neither subset is eligible for a speed claim.
Join trials.csv on (block, pass_id). score is min(bp+copy,45) if optimal
and 45 otherwise. The teacher and existing policies use these same training
parents. Neither fit nor inner is independent test evidence.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import sys
import time

sys.dont_write_bytecode = True
from build25 import HERE, OUT, f, pr, guard
import train25 as train
import run25 as run

req = pr.req
EXAMPLES = '506a4c4181eecc761cd69337ff3a1b2b2f9b3ffc28fca87dc707cd368faf3a33'


def population():
    rows = train.prior.sources(dual=True)
    examples = [[a, k, f.sha(p), x, teacher] for a, k, p, _, x, teacher in rows]
    req(f.digest(f.encoded(examples)) == EXAMPLES, 'changed teacher inputs or labels')
    states, snapshots = {}, {}
    # pr.snapshot reads WORK/inputs. Redirect only the reader, never a job.
    saved = pr.WORK
    try:
        pr.WORK = train.prior.LAB
        for a, k, sha, _, _ in examples:
            req(pr.SPLIT[a] == 'train' and k.startswith(a+'_') and k not in states, 'training only')
            z = dict(parent=a, stage=int(k.rsplit('_', 1)[1]), sha=sha,
                     split='inner' if a in train.INNER else 'fit')
            path, state = pr.snapshot(k, z)
            req(path.resolve() == path and path.parent == train.prior.LAB/'inputs', 'changed input root')
            states[k], snapshots[k] = z, (path, state)
    finally:
        pr.WORK = saved
    parents = {z['parent']:z['split'] for z in states.values()}
    req(Counter(parents.values()) == {'fit':17, 'inner':6} and
        Counter(z['split'] for z in states.values()) == {'fit':321, 'inner':184}, 'changed partition')
    return states, snapshots


def subset(states, name):
    if name == 'full':
        return states
    if name == 'inner':
        part = {k: t for k, t in states.items() if t['split'] == 'inner'}
        req(len(part) == 184, 'wrong inner population')
        return part
    req(name == 'stress', 'unexpected diagnostic profile')
    keys = ['c204_f10_1', 'c202_r01_1', 'c202_r01_2', 'c104_m20_1', 'c202_r01_3', 'rc202_r01_2']
    req(all(states[k]['split']=='fit' for k in keys), 'only fitting data for stress')
    return {k: states[k] for k in keys}


def design(states, methods, pack, passes, saved=None):
    req(methods and methods[0] == 'A' and len(set(methods)) == len(methods) >= 2, 'start with A')
    arms = {m:run.flags(m) for m in methods}
    req(len({f.encoded(v) for v in arms.values()}) == len(arms), 'equivalent arm flags')
    for env in arms.values():
        if 'HP_MODEL25' in env:
            fit = f.read(Path(env['HP_MODEL25']).parent/'fit.json')
            req(fit['teacher_index'] == train.prior.PIN and fit['manifest']['inputs'] == EXAMPLES
                and fit['inner'] == sorted(train.INNER), 'wrong model population')
    keys = list(states)
    n = len(keys)
    batches = max((n+23)//24, min(n//16, round(n/pack)))
    schedule = []
    for i in range(batches):
        j = i % len(methods)
        schedule.append([1, keys[i*n//batches:(i+1)*n//batches], methods[j:]+methods[:j]])
    if passes == 2:
        schedule += [[2, ks[::-1], order[::-1]] for _, ks, order in schedule[::-1]]
    if saved is None:
        hashes = run.fingerprint(arms)
        for p in (HERE/'trainpair25.py', HERE/'train25.py', Path(train.prior.__file__), pr.V1/'parents.csv'):
            hashes[str(p)] = f.sha(p)
    else:
        hashes = saved['hashes']
    req(f.LIMIT == 45 and pr.PARAMS[-2:] == ['--stage-seconds', '45'], 'changed clock')
    return dict(kind='training_pairs', trace=False, independent_test=False, teacher=train.prior.PIN,
                examples=EXAMPLES, limit=f.LIMIT, args=pr.PARAMS, pack=pack, passes=passes,
                states=states, arms=arms, schedule=schedule, hashes=hashes)


def fixed(home, spec, snapshots, verify):
    """Same packed replay, counters, objective checks and receipts as run25.fixed."""
    sig = f.sha(home/'plan.json')
    results, refs = [], defaultdict(dict)
    counters = f.rows(home/'trials.csv')[0] if verify else run.E
    next_check = 0.
    for i, (p, keys, order) in enumerate(spec['schedule']):
        blocks = [snapshots[k][0].read_bytes() for k in keys]
        req(all(f.digest(b) == spec['states'][k]['sha'] for k, b in zip(keys, blocks)), 'changed block')
        path = home/'packs'/f'{i}.dat'
        f.publish(path, b''.join(b.rstrip()+b'\n' for b in blocks), verify)
        for m in order:
            env = dict(spec['arms'][m], HP_PACK25=str(len(keys)))
            dest = home/f'p{p}'/f'b{i}'/m
            req(dest.resolve() == dest, 'redirected job')
            if not verify and not (dest/'receipt.json').is_file():
                req(not dest.exists() or not any(dest.iterdir()), 'inspect interrupted job '+str(dest))
                if time.monotonic() >= next_check:
                    pr.available()
                    req(all(f.sha(v) == h for v, h in spec['hashes'].items()), 'changed program')
                    next_check = time.monotonic()+4
            folder, rows, _ = pr.trial(dest, [p, keys, m], sig, path, env, 'replay', verify)
            edits = run.method_check(folder, env, rows)
            for k, z, e in zip(keys, rows, edits, strict=True):
                item = spec['states'][k]
                score = f.inspect(z, snapshots[k][1], env['HP_METHOD'], refs[k])
                req(z['chosen'] == env['HP_METHOD'] and int(z['fresh']) == 1, 'wrong replay')
                t = dict(pass_id=p, block=k, parent=item['parent'], arm=m, stage=z['stage'],
                         status=z['status'], input_sha=item['sha'], score=score, split=item['split'])
                t.update({j:z[j] for j in run.Z})
                t.update({j:e[j] if e else 0 for j in run.E if j in counters})
                results.append(t)
        if not verify:
            print(i+1, '/', len(spec['schedule']), 'packs', len(results), 'trials', flush=True)
    req(len(results) == len(spec['states'])*len(spec['arms'])*spec['passes'], 'incomplete pairs')
    if not verify:
        req(all(f.sha(v) == h for v, h in spec['hashes'].items()), 'changed program')
    f.publish(home/'trials.csv', f.table(results), verify)
    f.publish(home/'summary.json', f.encoded(run.summarize(results, spec['arms'])), verify)


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument('action', choices=('plan', 'run', 'verify'))
    cli.add_argument('--name', required=True)
    cli.add_argument('--methods', nargs='+')
    cli.add_argument('--subset', choices=('full','stress','inner'))
    cli.add_argument('--pack', type=int, choices=range(16, 25))
    cli.add_argument('--passes', type=int, choices=(1, 2))
    a = cli.parse_args()
    home = OUT/'training_pairs'/pr.checked(a.name)
    req(home.resolve() == home, 'unexpected result path')
    verify = a.action == 'verify'
    saved = f.read(home/'plan.json') if verify else None
    if not verify and not a.methods:
        cli.error('plan and run require --methods A ...')
    if a.action == 'run':
        guard()
    states, snapshots = population()
    profile = a.subset or (saved or {}).get('subset','full')
    states = subset(states,profile)
    spec = design(states, a.methods or list(saved['arms']), a.pack or (saved['pack'] if saved else 20),
                  a.passes or (saved['passes'] if saved else 1), saved)
    if profile != 'full':
        spec.update(subset=profile, kind='training_diagnostic')
    raw = f.encoded(spec)
    print('Training only.', profile, len(states), 'states. No independent test.')
    print(len(spec['schedule']), 'packs x', *spec['arms'], 'plan', f.digest(raw), flush=True)
    if (home/'plan.json').exists() or verify:
        f.publish(home/'plan.json', raw, True)
    if a.action == 'plan':
        return
    if verify:
        run.archive(spec['hashes'], True)
        fixed(home, spec, snapshots, True)
    else:
        with f.exclusive(OUT):
            home.mkdir(parents=True, exist_ok=True)
            with f.exclusive(home):
                run.archive(spec['hashes'], False)
                f.publish(home/'plan.json', raw)
                fixed(home, spec, snapshots, False)
    print('Verified training pairs', home/'trials.csv')


if __name__ == '__main__':
    main()
