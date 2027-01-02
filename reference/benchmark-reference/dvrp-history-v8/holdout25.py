"""Frozen v25 fixed-state comparison on the original v2/v3 GH panel.

preflight (default) only reads old lock metadata. freeze --candidate N... pins
one method, projection and its matching R... control, without accessing case files.
Only run --open-holdout can start a solver. Resume with the same command.
check validates an already opened panel from its receipts, without solves.
"""
import argparse
import hashlib
import json
import re
import time
from pathlib import Path

SCRIPT = Path(__file__).resolve()
BUILD = SCRIPT.parents[3] / 'build'
HOME = BUILD / 'hp25-evaluation/gh'
PANEL = '66dea0b416c4bf88d9703b6beca7cd3f639d7bc153142d222586aeaf85bbe258'
PROTOCOL = dict(mode='external', declaration=True, seed=180419, passes=2, limit=45,
                args=['--profile', 'aligned', '--resource-mode', 'full', '--stage-seconds', '45'])
# v7/train.py and v8/coverage25.py pin these before any edit policy is fitted.
TEACHERS = '322924334a30279a7fecd7a8eb6b3d3df4700a1dceef132163aaf8e3e4e8d467'
EXAMPLES = '506a4c4181eecc761cd69337ff3a1b2b2f9b3ffc28fca87dc707cd368faf3a33'
N_DAYS, N_STATES = 24, 1790
RECORD = {'HP_ARM10': 'A', 'HP_METHOD': 'record'}


def require(condition, msg):
    if not condition:
        raise ValueError(msg)


def metadata():
    """No legacy load_lock() here. That function opens the underlying instances."""
    cases, sources = None, {}
    for version in (18, 19):
        home = BUILD / f'hp{version}-evaluation/gh'
        require({x.name for x in home.iterdir()} == {'lock.json', 'lock.sha256'},
                'Legacy holdout contains tasks or an incomplete lock')
        raw = (home / 'lock.json').read_bytes()
        tag = hashlib.sha256(raw).hexdigest()
        require(tag == (home / 'lock.sha256').read_text('ascii').strip(), 'Changed legacy lock')
        data = json.loads(raw)
        require(all(data[k] == v for k, v in PROTOCOL.items()), 'Different external protocol')
        require(cases is None or cases == data['cases'], 'Different panels or recording order')
        cases = data['cases']
        sources[str(version)] = tag
    keys = ['parent', 'sha', 'static_id', 'layout_id', 'coordinates', 'planned']
    panel = sorted([c[k] for k in keys] for c in cases)
    encoded = (json.dumps(panel, indent=2, ensure_ascii=False, allow_nan=False) + '\n').encode()
    require(hashlib.sha256(encoded).hexdigest() == PANEL, 'Expected the original external panel')
    require(len(cases) == N_DAYS and sum(c['planned'] for c in cases) == N_STATES and
            len({c['coordinates'] for c in cases}) == 10 and
            all(len({c[k] for c in cases}) == N_DAYS for k in ('case', 'parent', 'static_id')) and
            all(not c['known_layout'] and re.fullmatch('d[0-9]+', c['case']) and
                Path(c['file']).parent == BUILD / 'hp18/gh-reserve/inputs' for c in cases),
            'Unrecognized panel metadata')
    return cases, sources


def matched(candidate, flags):
    require(re.fullmatch(r'N[0-9A-Za-z_-]+', candidate), 'Expected an N... candidate')
    rule = 'R' + candidate[1:]
    arms = {k: flags(k, trace=False, day=False) for k in ('A', rule, candidate)}
    r, n = arms[rule], arms[candidate]
    budgets = [n.get('HP_'+k+'25','') for k in ('FAN','BATCH','PASSES')]
    require(all(re.fullmatch(r'0|[1-9][0-9]*', k) for k in budgets)
            and int(budgets[2])>0 and
            (int(budgets[1])>0 or (int(budgets[0])>0 and n.get('HP_ROWS25')!='D')),
            'External comparisons need canonical counts and an actionable learned budget')
    require(arms['A'] == dict(RECORD, HP_METHOD='cold') and
            all(r.get(k) == v for k, v in RECORD.items()) and r.get('HP_EDIT25') == 'rule' and
            'HP_MODEL25' not in r and n.get('HP_MODEL25') and
            n == dict(r, HP_EDIT25='net', HP_MODEL25=n['HP_MODEL25']),
            'Controls differ beyond the learned policy and model')
    require(all(re.fullmatch(r'HP_[A-Z0-9_]+25', k) and k not in
                {'HP_PACK25', 'HP_TRACE25', 'HP_EXPORT25'} for k in r.keys() - RECORD.keys()),
            'Unexpected intervention')
    return rule, arms


def design(candidate):
    from build25 import OUT, BASE, EXE, pr, f, HERE, guard
    from run25 import flags, fingerprint
    cases, sources = metadata()
    guard()
    require(HERE == SCRIPT.parent and OUT == BUILD / 'hp25' == pr.WORK and
            BASE == BUILD / 'hp25-core' and EXE == pr.EXE and HOME.resolve() == HOME and
            (f.SEED, f.LIMIT, pr.PARAMS) == (PROTOCOL['seed'], PROTOCOL['limit'], PROTOCOL['args']),
            'Unexpected solver, protocol or directory')
    rule, matched_arms = matched(candidate, flags)
    arms = {'A':matched_arms['A'],'R0b4p4P':flags('R0b4p4P'),rule:matched_arms[rule],candidate:matched_arms[candidate]}
    require(len(arms)==4, 'Include simple projection and same-budget rule')
    model = Path(arms[candidate]['HP_MODEL25'])
    provenance = model.parent / 'fit.json'
    fit = f.read(provenance)
    require(fit.get('teacher_index') == TEACHERS and fit.get('manifest', {}).get('inputs') == EXAMPLES,
            'Unverified training population')
    files = fingerprint(arms)
    require(all(str(p) in files for p in (EXE, EXE.with_name('cplex2210.dll'), BASE / 'digests.json',
                                          HERE / 'run25.py', model, provenance)),
            'Incomplete program fingerprint')
    for p in [SCRIPT, HERE/'screen25.py', HERE/'train25.py', HERE.parent/'dvrp-history-v7/train.py', pr.V1/'parents.csv']:
        files[str(p)] = f.sha(p)
    import rollout25
    files.update(rollout25.sources())
    return dict(**PROTOCOL, version=25, legacy=sources, panel=PANEL, cases=cases, record=RECORD,
                arms=arms, candidate=candidate, rule=rule, files=files,
                primary='Full cold coverage, no error or proof loss vs A, '
                        'at least 20% total score45 saving vs A and 50% incremental share.')


def freeze(candidate):
    from build25 import OUT, f
    require(not HOME.exists(), 'An external lock or unfinished directory already exists')
    plan = design(candidate)
    with f.exclusive(OUT):
        from cmd25 import freeze_pair
        tag = freeze_pair(HOME, plan)
    print('Frozen', candidate, tag, 'No case opened or solver started.')


def verify_lock():
    from build25 import f
    raw = (HOME / 'lock.json').read_bytes()
    tag = f.digest(raw)
    require(tag == (HOME / 'lock.sha256').read_text('ascii').strip(), 'Changed v25 lock')
    plan = json.loads(raw)
    require(plan == json.loads(f.encoded(design(plan['candidate']))), 'Changed method, code or panel')
    from cmd25 import check_peers
    check_peers(plan)
    for c in plan['cases']:
        require(f.sha(c['file']) == c['sha'], 'Input changed for ' + c['case'])
    return tag, plan


def stamp(files):
    return [(q.st_size, q.st_mtime_ns) for q in (Path(p).stat() for p in files)]


class Trials:
    """Check capacity periodically. Never hash the executable per trial."""
    def __init__(self, tag, plan, check, cap):
        self.tag, self.check, self.cap = tag, check, cap
        self.files = plan['files']
        self.before = stamp(self.files)
        self.launched = self.done = self.next_poll = 0

    def get(self, key, path, digest, env, kind):
        from build25 import pr, f
        target = HOME / key
        new = not self.check and not (target / 'receipt.json').is_file()
        if new:
            def pause_requested():
                if (HOME/'PAUSE').exists() or (HOME.name=='cold_recheck' and (HOME.parent/'PAUSE').exists()):
                    raise f.Paused('Pause requested before next solve')
            pause_requested()
            if self.cap is not None and self.launched >= self.cap:
                raise f.Paused('Reached --max-jobs. No partial performance report.')
            if time.monotonic() >= self.next_poll:
                pr.available()
                require(stamp(self.files) == self.before, 'Frozen artifact changed during measurement')
                self.next_poll = time.monotonic() + 4
            require(not target.exists() or not any(target.iterdir()),
                    'Orphaned job with no receipt. Inspect before any reattempt: ' + key)
            require(f.sha(path) == digest, 'Changed trial input')
            # The host can spend minutes waiting for a stable load or AC.
            pause_requested()
            self.launched += 1
        folder, zs, rc = pr.trial(target, [key, digest], self.tag, path, env, kind, self.check)
        require(zs and (rc['code'] == 0 or (kind == 'record' and zs[-1]['status'] in f.FAIL)),
                'Unexpected solver exit')
        self.done += 1
        if self.done % 100 == 0 or kind == 'record':
            print('Verified jobs', self.done, 'new processes', self.launched, flush=True)
        return folder, zs, rc


def capture(plan, trials):
    from build25 import f
    days, states, refs = [], {}, {}
    for case in plan['cases']:
        k = case['case']
        folder, zs, rc = trials.get('record/' + k, Path(case['file']), case['sha'], RECORD, 'record')
        require('states.dat' in rc['raw'] and 'edits25.csv' not in rc['raw'] and
                all(int(z['addH']) == 0 for z in zs),
                'Recording must be a cold trajectory with history collection only')
        day, blocks, refs[k] = f.recorded(case, folder)
        days.append(day)
        for state, payload, fresh in blocks:
            key = f'{k}_{state[0]:03d}'
            require(key not in states and fresh == 1, 'Expected one fresh customer per event')
            path = HOME / 'states' / (key + '.dat')
            f.publish(path, payload, trials.check)
            states[key] = case, state, path, f.digest(payload)
    f.publish(HOME / 'days.csv', f.table(days), trials.check)
    require(states, 'No reached positive-time state')
    return days, states, refs


def replay(plan, trials, states, refs):
    from build25 import f
    from run25 import method_check
    order = list(f.schedule(states, plan['arms']))
    f.publish(HOME / 'schedule.json', f.encoded(order), trials.check)
    results = []
    for p, key, rank, arm in order:
        case, state, path, digest = states[key]
        env = plan['arms'][arm]
        folder, zs, rc = trials.get(f'p{p}/{key}/{arm}', path, digest, env, 'replay')
        z, = zs
        edit, = method_check(folder, env, zs)
        require(int(z['fresh']) == 1 and z['chosen'] == env['HP_METHOD'] and
                (edit is None) == (arm == 'A') and ('edits25.csv' in rc['raw']) == (edit is not None)
                and not int(z['d6_on']), 'Replay method or event')
        score = f.inspect(z, state, env['HP_METHOD'], refs[case['case']])
        info = {k + '25': int(edit[k]) if edit else 0
                for k in ('net', 'calls', 'offered', 'kept', 'variants', 'parents', 'routes', 'edges', 'anchor')}
        from attribution25 import telemetry
        info.update(telemetry(edit))
        info['infer25'] = float(edit['infer']) if edit else 0.
        require(0 <= info['infer25'] <= float(z['bp']) + 1e-6 and
                (arm == plan['candidate'] or info['net25'] == info['infer25'] == 0),
                'Invalid inference clock or model in a control')
        # pr.trial supplies legacy arc-network defaults. The edit policy has separate counters.
        z.pop('graph_count', None)
        z.pop('inference_count', None)
        results.append(dict(block=key, parent=case['parent'], rep=p, rank=rank, arm=arm,
                            score45=score, input_sha=digest, outer_s=rc['outer'], **z, **info))
    return results


def report(plan, records, days):
    from build25 import f
    # Legacy summary expects two telemetry fields. Supply them only inside that call.
    for z in records:
        z.update(network18_s=z['infer25'], actions18=z['net25'])
    s, parents = f.summarize(plan, records, days)
    for z in records:
        del z['network18_s'], z['actions18']
    groups, extra = f.geometry_report(plan, records, s)
    s.update(extra)
    from screen25 import robustness
    s['robustness']=robustness(records,plan,days,s)
    candidate = plan['candidate']
    covered = (s['initial_stops'] == s['unreachable'] == 0 and
               s['completed_cold_days'] == s['parents_reached'] == N_DAYS and
               s['dynamic_states'] == N_STATES)
    eligible = covered and s['no_numerical_or_error'] and s['lost_proofs_vs_A'][candidate] == 0
    s.update(complete_coverage=covered, eligible_for_primary_claim=eligible,
             primary_pass=bool(eligible and s['meets_external_project_screen']))
    from screen25 import ai_majority
    s['ai_majority_pass'] = ai_majority(plan, s)
    if not s['no_numerical_or_error']:
        for k in ('saving_pct', 'candidate_vs_rule_pct', 'incremental_share', 'median_parent_pct',
                  'parents_at_least_20', 'leave_one_out_min_pct'):
            s[k] = None
        for z in parents:
            z['saving_pct'] = z['leave_out_saving_pct'] = None
    return s, parents, groups


def evaluate(check, cap):
    from build25 import OUT, f
    require(HOME.resolve() == HOME and (HOME / 'lock.sha256').is_file(), 'Freeze first')
    require(not check or (HOME / 'record').is_dir(), 'No opened panel to verify')
    with f.exclusive(OUT), f.exclusive(HOME):
        tag, plan = verify_lock()
        trials = Trials(tag, plan, check, cap)
        days, states, refs = capture(plan, trials)
        results = replay(plan, trials, states, refs)
        require(verify_lock()[0] == tag, 'Changed lock during measurement')
        s, parents, groups = report(plan, results, days)
        s['lock'] = tag
        for path, data in [('paired.csv', results), ('parents.csv', parents), ('coordinates.csv', groups)]:
            f.publish(HOME / path, f.table(data), check)
        f.publish(HOME / 'summary.json', f.encoded(s), check)
        print(f.encoded(s).decode(), flush=True)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', nargs='?', default='preflight', choices=['preflight', 'freeze', 'run', 'check'])
    cli.add_argument('--candidate', help='Only for freeze. A, projection and the matched R arm are added automatically.')
    cli.add_argument('--open-holdout', action='store_true', help='Required for run, including resume.')
    cli.add_argument('--max-jobs', type=int, help='Cap only newly launched jobs. No partial scoring.')
    a = cli.parse_args()
    if (a.action == 'freeze') != bool(a.candidate):
        cli.error('Supply --candidate N... only with freeze')
    if a.open_holdout != (a.action == 'run'):
        cli.error('Use --open-holdout only with run and always specify it there')
    if a.max_jobs is not None and (a.action != 'run' or a.max_jobs < 1):
        cli.error('--max-jobs requires run and a positive count')
    if a.action == 'preflight':
        metadata()
        print('Legacy locks agree. 24 parents, 10 coordinate groups, 1790 planned dynamic events,')
        print('24 recordings and at most 14320 paired replay jobs. No case files read.')
        print('v25 directory already present.' if HOME.exists() else 'No v25 directory yet.')
    elif a.action == 'freeze':
        freeze(a.candidate)
    else:
        from build25 import f
        try:
            evaluate(a.action == 'check', a.max_jobs)
        except f.Paused as paused:
            print(paused)
            return 2
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
