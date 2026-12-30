"""Paired external protocol. The only primary pair is FU/FH. No tuning or winner selection."""
import argparse
import sys
from types import SimpleNamespace
from build19 import root, v2, here
import full18 as f

ARMS = ('A', 'G', 'V', 'FG', 'FH', 'FU', 'FC', 'FQ')
PANEL = '66dea0b416c4bf88d9703b6beca7cd3f639d7bc153142d222586aeaf85bbe258'
DATA = root / 'build/hp18/gh-reserve/reserve.csv'
LEGACY = root / 'build/hp18-evaluation/gh'
HOME = root / 'build/hp19-evaluation'


def panel_id(cases):
    keys = ['parent', 'sha', 'static_id', 'layout_id', 'coordinates', 'planned']
    return f.digest(f.encoded(sorted([c[k] for k in keys] for c in cases)))


def methods():
    cfg = dict(exe=str(root/'build/hp19/x/b/Release/dvrp_solve.exe'), candidate='FU', rule='FH',
               arms=f.read(here/'arms19.json'))
    f.require(tuple(cfg['arms']) == ARMS, 'Arm names or order changed')
    for opts in cfg['arms'].values():
        if 'HP_MODEL18' in opts:
            opts['HP_MODEL18'] = str((here/opts['HP_MODEL18']).resolve(strict=True))
    cfg['artifacts'] = [str(p) for p in (
        here/'arms19.json', here/'build19.py', here/'shift19.inc', here/'parentlabels19.py',
        here/'ancestor19.txt.json', here/'hold19.json', here/'confirm19.py', here.parent/'run_full19.ps1',
        v2/'full18.py', v2/'build18.py', v2/'restore18.py', v2/'fit18.py', v2/'net18.inc',
        v2/'routes18.inc', v2/'reserve18.py', v2/'reserve18.json', v2/'neutral18.txt.json',
        root/'build/hp19/digests.json', root/'packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py')]
    for ai, rule in [('FU', 'FH'), ('FQ', 'FC')]:
        def budget(k):
            return {a: v for a, v in cfg['arms'][k].items() if a not in ('HP_MODE18','HP_MODEL18')}
        f.require(budget(ai) == budget(rule) and cfg['arms'][ai]['HP_MODE18'] == 'net'
                  and cfg['arms'][rule]['HP_MODE18'] in ('cover', 'rank'), 'Unmatched comparison')
    return cfg


def validate_external(cases, unused):
    f.require(len(cases) == 24 and panel_id(cases) == PANEL, 'Need the original 24 GH400/600 inputs')
    pilot = f.read(here/'hold19.json')
    for c in cases:
        f.require(not c['known_layout'] and c['parent'] not in pilot
                  and all(c['static_id'] != t['static'] and c['layout_id'] != t['layout']
                          for t in pilot.values()), 'Overlap with earlier data')
    if unused and LEGACY.exists():
        f.require(all(x.name in ('lock.json','lock.sha256') for x in LEGACY.iterdir()),
                  'V2 already has tasks. Do not reuse these parents as an unopened test.')
        _, original = f.load_lock(LEGACY)
        f.require(panel_id(original['cases']) == PANEL, 'V2 and V3 panels differ')


def prepare(smoke, check=False):
    mode = 'smoke' if smoke else 'external'
    out = HOME / ('smoke' if smoke else 'gh')
    cfg = HOME / ('smoke19.json' if smoke else 'methods19.json')
    args = SimpleNamespace(project=root, mode=mode, declare_unseen=not smoke,
                           replicate=None, manifest=None if smoke else DATA, config=cfg, out=out)
    reuse = (out/'lock.json').exists()
    f.require(reuse or not check, 'No frozen evaluation to check')
    if not reuse:
        f.require(not out.exists(), 'Refusing to overwrite an incomplete output directory')
        cases, _ = f.panel(args)
        if not smoke:
            validate_external(cases, unused=True)
        f.publish(cfg, f.encoded(methods()))
        f.freeze(args)
    tag, plan = f.load_lock(out)
    f.publish(cfg, f.encoded(methods()), check=True)
    spec, files = f.specification(cfg)
    f.require(plan['mode'] == mode and plan['declaration'] == (not smoke)
              and all(plan[k] == v for k,v in spec.items()) and tuple(plan['arms']) == ARMS
              and all(str(x) in plan['files'] for x in files), 'Wrong method lock')
    if not smoke:
        validate_external(plan['cases'], unused=not check)
    print('Validated', tag, mode, len(plan['cases']), 'days.',
          sum(x['planned'] for x in plan['cases']) * 2 * len(ARMS), 'planned replays.', flush=True)
    return out, plan


def comparison(s):
    t = s['score45_s']
    f.require(set(t)==set(ARMS) and s['candidate']=='FU' and s['matched_rule']=='FH', 'Not a V3 panel')
    good = s['no_numerical_or_error']
    cover = (s['initial_stops'] == 0 and s['unreachable'] == 0
             and s['completed_cold_days'] == s['days'] and s['parents_reached'] == s['parents_planned'])
    def pair(k, r):
        if not good:
            return dict(method=k, matched=r, valid=False)
        saved = t['A'] - t[k]
        return dict(method=k, matched=r, valid=True, saved_s=saved,
                    vs_A_pct=f.saving(t['A'], t[k]), matched_vs_A_pct=f.saving(t['A'], t[r]),
                    vs_matched_pct=f.saving(t[r], t[k]), vs_FG_pct=f.saving(t['FG'], t[k]),
                    incremental_share=(t[r]-t[k])/saved if saved > 0 else None,
                    lost_proofs_vs_A=s['lost_proofs_vs_A'][k])
    eligible = (s['mode']=='external' and good and cover and s['parents_reached']==24
                and s['dynamic_states']==1790 and s['lost_proofs_vs_A']['FU']==0)
    return dict(lock=s['lock'], complete_coverage=cover, primary=pair('FU','FH'),
                secondary_only=pair('FQ','FC'), eligible_for_primary_claim=eligible,
                primary_pass=bool(eligible and s['meets_external_project_screen']),
                caveat='Do not promote secondary results. Inspect by-parent and coordinate sensitivity.')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('action', choices=('freeze','run','check','smoke'))
    ap.add_argument('--max-jobs', type=int)
    a = ap.parse_args()
    if a.max_jobs is not None:
        f.require(a.action in ('run','smoke') and a.max_jobs > 0, 'Positive cap only for new processes')
    out, plan = prepare(a.action == 'smoke', check=a.action == 'check')
    if a.action == 'freeze':
        return 0
    if a.action != 'check':
        cap = a.max_jobs or (9 if a.action == 'smoke' else None)
        rc = f.main(['run','--out',str(out)] + (['--max-jobs',str(cap)] if cap else []))
        if rc:
            return rc
    rc = f.main(['check','--out',str(out)])
    if rc:
        return rc
    obj = comparison(f.read(out/'summary.json'))
    f.publish(out/'comparison19.json', f.encoded(obj), check=a.action=='check')
    print(f.encoded(obj).decode(), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
